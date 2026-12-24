// Amaranth (a hardware language in Python) for the adapter (hdlgen.hpp).
// The Verilog it writes, through yosys, has an attribute before each
// module, declaration and statement: (* src = "/work/counter.py:11" *).
// Yosys gives a wire the place of another one it put together with it, and
// a clock has a place in Amaranth's own files, so a name is looked up in its
// class first. A module is named by its path (top.u_counter); its place is
// in its class's elaborate().
#include <algorithm>
#include <cctype>
#include <charconv>

#include "hdlbuild.hpp"
#include "hdlgen.hpp"

namespace blit {

namespace {

std::vector<HdlMark> marks(std::string_view verilog, std::string_view) {
    std::vector<HdlMark> out;
    std::vector<std::pair<HdlPlace, bool>> waiting;  // (said on lines of their own, for the statement after them)
    size_t open = 0;                                 // (1 + the mark whose statement is still going on)
    int deep = 0;                                    // (its begins without an end)
    u32 ln = 0;
    HdlPlace next;
    bool has_next = false;
    for (size_t at = 0; at < verilog.size();) {
        const size_t nl = std::min(verilog.find('\n', at), verilog.size());
        const std::string_view line = verilog.substr(at, nl - at);
        at = nl + 1;
        ++ln;
        const size_t lead = line.find_first_not_of(" \t");
        if (lead == std::string_view::npos) continue;
        static constexpr std::string_view kSrc = "src = \"";
        HdlPlace said;
        if (const size_t s = line.find(kSrc); s != std::string_view::npos) {  // "FILE:LINE", more of them after a |
            std::string_view v = line.substr(s + kSrc.size());
            v = v.substr(0, v.find_first_of("\"|"));
            if (const size_t c = v.rfind(':'); c != std::string_view::npos && c > 0) {
                u32 n = 0;
                std::from_chars(v.data() + c + 1, v.data() + v.size(), n);
                if (n) said = {std::string(v.substr(0, c)), n, 0};
            }
        }
        if (line.substr(lead).starts_with("(*") && line.substr(line.find_last_not_of(" \t\r") - 1).starts_with("*)")) {
            if (said.line) next = std::move(said), has_next = true;
            continue;
        }
        if (said.line) has_next = false, next = {};
        if (said.line || has_next) {
            out.push_back({ln, 0, ln, said.line ? std::move(said) : std::move(next), false});
            next = {}, has_next = false;
            open = line.substr(lead).starts_with("module") ? 0 : out.size(), deep = 0;
        }
        if (!open) continue;
        // (a statement of several lines: to its ;, or the end of its begin)
        out[open - 1].last = ln;
        for (size_t i = 0; i < line.size();) {
            if (!std::isalpha(static_cast<unsigned char>(line[i]))) {
                ++i;
                continue;
            }
            size_t e = i;
            while (e < line.size() && (std::isalnum(static_cast<unsigned char>(line[e])) || line[e] == '_' || line[e] == '$')) ++e;
            const std::string_view w = line.substr(i, e - i);
            const bool plain = i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t';
            if (plain && (w == "begin" || w == "case" || w == "casez")) ++deep;
            if (plain && (w == "end" || w == "endcase")) --deep;
            i = e;
        }
        const std::string_view tail = line.substr(0, line.find_last_not_of(" \t\r") + 1);
        if (deep <= 0 && (tail.ends_with(';') || tail.ends_with("end") || tail.ends_with("endcase"))) open = 0;
    }
    return out;
}

bool is(const std::vector<GenTok>& t, size_t i, std::string_view text) { return i < t.size() && t[i].kind != GenTok::kString && t[i].text == text; }

// A dotted name from t[*i] (self.count), its parts' places kept; *i goes past it.
std::vector<const GenTok*> chain(const std::vector<GenTok>& t, size_t* i, size_t end) {
    std::vector<const GenTok*> out;
    while (*i < end && t[*i].kind == GenTok::kIdent) {
        out.push_back(&t[*i]);
        ++*i;
        if (!is(t, *i, ".") || *i + 1 >= end || t[*i + 1].kind != GenTok::kIdent) break;
        ++*i;
    }
    return out;
}

// What a statement of a class declares: a port of its annotations or its
// signature, a signal, a submodule.
void statement(const std::string& path, const std::vector<GenTok>& t, size_t b, size_t e, bool in_method, size_t* submodules, HdlOriginal* o) {
    using Name = HdlOriginal::Name;
    auto find = [&](std::string_view written) {
        const auto it = std::ranges::find(o->names, written, &Name::written);
        return it == o->names.end() ? nullptr : &*it;
    };
    auto add = [&](std::string made, const GenTok& at, std::string of = {}) {
        if (Name* had = find(at.text)) {
            if (had->of.empty() && !of.empty() && std::isupper(static_cast<unsigned char>(of[0]))) had->of = std::move(of);
            return;
        }
        o->names.push_back({std::move(made), at.text, {path, at.line, at.col + (at.kind == GenTok::kString ? 1 : 0)}, 0, 0, std::move(of)});
    };
    if (!in_method && t[b].kind == GenTok::kIdent && is(t, b + 1, ":") && e - b > 2) return add(t[b].text, t[b]);  // led: Out(4)
    for (size_t i = b; i + 3 < e; ++i)  // {"en": In(1)}
        if (t[i].kind == GenTok::kString && is(t, i + 1, ":") && !t[i].text.empty()) {
            size_t k = i + 2;
            const std::vector<const GenTok*> c = chain(t, &k, e);
            if (!c.empty() && (c.back()->text == "In" || c.back()->text == "Out") && is(t, k, "(")) add(t[i].text, t[i]);
        }
    // Its targets, each with an = after it, then the first call of what they are given.
    std::vector<std::vector<const GenTok*>> targets;
    size_t i = b;
    bool added = false;  // (+=)
    for (;;) {
        size_t k = i;
        std::vector<const GenTok*> c = chain(t, &k, e);
        if (c.empty()) break;
        if (is(t, k, "[") && k + 2 < e && t[k + 1].kind == GenTok::kString && is(t, k + 2, "]")) c.push_back(&t[k + 1]), k += 3;  // m.submodules["a"]
        if (is(t, k, "+") && is(t, k + 1, "=")) added = true, ++k;
        if (!is(t, k, "=") || is(t, k + 1, "=")) break;
        targets.push_back(std::move(c));
        i = k + 1;
    }
    if (targets.empty() || i >= e) return;
    size_t k = i;
    const std::vector<const GenTok*> given = chain(t, &k, e);
    std::string of = !given.empty() && is(t, k, "(") ? given.back()->text : std::string();
    std::string named;  // Signal(4, name="count")
    if (!of.empty())
        for (size_t p = k + 1; p + 2 < e; ++p)
            if (is(t, p, "name") && is(t, p + 1, "=") && t[p + 2].kind == GenTok::kString) named = t[p + 2].text;
    const std::string var = of.empty() && k >= e && (given.size() == 1 || (given.size() == 2 && given[0]->text == "self")) ? given.back()->text : std::string();  // m.submodules.u = counter
    if (const Name* n = var.empty() ? nullptr : find(var)) of = n->of;
    std::string made;  // (the submodule they are one of the names of)
    for (const auto& c : targets)
        if (c.size() >= 2 && c[1]->text == "submodules") {
            const GenTok& last = *c.back();
            made = c.size() == 3 ? last.text : "U$" + std::to_string(*submodules);
            ++*submodules;
            if (c.size() == 3 || added) o->names.insert(o->names.begin(), {made, last.text, {path, last.line, last.col + (last.kind == GenTok::kString ? 1 : 0)}, 0, 0, of});
        }
    if (!made.empty() && !var.empty())
        for (Name& n : o->names)
            if (n.written == var) n.made = made;
    if (added) return;
    for (const auto& c : targets) {
        if (c.size() >= 2 && c[1]->text == "submodules") continue;
        if (c.size() == 1 || (c.size() == 2 && c[0]->text == "self")) add(!made.empty() ? made : !named.empty() ? named : c.back()->text, *c.back(), of);
    }
}

std::vector<HdlOriginal> read(const std::string& path, std::string_view text) {
    const std::vector<GenTok> t = gen_tokens(text, {.comment = "#", .triple = true, .single = true});
    std::vector<HdlOriginal> done;
    struct Open {
        HdlOriginal o;
        u32 indent = 0;
        u32 method = 0;  // (1 + the indent of the def it is in; 0: none)
        size_t submodules = 0;
    };
    std::vector<Open> open;
    u32 last = 0;  // (the last line of the statement before)
    auto close = [&](u32 indent) {
        while (!open.empty() && open.back().indent >= indent) {
            open.back().o.last = last;
            done.push_back(std::move(open.back().o));
            open.pop_back();
        }
    };
    for (size_t b = 0; b < t.size() && t[b].kind != GenTok::kEnd;) {
        if (is(t, b, ";")) {
            ++b;
            continue;
        }
        size_t e = b;
        int deep = 0;
        for (; t[e].kind != GenTok::kEnd; ++e) {
            if (e > b && deep <= 0 && (t[e].first || is(t, e, ";"))) break;
            if (t[e].kind != GenTok::kMark) continue;
            const char c = t[e].text[0];
            if (c == '(' || c == '[' || c == '{') ++deep;
            else if (c == ')' || c == ']' || c == '}') --deep;
        }
        const u32 indent = t[b].indent;
        if (t[b].first) {
            close(indent);
            if (!open.empty() && open.back().method && indent < open.back().method) open.back().method = 0;
        }
        const size_t def = is(t, b, "async") ? b + 1 : b;
        if (is(t, b, "class") && t[b + 1].kind == GenTok::kIdent) {
            Open c;
            c.indent = indent;
            c.o.name = t[b + 1].text, c.o.at = {path, t[b + 1].line, t[b + 1].col};
            if (is(t, b + 2, "("))
                for (size_t k = b + 3; k < e && !is(t, k, ")");) {
                    const std::vector<const GenTok*> base = chain(t, &k, e);
                    if (!base.empty() && !is(t, k, "=")) c.o.bases.push_back(base.back()->text);
                    if (base.empty() || !is(t, k, ")")) ++k;
                }
            c.o.hardware = std::ranges::any_of(c.o.bases, [](const std::string& x) { return x == "Component" || x == "Elaboratable"; });
            open.push_back(std::move(c));
        } else if (is(t, def, "def") && !open.empty()) {
            if (!open.back().method) {
                open.back().method = indent + 1;
                if (t[def + 1].text == "elaborate") open.back().o.hardware = true;
            }
        } else if (!open.empty()) {
            statement(path, t, b, e, open.back().method != 0, &open.back().submodules, &open.back().o);
        }
        last = e > b ? t[e - 1].line : t[b].line;
        b = e;
    }
    close(0);
    std::ranges::sort(done, {}, [](const HdlOriginal& o) { return o.at.line; });
    return done;
}

bool wrote(std::string_view verilog) { return verilog.find("generator = \"Amaranth\"") != std::string_view::npos; }

}  // namespace

HdlFrontend hdl_amaranth() {
    return {.name = "Amaranth",
            .endings = {".py"},
            .own = amaranth_text,
            .project = amaranth_project,
            .wrote = wrote,
            .marks = marks,
            .read = read,
            .exact = false,
            .attributes = true,
            .comment = "#",
            .top = "top",
            .join = "__",
            .assign = ".eq(",
            .make = "amaranth.back.verilog.convert()",
            .test_at = nullptr};
}

}  // namespace blit
