// The keymap's and the command list's checks (commandcheck.hpp).
#include "commandcheck.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <map>
#include <set>
#include <system_error>
#include <tuple>

#include "keymap.hpp"

namespace blit {

namespace {

// A name's letters and digits in lower case, its words parted by one space.
std::string plain(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Letters put in, taken out, changed or swapped with the next, at most `most` (else most + 1).
size_t distance(std::string_view a, std::string_view b, size_t most) {
    if ((a.size() > b.size() ? a.size() - b.size() : b.size() - a.size()) > most) return most + 1;
    std::vector<size_t> before, prev(b.size() + 1), row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        row[0] = i;
        size_t least = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            row[j] = std::min({prev[j] + 1, row[j - 1] + 1, prev[j - 1] + (a[i - 1] != b[j - 1])});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) row[j] = std::min(row[j], before[j - 2] + 1);
            least = std::min(least, row[j]);
        }
        if (least > most) return most + 1;
        before = prev;
        std::swap(prev, row);
    }
    return std::min(prev[b.size()], most + 1);
}

std::set<std::string> words(const std::string& plain_name) {
    std::set<std::string> out;
    for (size_t at = 0; at < plain_name.size();) {
        const size_t end = std::min(plain_name.find(' ', at), plain_name.size());
        if (end - at > 2) out.insert(plain_name.substr(at, end - at));  // (not "the", well: not "or", "a")
        at = end + 1;
    }
    return out;
}

std::string at_place(const CommandAsk& a) {
    const std::string who = a.owner.empty() ? std::string() : (a.owner.contains('/') || a.owner == "temporary session") ? a.owner : "plugin " + a.owner;  // (a setup's is its file's: scriptsetup.hpp)
    const std::string place = a.where.empty() ? (who.empty() ? std::string("init.lua") : who) : who.empty() ? a.where : a.where + " (" + who + ")";
    return place + ": ";
}

std::string asked(const CommandAsk& a) { return a.how == "blit.keys" ? "blit.keys[\"" + a.title + "\"]" : a.how + " \"" + a.title + "\""; }

}  // namespace

std::string command_nearest(std::string_view title, std::span<const std::string> titles) {
    const std::string want = plain(title);
    if (want.empty()) return {};
    const std::string* best = nullptr;
    const size_t most = std::max<size_t>(1, want.size() / 4);
    size_t least = most + 1;
    for (const std::string& t : titles) {
        const std::string p = plain(t);
        if (p == want) return t;
        if (const size_t d = distance(want, p, most); d < least) least = d, best = &t;
    }
    if (best) return *best;
    // (No spelling near it: the one with most of its words, "Build the project" for "Build project".)
    const std::set<std::string> w = words(want);
    double top = 0.5;
    for (const std::string& t : titles) {
        const std::set<std::string> x = words(plain(t));
        if (w.empty() || x.empty()) continue;
        const auto both = static_cast<double>(std::ranges::count_if(w, [&](const std::string& s) { return x.contains(s); }));
        const double like = 2 * both / static_cast<double>(w.size() + x.size());
        if (like > top) top = like, best = &t;
    }
    return best ? *best : std::string();
}

std::string command_name_wrong(std::string_view title, const CommandNames& names) {
    if (std::ranges::find(names.titles, title) != names.titles.end()) return {};
    for (const auto& [was, now] : names.renamed)
        if (was == title) return "\"" + std::string(title) + "\" is called \"" + now + "\" now (the old name still works)";
    const std::string near = command_nearest(title, names.titles);
    return "no command is called \"" + std::string(title) + "\"" + (near.empty() ? std::string() : " (the nearest: \"" + near + "\")");
}

std::string chord_never(std::string_view notation, bool mac) {
    std::vector<MapKey> keys;
    std::string err;
    if (!parse_keys(notation, "\\", &keys, &err) || keys.empty()) return {};  // (chord_same's and the reader's to say)
    for (const MapKey& k : keys) {
        if (k.kind == MapKey::kFn && (k.ch < 1 || k.ch > 24)) return "there is no F" + std::to_string(k.ch) + " key";
        if (k.kind != MapKey::kChar) {
            if (mac && k.kind == MapKey::kTab && (k.mods & MapKey::kCmd)) return "macOS switches programs with it, and blit never sees it";
            continue;
        }
        const bool chord = k.mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd);
        // (With Ctrl, Alt or Cmd a key comes as the key itself and Shift, not as what it types.)
        if (chord && k.ch < 128 && std::strchr("~!@#$%^&*()_+{}|:\"<>?", static_cast<char>(k.ch)))
            return std::string("with Ctrl, Alt or Cmd a key comes as itself with Shift, not as the \"") + static_cast<char>(k.ch) + "\" it types: write the key, with S-";
    }
    return {};
}

