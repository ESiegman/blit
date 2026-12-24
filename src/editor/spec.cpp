// What the specifications' checkers share (spec.hpp): which there are and
// how they are found on a machine, values and what changed between two
// states, their scripts' parts, and the trace format two of them write.
#include <algorithm>
#include <cctype>

#include "json.hpp"
#include "shell.hpp"
#include "spec.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kPart = "=== blit spec ";

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

const char* brackets(u8 kind) { return kind == SpecValue::kList ? "[]" : "{}"; }

bool same_parts(const std::vector<SpecPart>& a, const std::vector<SpecPart>& b) {
    return std::ranges::equal(a, b, [](const SpecPart& x, const SpecPart& y) { return x.name == y.name && x.value == y.value; });
}

const SpecValue* part_of(const std::vector<SpecPart>& in, const std::string& name) {
    const auto it = std::ranges::find(in, name, &SpecPart::name);
    return it == in.end() ? nullptr : &it->value;
}

void changed(const std::string& what, const SpecValue& a, const SpecValue& b, std::vector<SpecChange>* out) {
    if (a == b) return;
    if (a.kind == b.kind && a.text == b.text) {
        if (a.kind == SpecValue::kMap || a.kind == SpecValue::kRecord) {
            const auto named = [&](const std::string& k) { return a.kind == SpecValue::kRecord ? what + "." + k : what + "[" + k + "]"; };
            for (const SpecPart& p : a.parts)
                if (const SpecValue* now = part_of(b.parts, p.name)) changed(named(p.name), p.value, *now, out);
                else out->push_back({named(p.name), spec_text(p.value), "gone"});
            for (const SpecPart& p : b.parts)
                if (!part_of(a.parts, p.name)) out->push_back({named(p.name), "", "is " + spec_text(p.value)});
            return;
        }
        if (a.kind == SpecValue::kSet) {
            std::string gains, loses;
            const auto lacks = [](const std::vector<SpecPart>& in, const SpecValue& v) { return std::ranges::none_of(in, [&](const SpecPart& p) { return p.value == v; }); };
            for (const SpecPart& p : b.parts)
                if (lacks(a.parts, p.value)) gains += (gains.empty() ? "" : ", ") + spec_text(p.value);
            for (const SpecPart& p : a.parts)
                if (lacks(b.parts, p.value)) loses += (loses.empty() ? "" : ", ") + spec_text(p.value);
            if (gains.empty() && loses.empty()) return;  // (the same set, told in another order)
            out->push_back({what, "", (gains.empty() ? "" : "gains " + gains) + (gains.empty() || loses.empty() ? "" : ", ") + (loses.empty() ? "" : "loses " + loses)});
            return;
        }
        if (a.kind == SpecValue::kList && a.parts.size() == b.parts.size()) {
            for (size_t i = 0; i < a.parts.size(); ++i) changed(what + "[" + std::to_string(i + 1) + "]", a.parts[i].value, b.parts[i].value, out);
            return;
        }
    }
    out->push_back({what, spec_text(a), spec_text(b)});
}

// ---- the Informal Trace Format's values

SpecValue itf_value(json::Value v) {
    SpecValue out;
    const auto take = [&](json::Value list, u8 kind) {
        out.kind = kind;
        for (const json::Value x : list) out.parts.push_back({"", itf_value(x)});
    };
    if (v.is_string()) out.text = spec_string(v.str());
    else if (v.is_number()) out.text = v.number_text();
    else if (v.type() == json::Type::Bool) out.text = v.boolean() ? "true" : "false";
    else if (v.is_array()) take(v, SpecValue::kList);
    else if (v.is_object()) {
        if (const json::Value big = v["#bigint"]) out.text = big.str();
        else if (const json::Value set = v["#set"]) take(set, SpecValue::kSet);
        else if (const json::Value tup = v["#tup"]) take(tup, SpecValue::kList);
        else if (const json::Value odd = v["#unserializable"]) out.text = odd.str();
        else if (const json::Value map = v["#map"]) {
            out.kind = SpecValue::kMap;
            for (const json::Value pair : map) out.parts.push_back({spec_text(itf_value(pair.at(0))), itf_value(pair.at(1))});
        } else if (const json::Value tag = v["tag"]; tag.is_string() && v["value"]) {
            // A variant: its name, and what it holds unless that is nothing.
            const json::Value held = v["value"];
            const bool nothing = held["tag"].str() == "UNIT" || (held["#tup"].exists() && !held["#tup"].size());
            if (!nothing) out = {SpecValue::kList, {}, {{"", itf_value(held)}}};
            out.text = tag.str();
        } else {
            out.kind = SpecValue::kRecord;
            for (const json::Value m : v)
                if (m.key() != "#meta") out.parts.push_back({std::string(m.key()), itf_value(m)});
        }
    }
    return out;
}

}  // namespace

