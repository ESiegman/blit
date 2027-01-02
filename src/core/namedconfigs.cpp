#include "namedconfigs.hpp"

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>

#include "blitstate.hpp"
#include "fsio.hpp"
#include "statedb.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 4u << 20;

std::mutex g_mu;
std::map<std::pair<std::string, std::string>, std::string> g_held;  // (root and file: the choices that could not be kept)
std::atomic<u64> g_changes{0};

// The elements of the list in a whole text, by name, each as JSON and as it is written.
struct Elements {
    json::Doc doc;
    struct One {
        std::string name, text;
        json::Value value;
    };
    std::vector<One> all;

    bool read(const NamedFile& file, const std::string& text) {
        if (!doc.parse(text)) return false;
        const size_t root = json::root_at(text), list = json::member_at(text, root, file.list);
        std::vector<json::Item> items;
        size_t close = 0;
        if (list == std::string::npos || !json::items_of(text, list, &items, &close)) return false;
        size_t n = 0;
        for (const json::Value v : doc.root()[file.list]) {
            if (n >= items.size()) return false;
            const json::Item& it = items[n++];
            // (Its lines as far in as they are past its own first one.)
            const size_t in = json::indent_at(text, it.value).size();
            std::string own;
            for (size_t i = it.value; i < it.end; ++i) {
                own += text[i];
                if (text[i] == '\n')
                    for (size_t k = 0; k < in && i + 1 < it.end && text[i + 1] == ' '; ++k) ++i;
            }
            all.push_back({std::string(v["name"].str()), std::move(own), v});
        }
        return true;
    }
    const One* find(std::string_view name) const {
        const auto it = std::ranges::find(all, name, &One::name);
        return it == all.end() ? nullptr : &*it;
    }
};

}  // namespace

std::string chosen_config(const std::string& root, std::string_view file) {
    {
        std::lock_guard lock(g_mu);
        if (const auto it = g_held.find({root, std::string(file)}); it != g_held.end()) return it->second;
    }
    std::string name;
    if (const std::shared_ptr<StateDb> db = project_runs_db(root))
        (void)db->query("SELECT name FROM chosen WHERE file = ?", {StateValue(file)}, [&](const StateRow& r) { return name = r[0].text(), false; });
    return name;
}

bool choose_config(const std::string& root, std::string_view file, const std::string& name, std::string* why) {
    const struct Told {
        ~Told() { g_changes.fetch_add(1); }  // (once it can be read, both ways)
    } told;
    std::string bad = "the project's state cannot be opened";
    const std::shared_ptr<StateDb> db = project_runs_db(root);
    if (db) {
        const bool kept = name.empty() ? db->exec("DELETE FROM chosen WHERE file = ?", {StateValue(file)}, &bad)
                                       : db->exec("INSERT OR REPLACE INTO chosen(file, name) VALUES (?, ?)", {StateValue(file), StateValue(name)}, &bad);
        if (kept) {
            std::lock_guard lock(g_mu);
            g_held.erase({root, std::string(file)});
            return true;
        }
    }
    std::lock_guard lock(g_mu);
    g_held[{root, std::string(file)}] = name;
    if (name.empty() && !db) return true;  // (no choice was kept there either)
    return *why = "chosen until blit ends, as it could not be kept: " + bad, false;
}

u64 chosen_changes() { return g_changes.load(); }

FileIs named_read(const NamedFile& file, const std::string& root, std::string* text, std::string* why) {
    const std::string path = root + "/" + std::string(file.path);
    std::string bad;
    const int kind = fs_kind(path, &bad);
    if (kind == 0 && bad.empty()) return *why = "no " + std::string(file.path), FileIs::kAbsent;
    if (kind == 1 && fs_read(path, text, kMostText)) return FileIs::kRead;
    return *why = std::string(file.path) + ": " + (kind == 2 ? "a folder, not a file" : bad.empty() ? "it cannot be read" : bad), FileIs::kBroken;
}

bool named_write(const NamedFile& file, const std::string& root, std::string_view text, std::string* why) {
    const std::string path = root + "/" + std::string(file.path);
    if (fs_mkdirs(path.substr(0, path.rfind('/')), why) && fs_write(path, text, why)) return true;
    return *why = "Could not write " + std::string(file.path) + ": " + *why, false;
}

std::string named_active(const std::vector<std::string>& names, std::string* by_default, const std::string& chosen, bool* gone) {
    const auto has = [&](const std::string& n) { return std::ranges::find(names, n) != names.end(); };
    if (!has(*by_default)) *by_default = names.empty() ? std::string() : names.front();
    *gone = !chosen.empty() && !has(chosen);
    return chosen.empty() || *gone ? *by_default : chosen;
}

bool named_change(const NamedFile& file, std::string* text, const std::string& was, const std::string& now,
                  const std::function<bool(const std::string& text, std::string* out, std::string* why)>& again, std::string* why) {
    Elements before, after;
    if (!before.read(file, was) || !after.read(file, now)) return *why = std::string(file.path) + ": it could not be changed", false;
    std::vector<std::string> whole;  // (those to be written anew)
    for (int tries = 0; tries < 2; ++tries) {
        std::string t = *text;
        const auto list = [&] { return json::member_at(t, json::root_at(t), file.list); };
        const auto one = [&](const std::string& name) { return list() == std::string::npos ? std::string::npos : json::element_at(t, list(), "name", name); };
        bool ok = list() != std::string::npos;
        // (What is beside the list, but for the default.)
        const json::Value a = before.doc.root(), b = after.doc.root();
        const auto beside = [&](json::Value m) { return m.key() != file.list && m.key() != file.chosen; };
        for (const json::Value m : a)
            if (beside(m) && !b[m.key()].exists()) ok = ok && json::remove_member(t, json::root_at(t), m.key());
        for (const json::Value m : b)
            if (beside(m) && json::one_line(a[m.key()]) != json::one_line(m)) ok = ok && json::set_member(t, json::root_at(t), m.key(), json::one_line(m));
        for (const Elements::One& e : before.all)
            if (!after.find(e.name)) ok = ok && json::remove_element(t, list(), one(e.name));
        for (const Elements::One& e : after.all) {
            const Elements::One* const old = before.find(e.name);
            if (!ok) break;
            if (after.find(e.name) != &e) continue;  // (a second of its name, which nothing finds)
            if (!old) {
                ok = json::add_element(t, list(), e.text);
            } else if (std::ranges::find(whole, e.name) != whole.end()) {
                const size_t at = one(e.name);
                std::vector<json::Item> items;
                size_t close = 0;
                ok = at != std::string::npos && json::items_of(t, at, &items, &close);
                if (!ok) break;
                size_t line = at;
                while (line > 0 && t[line - 1] != '\n') --line;
                std::string in;
                while (t[line] == ' ' || t[line] == '\t') in += t[line++];
                std::string moved;
                for (const char c : e.text) moved += c == '\n' ? "\n" + in : std::string(1, c);
                t.replace(at, close + 1 - at, moved);
            } else if (old->text != e.text) {
                const size_t at = one(e.name);
                ok = at != std::string::npos && json::change_object(t, at, old->value, e.value);
            }
        }
        std::string out, bad;
        if (ok && again(t, &out, &bad)) {
            if (out == now) return *text = std::move(t), true;
            Elements got;
            if (got.read(file, out))
                for (const Elements::One& e : after.all)
                    if (const Elements::One* const g = got.find(e.name); !g || g->text != e.text) whole.push_back(e.name);
        }
    }
    return *why = std::string(file.path) + ": the change could not be written into it, so it is as it was (edit it by hand)", false;
}

}  // namespace blit