std::string chord_same(std::string_view notation, bool mac) {
    std::vector<MapKey> keys;
    std::string err;
    if (!parse_keys(notation, "\\", &keys, &err) || keys.empty()) return {};
    for (MapKey& k : keys) {
        if (!mac && (k.mods & MapKey::kCmd)) k.mods = static_cast<u8>((k.mods & ~MapKey::kCmd) | MapKey::kCtrl);
        if (k.kind == MapKey::kChar && k.mods && k.ch >= 'A' && k.ch <= 'Z') k.ch += 32, k.mods |= MapKey::kShift;
    }
    return key_notation(keys);
}

CommandFindings command_asks_check(std::span<const CommandAsk> asks, const CommandNames& names, bool mac, const std::function<std::string(const std::string&)>& shadow) {
    CommandFindings out;
    auto say = [](std::vector<KeyConflict>* to, const CommandAsk& a, std::string text) {
        KeyConflict c{at_place(a), std::move(text), a.where, false, {}, {}};
        if (std::ranges::none_of(*to, [&](const KeyConflict& x) { return x.who == c.who && x.text == c.text; })) to->push_back(std::move(c));
    };
    std::map<std::string, const CommandAsk*> given;
    for (const CommandAsk& a : asks) {
        if (const std::string wrong = command_name_wrong(a.title, names); !wrong.empty()) say(&out.names, a, a.how + ": " + wrong);
        if (!a.error.empty()) say(&out.chords, a, asked(a) + ": " + a.error);
        for (const std::string& c : a.chords) {
            const std::string same = chord_same(c, mac);
            if (same.empty()) continue;
            if (const std::string never = chord_never(c, mac); !never.empty()) say(&out.chords, a, asked(a) + ": " + c + " never comes: " + never);
            const auto [it, fresh] = given.emplace(same, &a);
            if (!fresh && it->second->title != a.title)
                say(&out.twice, a, c + " is given to \"" + a.title + "\", and was to \"" + it->second->title + "\"" +
                                       (it->second->where.empty() ? std::string() : " at " + it->second->where) + ": only the last has it");
            it->second = &a;
            if (shadow)
                if (const std::string whose = shadow(c); !whose.empty()) say(&out.shadowed, a, c + " for \"" + a.title + "\" is " + whose);
        }
    }
    return out;
}

std::vector<BuildProblem> key_problems(std::span<const KeyConflict> conflicts, bool meant, const std::function<std::string(const std::string&)>& file) {
    // "plugins/x/plugin/y.lua:12": the file's path, and the line (0: it names none).
    auto place = [&](const std::string& where, std::string* path) -> u32 {
        const size_t colon = where.rfind(':');
        u32 line = 0;
        if (colon == std::string::npos || std::from_chars(where.data() + colon + 1, where.data() + where.size(), line).ec != std::errc() || !line) return 0;
        *path = file(where.substr(0, colon));
        return path->empty() ? 0 : line;
    };
    std::vector<BuildProblem> out;
    std::set<std::tuple<std::string, u32, std::string>> had;
    for (const KeyConflict& c : conflicts) {
        if (c.meant && !meant) continue;
        BuildProblem p;
        p.line = place(c.where, &p.path);
        if (!p.line || !had.emplace(p.path, p.line, c.text).second) continue;
        p.severity = c.meant ? 3 : 2;
        p.message = c.text;
        p.code = "key-conflict";
        BuildNote n;
        if (n.line = place(c.other_where, &n.path); n.line) {
            n.message = c.other;
            p.notes.push_back(std::move(n));
        }
        out.push_back(std::move(p));
    }
    std::ranges::stable_sort(out, [](const BuildProblem& a, const BuildProblem& b) { return std::tie(a.path, a.line) < std::tie(b.path, b.line); });
    return out;
}

std::string command_table_check(const CommandNames& names) {
    std::string out;
    std::set<std::string_view> seen;
    std::map<std::string, std::string> like;
    for (const std::string& t : names.titles) {
        if (t.empty()) {
            out += "a command has no title\n";
            continue;
        }
        if (!seen.insert(t).second) {
            out += "two commands are called \"" + t + "\"\n";
            continue;
        }
        if (const auto [it, fresh] = like.emplace(plain(t), t); !fresh) out += "\"" + t + "\" and \"" + it->second + "\" differ only in case or punctuation\n";
        if (t.front() == ' ' || t.back() == ' ' || t.find("  ") != std::string::npos) out += "\"" + t + "\" has spaces to spare\n";
        if (t.find("...") != std::string::npos) out += "\"" + t + "\" has three dots for an ellipsis\n";
    }
    for (const auto& [was, now] : names.renamed) {
        if (seen.contains(was)) out += "\"" + was + "\" is kept as an old name, but a command is called that\n";
        if (!seen.contains(now)) out += "\"" + was + "\" is said to be \"" + now + "\" now, which no command is called\n";
    }
    return out;
}

}  // namespace blit