const std::vector<SpecChecker>& spec_checkers() {
    static const std::vector<SpecChecker> all = {kSpecQuint, kSpecTlc, kSpecApalache, kSpecAlloy};
    return all;
}

bool spec_language(std::string_view language) {
    return std::ranges::any_of(spec_checkers(), [&](const SpecChecker& c) { return language == c.language; });
}

bool spec_failed(const SpecProperty& p) {
    return p.verdict == SpecProperty::kBroken || ((p.verdict == SpecProperty::kNone || p.verdict == SpecProperty::kShown) && !p.wanted);
}

// ---- values

bool operator==(const SpecValue& a, const SpecValue& b) {
    if (a.kind != b.kind || a.text != b.text || a.parts.size() != b.parts.size()) return false;
    return same_parts(a.parts, b.parts);
}

std::string spec_string(std::string_view s) {
    if (!s.empty() && !std::isdigit(static_cast<unsigned char>(s[0])) && std::ranges::all_of(s, word_char)) return std::string(s);
    return json::quoted(s);
}

std::string spec_text(const SpecValue& v) {
    if (v.kind == SpecValue::kPlain) return v.text;
    std::string in;
    for (const SpecPart& p : v.parts) in += (in.empty() ? "" : ", ") + (p.name.empty() ? "" : p.name + (v.kind == SpecValue::kRecord ? ": " : " \xE2\x86\x92 ")) + spec_text(p.value);
    if (!v.text.empty()) return v.text + "(" + in + ")";
    return brackets(v.kind)[0] + in + brackets(v.kind)[1];
}

std::vector<SpecChange> spec_changes(const SpecState& before, const SpecState& after) {
    std::vector<SpecChange> out;
    for (const SpecPart& p : after.vars)
        if (const SpecValue* was = part_of(before.vars, p.name)) changed(p.name, *was, p.value, &out);
        else out.push_back({p.name, "", "is " + spec_text(p.value)});
    return out;
}

// ---- finding the checkers

std::string spec_probe(const std::vector<std::string>& folders) {
    // Where a Java program's file may be: the user's folders, then where the
    // TLA+ Toolbox, VS Code's extensions and package managers put theirs.
    std::string dirs;
    for (const std::string& f : folders) dirs += " " + (f.starts_with("~/") ? "\"$HOME\"/" + sh_word(f.substr(2)) : sh_word(f));
    std::string s = "java=$(command -v java)\n"
                    "tool() { for n in $2; do for p in \"$(command -v \"$n\")\"";
    for (const std::string& f : folders) s += " " + (f.starts_with("~/") ? "\"$HOME\"/" + sh_word(f.substr(2)) : sh_word(f)) + "/\"$n\"";
    s += "; do [ -n \"$p\" ] && [ -x \"$p\" ] && [ ! -d \"$p\" ] && printf '%s %s\\n' \"$1\" \"$p\" && return 0; done; done; return 1; }\n"
         "jar() { [ -n \"$java\" ] || return 1; for d in" + dirs +
         " \"$HOME\" \"$HOME\"/.local/share/tla \"$HOME\"/.local/share/alloy \"$HOME\"/.local/lib \"$HOME\"/.vscode/extensions/*/tools"
         " \"/Applications/TLA+ Toolbox.app/Contents/Eclipse\" /opt/homebrew/share/java /usr/local/share/java /usr/share/java /usr/local/lib /opt/tla* /opt/alloy*; do "
         "for f in \"$d\"/$2; do [ -f \"$f\" ] && printf 'jar %s %s\\n' \"$1\" \"$f\" && return 0; done; done; return 1; }\n";
    for (const SpecChecker& c : spec_checkers()) {
        const std::string id = c.id;
        std::string names, readers;
        for (const char* n : c.commands) names += (names.empty() ? "" : " ") + std::string(n);
        for (const char* n : c.readers) readers += (readers.empty() ? "" : " ") + std::string(n);
        std::string line = "tool 'run " + id + "' '" + names + "'";
        if (!readers.empty()) line = "{ " + line + " && { tool 'read " + id + "' '" + readers + "' || :; }; }";
        if (*c.jar) line += " || jar " + id + " '" + c.jar + "'";
        s += line + "\n";
    }
    return s + "exit 0\n";
}

std::map<std::string, SpecTool> spec_found(std::string_view out) {
    std::map<std::string, SpecTool> found;
    for (std::string_view line : str_split(out, '\n')) {
        line = str_trim(line);
        const size_t a = line.find(' '), b = a == std::string_view::npos ? a : line.find(' ', a + 1);
        if (b == std::string_view::npos) continue;
        const std::string_view what = line.substr(0, a), id = line.substr(a + 1, b - a - 1), path = line.substr(b + 1);
        const auto c = std::ranges::find(spec_checkers(), id, &SpecChecker::id);
        if (c == spec_checkers().end()) continue;
        SpecTool& t = found[std::string(id)];
        if (what == "run") {
            t.run = sh_word(path);
            if (c->readers.empty()) t.read = t.run;
        } else if (what == "read") {
            t.read = sh_word(path);
        } else if (what == "jar") {
            const auto java = [&](std::string how) {
                if (const size_t at = how.find("JAR"); at != std::string::npos) how.replace(at, 3, sh_word(path));
                return how.empty() ? how : "java " + how;
            };
            t.run = java(c->jar_run), t.read = java(c->jar_read);
        }
    }
    std::erase_if(found, [](const auto& f) { return f.second.run.empty(); });
    return found;
}

