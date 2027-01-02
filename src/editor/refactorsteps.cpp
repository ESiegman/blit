#include "refactorsteps.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <tuple>

#include "archrules.hpp"
#include "strutil.hpp"
#include "tomllines.hpp"

namespace blit {

namespace {

constexpr size_t kFilesShown = 20;  // of a step opened

std::string quoted(const std::vector<std::string>& v) {
    std::string out = "[";
    for (const std::string& s : v) out += (out.size() > 1 ? ", " : "") + refactor_quoted(s);
    return out + "]";
}

std::string many(u64 n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

size_t columns(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

// At most `most` columns of it, on one line.
std::string cut(std::string_view s, size_t most) {
    std::string out;
    size_t n = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const bool starts = (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80;
        if (starts && ++n > most) return out + "\xE2\x80\xA6";
        out += static_cast<unsigned char>(s[i]) < ' ' ? ' ' : s[i];
    }
    return out;
}

std::string padded(std::string s, size_t to) {
    const size_t n = columns(s);
    return n < to ? s + std::string(to - n, ' ') : s;
}

}  // namespace

bool refactor_plan_path(std::string_view rel) {
    return rel.ends_with(".toml") && std::ranges::any_of(kRefactorFolders, [&](std::string_view f) { return path_dir(rel) == f; });
}

std::string refactor_quoted(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\t') out += "\\t";
        else out += c;
    }
    return out + "\"";
}

std::string refactor_to_wrong(const RefactorStep& s, std::string_view to) {
    auto has = [&](std::string_view what, bool word) {
        auto in = [&](size_t i) { return i < to.size() && (std::isalnum(static_cast<unsigned char>(to[i])) || to[i] == '_'); };
        for (size_t at = to.find(what); at != std::string_view::npos; at = to.find(what, at + 1))
            if (!word || (!(at && in(at - 1)) && !in(at + what.size()))) return true;
        return false;
    };
    for (const auto* v : {&s.words, &s.texts})
        for (const std::string& w : *v)
            if (!w.empty() && has(w, v == &s.words)) return "\"" + cut(to, 60) + "\" has \"" + cut(w, 60) + "\" in it: the step would never be finished";
    return {};
}

std::string refactor_searched(const RefactorStep& s) {
    std::string out;
    size_t n = 0;
    for (const auto* v : {&s.words, &s.texts, &s.patterns})
        for (const std::string& w : *v)
            if (!n++) out = cut(w, 40);
    return n > 1 ? out + " and " + std::to_string(n - 1) + " more" : out;
}

std::string refactor_title(const RefactorStep& s) {
    const std::string to = s.to.value_or("");
    return "Replace " + refactor_searched(s) + " with " + (to.empty() ? "nothing" : cut(to, 40)) + ": " + cut(s.name, 60);
}

std::string RefactorStep::key() const {
    std::string out = gone ? "gone" : "";
    for (const std::vector<std::string>* v : {&files, &exclude, &words, &texts, &patterns, &lacks}) {
        out += '\n';
        for (const std::string& s : *v) out += s + '\t';
    }
    return out;
}

bool refactor_read(std::string_view text, RefactorLongPlan* out) {
    TomlValue t;
    std::string wrong;
    u32 at = 0;
    const bool whole = toml_read(text, &t, &wrong, &at);
    const TomlValue* steps = t.find("step");
    if (whole && !steps) return false;
    auto say = [&](u32 line, std::string what) { out->mistakes.push_back({line, std::move(what)}); };
    auto word = [&](const TomlValue& v, const std::string& key, std::string* to) {
        if (v.kind == TomlValue::kString) *to = v.text;
        else say(v.line, key + " is a string");
    };
    auto list = [&](const TomlValue& v, const std::string& key, std::vector<std::string>* to) {
        *to = v.strings();
        if (to->size() != (v.kind == TomlValue::kArray ? v.items.size() : 1)) say(v.line, key + " is a string, or a list of them");
        if (std::erase(*to, std::string()) && v.line) say(v.line, key + " has an empty string, which is everywhere");
    };
    std::vector<std::string> exclude;
    for (size_t i = 0; i < t.keys.size(); ++i) {
        const std::string& k = t.keys[i];
        const TomlValue& v = t.items[i];
        if (k == "name") word(v, k, &out->name);
        else if (k == "why") word(v, k, &out->why);
        else if (k == "exclude") list(v, k, &exclude);
        else if (k != "step") say(v.line, "No such setting: " + k + " (name, why, exclude, [[step]])");
    }
    if (out->name.empty()) out->name = std::string(path_base(out->path)).substr(0, path_base(out->path).rfind('.'));
    if (steps && steps->kind == TomlValue::kTable) say(steps->line, "[step] is written [[step]], one for each");
    if (steps && steps->kind == TomlValue::kArray) {
        std::set<std::string> names;
        for (const TomlValue& s : steps->items) {
            if (s.kind != TomlValue::kTable) {
                say(s.line, "[[step]] is a table");
                continue;
            }
            RefactorStep to;
            to.line = s.line;
            u32 to_line = 0;
            for (size_t i = 0; i < s.keys.size(); ++i) {
                const std::string& k = s.keys[i];
                const TomlValue& v = s.items[i];
                if (k == "name") word(v, k, &to.name);
                else if (k == "why") word(v, k, &to.why);
                else if (k == "files") list(v, k, &to.files);
                else if (k == "exclude") list(v, k, &to.exclude);
                else if (k == "word") list(v, k, &to.words);
                else if (k == "text") list(v, k, &to.texts);
                else if (k == "pattern") list(v, k, &to.patterns);
                else if (k == "lacks") list(v, k, &to.lacks);
                else if (k == "to") {
                    std::string now;
                    word(v, k, &now);
                    if (v.kind == TomlValue::kString) to.to = std::move(now), to_line = v.line;
                } else if (k == "gone" || k == "done") {
                    const bool said = v.kind == TomlValue::kBool;
                    if (k == "gone") {
                        if (said) to.gone = v.number != 0;
                        else say(v.line, "gone is true or false");
                    } else if (said) to.done = v.number != 0 ? "yes" : "";
                    else if (v.kind == TomlValue::kString || v.kind == TomlValue::kDate) to.done = v.text;
                    else say(v.line, "done is the day it was finished (done = \"2026-12-24\"), or true");
                } else if (k == "was") {
                    if (v.kind == TomlValue::kNumber && v.number >= 0 && v.number < 1e15 && v.number == std::floor(v.number)) to.was = static_cast<i64>(v.number);
                    else say(v.line, "was is how many there were at the start, a whole number");
                } else say(v.line, "No such setting: " + k + " (name, why, files, exclude, word, text, pattern, lacks, to, gone, was, done)");
            }
            if (to.name.empty()) say(s.line, "A step has a name"), to.name = "Step " + std::to_string(out->steps.size() + 1);
            else if (!names.insert(to.name).second) say(s.line, "Two steps are named \"" + to.name + "\"");
            if (to.to && !to.replaces()) say(to_line, "to needs a word, text or pattern to replace");
            else if (std::string wrong_to = to.to ? refactor_to_wrong(to, *to.to) : std::string(); !wrong_to.empty()) say(to_line, std::move(wrong_to));
            // (Or the whole project would have to go.)
            if (to.gone && to.files.empty()) say(s.line, "gone needs the files that are to go"), to.gone = false;
            to.exclude.insert(to.exclude.end(), exclude.begin(), exclude.end());
            out->steps.push_back(std::move(to));
        }
    }
    if (!whole) out->mistakes = {{at, wrong}};  // (what is wrong with a step cut short is not worth saying)
    return true;
}

std::string refactor_set(std::string_view text, size_t step, std::string_view key, std::string_view value) {
    auto step_of = [&](const TomlValue& t) -> const TomlValue* {
        const TomlValue* s = t.find("step");
        return s && s->kind == TomlValue::kArray && !s->closed && step < s->items.size() && s->items[step].kind == TomlValue::kTable ? &s->items[step] : nullptr;
    };
    TomlValue t;
    std::string why;
    u32 at = 0;
    if (!toml_read(text, &t, &why, &at)) return {};
    const TomlValue* s = step_of(t);
    if (!s) return {};
    const TomlValue *had = s->find(key), *name = s->find("name");
    // The line the key is on, or the one it is put after: the name's, the [[step]]'s.
    const u32 line = had ? had->line : name ? name->line : s->line;
    size_t from = 0;
    for (u32 n = 1; n < line; ++n) from = text.find('\n', from) + 1;
    size_t end = text.find('\n', from);
    const std::string_view nl = end != std::string_view::npos && end > from && text[end - 1] == '\r' ? "\r\n" : "\n";
    end = end == std::string_view::npos ? text.size() : end + 1;
    std::string out(text.substr(0, had ? from : end));
    if (!value.empty()) {
        if (!had && !out.empty() && out.back() != '\n') out += nl;
        // (A comment after the value stays.)
        std::string tail;
        if (had) {
            const std::string_view l = str_trim_right(text.substr(from, end - from));
            const size_t is = l.find('=');
            size_t i = is == std::string_view::npos ? l.size() : l.find_first_not_of(" \t", is + 1);
            if (i < l.size() && (l[i] == '"' || l[i] == '\'')) {
                const char q = l[i++];
                while (i < l.size() && l[i] != q) i += q == '"' && l[i] == '\\' ? 2 : 1;
            }
            if (i = i < l.size() ? l.find('#', i) : l.size(); i < l.size()) tail = "  " + std::string(l.substr(i));
        }
        out += std::string(key) + " = " + std::string(value) + tail + std::string(nl);
    }
    out += text.substr(end);
    // Held to what it was to do: that key alone is another, in that step.
    TomlValue now;
    if (!toml_read(out, &now, &why, &at)) return {};
    const TomlValue* to = step_of(now);
    if (!to || (to->find(key) != nullptr) != !value.empty() || to->keys.size() != s->keys.size() + (had ? 0 : 1) - (value.empty() ? 1 : 0)) return {};
    return out;
}

RefactorState refactor_state(const RefactorStep& s, const RefactorLeft& l) {
    if (!s.counted()) return s.done.empty() ? RefactorState::kOpen : RefactorState::kDone;
    if (l.left) return s.done.empty() ? RefactorState::kOpen : RefactorState::kBack;
    if (!s.done.empty()) return RefactorState::kDone;
    return l.files || s.gone ? RefactorState::kNothing : RefactorState::kNoFiles;
}

std::string refactor_said(const RefactorPlace& p) { return p.text.empty() ? p.what : "\"" + cut(p.what, 60) + "\""; }

// ---------------------------------------------------------------- a plan to start from

std::string refactor_file_name(const std::string& name) {
    std::string out;
    for (const char c : str_lower(name)) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += c;
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    if (out.size() > 60) out.resize(60);
    while (out.ends_with('-')) out.pop_back();
    return out.empty() ? "refactor" : out;
}

std::string refactor_start(const std::string& name, const std::vector<std::pair<std::string, u64>>& files, const std::vector<std::string>& all, const std::vector<std::string>& exclude,
                           const std::optional<std::string>& to) {
    constexpr size_t kPartsMost = 12;
    const int depth = arch_depth(all);
    struct Part {
        std::string name;
        std::vector<std::string> globs;
        u64 uses = 0;
    };
    std::map<std::string, Part> by;
    u64 total = 0;
    for (const auto& [path, uses] : files) {
        const std::string m = arch_module(path, depth);
        Part& p = by[m];
        const bool deep = std::ranges::count(m, '/') + 1 == depth;  // (one less deep: the files right in it, the folders in it are parts of their own)
        if (m == ".") p.name = "The top folder", p.globs.push_back("/" + path);
        else p.name = m, p.globs = {m + (deep ? "/**" : "/*")};
        p.uses += uses, total += uses;
    }
    std::vector<Part> parts;
    for (auto& [m, p] : by) parts.push_back(std::move(p));
    if (parts.size() > kPartsMost) {  // (those with the most each a step, and one of the others)
        std::ranges::stable_sort(parts, std::greater<>(), &Part::uses);
        Part rest{"The rest", {}, 0};
        for (size_t i = kPartsMost - 1; i < parts.size(); ++i) {
            rest.globs.insert(rest.globs.end(), parts[i].globs.begin(), parts[i].globs.end());
            rest.uses += parts[i].uses;
        }
        parts.resize(kPartsMost - 1);
        std::ranges::sort(parts, {}, &Part::name);
        std::ranges::sort(rest.globs);
        parts.push_back(std::move(rest));
    }
    const bool plain = std::ranges::all_of(name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; });
    const std::string search = std::string(plain ? "word" : "text") + " = " + refactor_quoted(name) + "\n" + (to ? "to = " + refactor_quoted(*to) + "\n" : "");
    std::string out = "# A refactor in steps. blit counts what is left of each as the code changes\n"
                      "# (\"Show the refactors\") and writes the day a step is finished here; one that\n"
                      "# comes back is a problem where it does. Put the steps in the order they are\n"
                      "# to be done, and split or join them as you like.\n";
    out += "name = " + refactor_quoted("Replace " + name) + "\n";
    if (!exclude.empty()) out += "exclude = " + quoted(exclude) + "\n";
    for (const Part& p : parts) out += "\n[[step]]\nname = " + refactor_quoted(p.name) + "\nfiles = " + quoted(p.globs) + "\n" + search + "was = " + std::to_string(p.uses) + "\n";
    out += "\n# The whole project, new files too.\n[[step]]\nname = " + refactor_quoted("Nothing says " + name) + "\n" + search + "was = " + std::to_string(total) + "\n";
    return out;
}

// ---------------------------------------------------------------- the tab

RefactorPage refactor_page(const std::vector<RefactorLongPlan>& plans, const std::vector<std::vector<RefactorLeft>>& left, const std::set<std::pair<std::string, std::string>>& turned) {
    using P = RefactorPage;
    P out;
    auto put = [&](std::string_view s, u8 ink) {
        if (s.empty()) return;
        out.off.push_back(static_cast<u32>(out.text.size())), out.style.push_back(ink);
        out.text += s;
    };
    auto end = [&](RefactorLongRow r = {}) { put("\n", P::kPlain), out.rows.push_back(r); };
    for (size_t p = 0; p < plans.size(); ++p) {
        const RefactorLongPlan& plan = plans[p];
        size_t done = 0, names = 0;
        std::set<std::tuple<std::string, u32, u32>> places;  // (once each, though two steps count them)
        std::set<std::string> files;
        u64 uses = 0;
        for (size_t s = 0; s < plan.steps.size(); ++s) {
            done += refactor_state(plan.steps[s], left[p][s]) == RefactorState::kDone;
            names = std::max(names, std::min<size_t>(columns(plan.steps[s].name), 44));
            for (const RefactorPlace& x : left[p][s].places)
                if (places.emplace(x.path, x.line, x.col).second) uses += x.count, files.insert(x.path);
        }
        put(cut(plan.name, 80), P::kHead), put("   " + plan.path, P::kQuiet), end({RefactorLongRow::kPlan, p, 0, 0});
        if (!plan.why.empty()) put(cut(plan.why, 160), P::kQuiet), end();
        const bool all = done == plan.steps.size() && done;
        put(all ? "Finished" : std::to_string(done) + " of " + many(plan.steps.size(), "step", "steps") + " finished", all ? P::kGood : P::kPlain);
        if (uses) put(", " + many(uses, "place", "places") + " left in " + many(files.size(), "file", "files"), P::kPlain);
        end();
        for (const RefactorMistake& m : plan.mistakes) put("Line " + std::to_string(m.line) + ": " + m.why, P::kBad), end({RefactorLongRow::kPlan, p, 0, 0});
        end();
        bool first = true;  // (the first step with something left is the one at hand)
        for (size_t s = 0; s < plan.steps.size(); ++s) {
            const RefactorStep& step = plan.steps[s];
            const RefactorLeft& l = left[p][s];
            const RefactorState state = refactor_state(step, l);
            const bool back = state == RefactorState::kBack, open_step = state == RefactorState::kOpen;
            const bool opens = back || (open_step && std::exchange(first, false));
            const bool open = opens != turned.contains({plan.path, step.name});
            const u8 ink = state == RefactorState::kDone ? P::kGood : back ? P::kBad : P::kPlain;
            put(std::string(open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 "), P::kQuiet);
            put(state == RefactorState::kDone ? "\xE2\x9C\x93 " : back ? "! " : "  ", ink);
            put(padded(cut(step.name, 44), names + 2), back ? P::kBad : P::kPlain);
            if (step.counted() && step.was > 0) {
                constexpr u64 kBar = 10;
                const u64 was = static_cast<u64>(step.was), gone = was > l.left ? was - l.left : 0;
                const u64 full = l.left ? std::min(gone * kBar / was, kBar - 1) : kBar;
                std::string bar, rest;
                for (u64 i = 0; i < kBar; ++i) (i < full ? bar : rest) += i < full ? "\xE2\x96\x88" : "\xE2\x96\x91";
                put(bar, back ? P::kBad : P::kGood), put(rest + "  ", P::kQuiet);
            } else if (std::ranges::any_of(plan.steps, [](const RefactorStep& x) { return x.counted() && x.was > 0; })) put(std::string(12, ' '), P::kPlain);
            const std::string in = step.gone ? "" : " in " + std::to_string(l.with) + " of " + many(l.files, "file", "files");
            const std::string day = step.done == "yes" ? "" : " " + cut(step.done, 40);
            switch (state) {
                case RefactorState::kOpen:
                    if (!step.counted()) put("to do, ticked by hand", P::kPlain);
                    else if (step.gone && l.left == l.files) put(many(l.left, "file", "files") + " still there" + (step.was > 0 ? " of " + std::to_string(step.was) : ""), P::kPlain);
                    else put(std::to_string(l.left) + " left" + (step.was > 0 ? " of " + std::to_string(step.was) : "") + "," + in, P::kPlain);
                    break;
                case RefactorState::kNothing: put("nothing left, not noted as finished", P::kWarn); break;
                case RefactorState::kDone: put("finished" + day, P::kGood); break;
                case RefactorState::kBack: put("came back, " + std::to_string(l.left) + " left" + in + " (finished" + (day.empty() ? " before" : day) + ")", P::kBad); break;
                case RefactorState::kNoFiles: put("no file is matched by its files", P::kWarn); break;
            }
            end({RefactorLongRow::kStep, p, s, 0});
            if (!open) continue;
            if (!step.why.empty()) put("      " + cut(step.why, 160), P::kQuiet), end({RefactorLongRow::kStep, p, s, 0});
            std::string covers;
            for (const std::string& g : step.files) covers += (covers.empty() ? "" : ", ") + g;
            put("      " + cut(covers.empty() ? "every file" : covers, 120) + (step.gone ? "" : ": " + many(l.files, "file", "files")) +
                (step.to && step.replaces() && l.left ? ", r: replace with \"" + cut(*step.to, 60) + "\"" : ""), P::kQuiet), end({RefactorLongRow::kStep, p, s, 0});
            // Each file with something left: where it is first, and how many.
            struct File {
                size_t place;
                u64 left;
            };
            std::vector<File> with;
            for (size_t i = 0; i < l.places.size(); ++i) {
                if (with.empty() || l.places[with.back().place].path != l.places[i].path) with.push_back({i, 0});
                with.back().left += l.places[i].count;
            }
            size_t wide = 0;
            const size_t shown = std::min(with.size(), kFilesShown);
            auto where = [&](const File& f) { return l.places[f.place].path + (l.places[f.place].text.empty() ? "" : ":" + std::to_string(l.places[f.place].line + 1)); };
            for (size_t i = 0; i < shown; ++i) wide = std::max(wide, std::min<size_t>(columns(where(with[i])), 60));
            for (size_t i = 0; i < shown; ++i) {
                const RefactorPlace& x = l.places[with[i].place];
                const std::string n = std::to_string(with[i].left);
                put("      " + padded(where(with[i]), wide), P::kPlain);
                put(std::string(n.size() < 6 ? 6 - n.size() : 1, ' ') + n + "  ", back ? P::kBad : P::kPlain);
                put(cut(str_trim(x.text.empty() ? std::string_view(x.what) : std::string_view(x.text)), 100), P::kQuiet);
                end({RefactorLongRow::kPlace, p, s, with[i].place});
            }
            if (with.size() > shown) put("      and " + many(with.size() - shown, "more file", "more files") + " (l lists every place)", P::kQuiet), end({RefactorLongRow::kStep, p, s, 0});
        }
        end();
    }
    put("Enter: open it, or fold a step   l: list a step's places   x: a step is finished, or is not", P::kQuiet), end();
    put("r: replace what is left of a step, each change shown first", P::kQuiet), end();
    put("e: the step in its plan   w: write how many there are as the start   n: a new plan", P::kQuiet), end();
    return out;
}

}  // namespace blit
