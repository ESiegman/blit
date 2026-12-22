// Command use counts (commanduse.hpp).
#include "commanduse.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "statedb.hpp"

namespace blit {

namespace {

constexpr double kHalfLifeMs = 14.0 * 24 * 3600 * 1000;

std::string ago(i64 ms) {
    const i64 min = std::max<i64>(0, ms) / 60'000;
    auto say = [](i64 n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s") + " ago"; };
    if (min < 1) return "just now";
    if (min < 60) return say(min, "minute");
    if (min < 48 * 60) return say(min / 60, "hour");
    return say(min / (24 * 60), "day");
}

std::string times(u64 n) { return std::to_string(n) + (n == 1 ? " time" : " times"); }

}  // namespace

double command_use_score(const CommandUse& u, i64 now) {
    const double keys = static_cast<double>(std::min(u.by_key, u.runs)), others = static_cast<double>(u.runs) - keys;
    const double age = static_cast<double>(std::max<i64>(0, now - u.last));
    return (others + keys * 0.25) * std::exp2(-age / kHalfLifeMs);
}

void CommandUses::note(std::string_view title, RunBy by, i64 now) {
    if (title.empty()) return;
    auto it = all_.find(title);
    if (it == all_.end()) {
        it = all_.emplace(std::string(title), CommandUse{}).first;
        it->second.title = std::string(title);
    }
    CommandUse& u = it->second;
    ++u.runs;
    if (by == RunBy::kKey) ++u.by_key;
    if (by == RunBy::kSearch) ++u.by_search;
    u.last = now;
    if (by != RunBy::kKey && by != RunBy::kScript) u.picked = now;
}

const CommandUse* CommandUses::find(std::string_view title) const {
    const auto it = all_.find(title);
    return it == all_.end() ? nullptr : &it->second;
}

std::vector<CommandUse> CommandUses::all() const {
    std::vector<CommandUse> out;
    out.reserve(all_.size());
    for (const auto& [title, u] : all_) out.push_back(u);
    return out;
}

std::vector<std::string> CommandUses::order(i64 now) const {
    std::vector<const CommandUse*> v;
    v.reserve(all_.size());
    for (const auto& [title, u] : all_) v.push_back(&u);
    std::stable_sort(v.begin(), v.end(), [](const CommandUse* a, const CommandUse* b) { return a->picked > b->picked; });
    size_t lately = 0;
    while (lately < v.size() && lately < kCommandsLately && v[lately]->picked) ++lately;
    std::stable_sort(v.begin() + static_cast<std::ptrdiff_t>(lately), v.end(),
                     [&](const CommandUse* a, const CommandUse* b) { return command_use_score(*a, now) > command_use_score(*b, now); });
    std::vector<std::string> out;
    out.reserve(v.size());
    for (const CommandUse* u : v) out.push_back(u->title);
    return out;
}

void command_uses_load(StateDb& db, const std::function<std::string(const std::string&)>& name_now, CommandUses* out) {
    (void)db.query("SELECT title, runs, by_key, by_search, last, picked FROM command_use", {}, [&](const StateRow& r) {
        CommandUse u;
        u.title = name_now(std::string(r[0].text()));
        u.runs = static_cast<u64>(r[1].integer()), u.by_key = static_cast<u64>(r[2].integer()), u.by_search = static_cast<u64>(r[3].integer());
        u.last = r[4].integer(), u.picked = r[5].integer();
        if (const CommandUse* have = out->find(u.title)) {  // (kept under its old name and its new one)
            u.runs += have->runs, u.by_key += have->by_key, u.by_search += have->by_search;
            u.last = std::max(u.last, have->last), u.picked = std::max(u.picked, have->picked);
        }
        out->put(std::move(u));
        return true;
    });
}

bool command_use_keep(StateDb& db, std::string_view title, RunBy by, i64 now, std::string* why) {
    const i64 key = by == RunBy::kKey, search = by == RunBy::kSearch, picked = by == RunBy::kKey || by == RunBy::kScript ? 0 : now;
    return db.exec("INSERT INTO command_use(title, runs, by_key, by_search, last, picked) VALUES (?, 1, ?, ?, ?, ?) ON CONFLICT(title) DO UPDATE SET"
                   " runs = runs + 1, by_key = by_key + excluded.by_key, by_search = by_search + excluded.by_search,"
                   " last = max(last, excluded.last), picked = max(picked, excluded.picked)",
                   {StateValue(title), StateValue(key), StateValue(search), StateValue(now), StateValue(picked)}, why);
}

bool command_uses_forget(StateDb& db, std::string* why) { return db.exec("DELETE FROM command_use", {}, why); }

std::string command_use_report(const CommandUses& uses, const std::function<std::string(const std::string&)>& keys_of, i64 now) {
    std::vector<CommandUse> all = uses.all();
    std::string out = "The commands you use, counted on this machine only (blit.opt.history.commands = false stops the counting;\n\"Forget the command counts and answers\" empties it).\n";
    if (all.empty()) return out + "\nNo command has been counted yet.\n";
    std::ranges::stable_sort(all, [](const CommandUse& a, const CommandUse& b) { return a.runs != b.runs ? a.runs > b.runs : a.last > b.last; });
    auto section = [&](const std::string& title, size_t most, const auto& want, const auto& line) {
        std::string body;
        size_t n = 0;
        for (const CommandUse& u : all)
            if (n < most && want(u)) body += "  " + line(u) + "\n", ++n;
        if (!body.empty()) out += "\n" + title + "\n" + body;
    };
    auto key_word = [&](const CommandUse& u) {
        const std::string k = keys_of(u.title);
        return k.empty() ? std::string() : "  (" + k + ")";
    };
    section("Most used", 30, [](const CommandUse&) { return true; }, [&](const CommandUse& u) {
        char n[32];
        std::snprintf(n, sizeof n, "%6llu  ", static_cast<unsigned long long>(u.runs));
        return n + u.title + key_word(u) + "  " + ago(now - u.last);
    });
    section("Run from the command search although it has a key", 20, [&](const CommandUse& u) { return u.by_search >= 3 && !keys_of(u.title).empty(); },
            [&](const CommandUse& u) { return u.title + ": " + keys_of(u.title) + "  (" + times(u.by_search) + " from the search, " + times(u.by_key) + " by its key)"; });
    section("Used, but never with a key", 20, [](const CommandUse& u) { return u.runs >= 3 && !u.by_key; }, [&](const CommandUse& u) {
        const std::string k = keys_of(u.title);
        return u.title + ": " + times(u.runs) + ", " + (k.empty() ? "it has no key (blit.keys[\"" + u.title + "\"] = \"<C-S-y>\" gives it one)" : "its key is " + k);
    });
    return out;
}

bool command_repeats(std::string_view title) {
    static constexpr std::string_view kNot[] = {
        "Command search", "Command search: find by keys", "Open the command menu", "Search everywhere", "Reopen the last finder", "Search in files", "Find in this file",
        "Replace in this file", "Replace in files", "Undo", "Redo", "Cut", "Copy", "Paste", "Select all", "Save", "New file", "New scratch tab", "Close the tab", "Quit",
        "Open a file\xE2\x80\xA6", "Settings", "Show completions", "Show the function's parameters", "Show what this is", "Dismiss the messages", "Why did this open?",
        "Show the commands you use most", "Forget the command counts and answers", "Close the split", "Show or hide the side panel"};
    if (std::ranges::find(kNot, title) != std::end(kNot)) return false;
    for (const std::string_view p : {"Repeat the last command", "Go to ", "Go back", "Go forward", "Find: ", "Find the next match", "Find the previous match"})
        if (title.starts_with(p)) return false;
    return true;
}

bool command_careful(std::string_view text) {
    if (text.ends_with('?')) return true;
    static constexpr std::string_view kWords[] = {"erase",  "flash", "burn",  "program", "write", "reset", "delete",  "discard", "remove", "drop",
                                                  "force",  "kill",  "clean", "clear",   "wipe",  "undo",  "rewrite", "replace", "revert", "rebase",
                                                  "amend",  "push",  "send",  "lock",    "unlock", "overwrite", "uninstall", "merge", "trash", "close", "stop"};
    std::string word;
    for (size_t i = 0; i <= text.size(); ++i) {
        const unsigned char c = i < text.size() ? static_cast<unsigned char>(text[i]) : ' ';
        if (std::isalpha(c)) {
            word += static_cast<char>(std::tolower(c));
        } else {
            if (std::ranges::find(kWords, word) != std::end(kWords)) return true;
            word.clear();
        }
    }
    return false;
}

}  // namespace blit