std::string spec_missing(std::string_view language, const std::string& host) {
    std::string names, homes;
    size_t n = 0;
    for (const SpecChecker& c : spec_checkers())
        if (language == c.language) {
            names += (n ? " nor " : "") + std::string(c.name), homes += (n ? ", or " : "") + std::string(c.name) + " (" + c.home + ")";
            ++n;
        }
    return (n > 1 ? "Neither " + names + " was found on " : names + " was not found on ") + (host.empty() ? std::string("this machine") : host) + ". Install " + homes +
           ", and name its folder in blit.opt.spec.path if it is not on PATH";
}

// ---- scripts

std::string spec_part(std::string_view name, std::string_view command, std::string_view of) {
    return "printf '\\n" + std::string(kPart) + std::string(name) + (of.empty() ? "\\n'" : " %s\\n' " + std::string(of)) + "; " + std::string(command) + "\n";
}

std::map<std::string, std::string> spec_parts(std::string_view out) {
    std::map<std::string, std::string> parts;
    std::string* in = nullptr;
    for (const std::string_view line : str_split(out, '\n')) {
        if (line.starts_with(kPart)) {
            in = &parts[std::string(line.substr(kPart.size()))];
            continue;
        }
        if (in) in->append(line).push_back('\n');
    }
    return parts;
}

std::string spec_script(const SpecAsk& ask, const std::string& body) {
    return "d=$(mktemp -d \"${TMPDIR:-/tmp}/blit-spec-XXXXXX\") || exit 1\n"
           "trap 'rm -rf \"$d\"' EXIT\ntrap 'exit 1' HUP INT TERM\n"
           "cd " + sh_word(std::string(path_dir(ask.file))) + " || exit 1\n" + body;
}

std::string spec_plain(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
            i += 2;
            while (i < s.size() && (s[i] < '@' || s[i] > '~')) ++i;
            continue;
        }
        if (s[i] != '\r') out += s[i];
    }
    return out;
}

u32 spec_defined_at(std::string_view text, const std::vector<std::string_view>& before, std::string_view name) {
    u32 no = 0;
    for (std::string_view line : str_split(text, '\n')) {
        ++no;
        line = str_trim(line);
        // The words before the name, all of them (none: the name comes first).
        bool any = before.empty();
        for (bool more = true; more;) {
            more = false;
            for (const std::string_view w : before)
                if (line.starts_with(w) && line.size() > w.size() && !word_char(line[w.size()])) line = str_trim(line.substr(w.size())), more = any = true;
        }
        if (any && line.starts_with(name) && (line.size() == name.size() || !word_char(line[name.size()]))) return no;
    }
    return 0;
}

bool spec_itf(std::string_view text, SpecTrace* out) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root()["states"].is_array()) return false;
    const json::Value root = doc.root();
    std::vector<std::string> vars;
    for (const json::Value v : root["vars"]) {
        std::string n(v.str());
        if (!n.starts_with("mbt::") && std::ranges::find(vars, n) == vars.end()) vars.push_back(std::move(n));
    }
    // (A module's own variables, "bank::balance": by their names, where no other has the same.)
    const auto short_name = [&](const std::string& n) {
        const auto last = [](const std::string& x) { return x.rfind("::") == std::string::npos ? x : x.substr(x.rfind("::") + 2); };
        return std::ranges::count(vars, last(n), last) == 1 ? last(n) : n;
    };
    *out = {};
    for (const json::Value s : root["states"]) {
        SpecState st;
        for (const std::string& n : vars)
            if (const json::Value v = s[n]; v.exists()) st.vars.push_back({short_name(n), itf_value(v)});
        // What Quint tells for tests made of a model: the action taken, and
        // what it was taken with, in the order of its choices.
        if (const std::string_view act = s["mbt::actionTaken"].str(); !act.empty() && !out->states.empty()) {
            st.action = act;
            std::string with;
            for (const json::Value p : s["mbt::nondetPicks"])
                if (p["tag"].str() == "Some") with += (with.empty() ? "" : ", ") + spec_text(itf_value(p["value"]));
            if (!with.empty()) st.action += "(" + with + ")";
        }
        out->states.push_back(std::move(st));
    }
    if (const json::Value loop = root["loop"]; loop.is_number() && loop.integer() >= 0 && static_cast<size_t>(loop.integer()) < out->states.size())
        out->back = static_cast<int>(loop.integer());
    return !out->states.empty();
}

}  // namespace blit
