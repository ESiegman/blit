// SpinalHDL (a hardware language in Scala) for the adapter (hdlgen.hpp).
// With genLineComments its Verilog says where each assignment came from
// (`assign io_led = total; // @ Counter.scala l27`, the file's name alone);
// of its declarations it says nothing. So those are found by name: a
// module is a class's (Counter, a second one of other parameters
// Counter_1), a signal the class's val, a Bundle's or an Area's with the
// val that holds it before it (io.en: io_en, fsm.state: fsm_state).
#include <algorithm>
#include <cctype>
#include <charconv>
#include <utility>

#include "hdlbuild.hpp"
#include "hdlgen.hpp"

namespace blit {

namespace {

std::vector<HdlMark> marks(std::string_view verilog, std::string_view) {
    std::vector<HdlMark> out;
    u32 ln = 0;
    for (size_t at = 0; at < verilog.size();) {
        const size_t nl = std::min(verilog.find('\n', at), verilog.size());
        std::string_view line = verilog.substr(at, nl - at);
        at = nl + 1;
        ++ln;
        size_t c = line.rfind("// @ ");
        if (c == std::string_view::npos) c = line.rfind("-- @ ");  // (its VHDL)
        if (c == std::string_view::npos) continue;
        line.remove_prefix(c + 5);
        line = line.substr(0, line.find_last_not_of(" \t\r") + 1);
        const size_t l = line.rfind(" l");
        if (l == std::string_view::npos || l == 0) continue;
        u32 n = 0;
        std::from_chars(line.data() + l + 2, line.data() + line.size(), n);
        if (n) out.push_back({ln, 0, ln, {std::string(line.substr(0, l)), n, 0}, false});
    }
    return out;
}

bool is(const std::vector<GenTok>& t, size_t i, std::string_view text) { return i < t.size() && t[i].kind != GenTok::kString && t[i].text == text; }

size_t after_group(const std::vector<GenTok>& t, size_t at) {
    int deep = 0;
    for (; at < t.size() && t[at].kind != GenTok::kEnd; ++at) {
        if (t[at].kind != GenTok::kMark) continue;
        const char c = t[at].text[0];
        if (c == '(' || c == '[' || c == '{') ++deep;
        else if ((c == ')' || c == ']' || c == '}') && --deep == 0) return at + 1;
    }
    return at;
}

std::vector<HdlOriginal> read(const std::string& path, std::string_view text) {
    const std::vector<GenTok> t = gen_tokens(text, {.comment = "//", .blocks = true, .triple = true});
    std::vector<HdlOriginal> out;
    struct Brace {
        enum Kind : u8 { kClass, kScope, kDef, kOther } kind = kOther;
        size_t original = 0;         // (a class's: into out)
        std::string prefix;          // (a scope's: "io.")
        std::vector<size_t> names;   // (those declared in it, into its class's)
        u32 line = 0;
    };
    std::vector<Brace> open;
    Brace next;  // (what the next { opens)
    auto shut = [&](u32 line) {
        const Brace b = std::move(open.back());
        open.pop_back();
        if (b.kind == Brace::kClass) out[b.original].last = line;
        if (b.kind == Brace::kScope)
            for (const size_t n : b.names)
                if (HdlOriginal::Name& x = out[b.original].names[n]; !x.from) x.from = b.line, x.to = line;  // (the innermost scope's)
    };
    for (size_t i = 0; i < t.size() && t[i].kind != GenTok::kEnd; ++i) {
        if (t[i].kind == GenTok::kMark) {
            if (t[i].text == "{") {
                next.line = t[i].line;
                open.push_back(std::exchange(next, {}));
            } else if (t[i].text == "}" && !open.empty()) {
                shut(t[i].line);
                next = {};
            }
            continue;
        }
        if (t[i].kind != GenTok::kIdent) continue;
        const std::string& w = t[i].text;
        if ((w == "class" || w == "trait" || w == "object") && t[i + 1].kind == GenTok::kIdent) {
            HdlOriginal o;
            o.name = t[i + 1].text, o.at = {path, t[i + 1].line, t[i + 1].col};
            size_t k = i + 2;
            while (is(t, k, "[") || is(t, k, "(") || is(t, k, "private") || is(t, k, "protected") || is(t, k, "implicit")) k = is(t, k, "[") || is(t, k, "(") ? after_group(t, k) : k + 1;
            while (is(t, k, "extends") || is(t, k, "with")) {
                ++k;
                std::string base;
                while (t[k].kind == GenTok::kIdent) {
                    base = t[k++].text;
                    if (!is(t, k, ".")) break;
                    ++k;
                }
                while (is(t, k, "[") || is(t, k, "(")) k = after_group(t, k);
                if (base.empty()) break;
                o.bases.push_back(std::move(base));
            }
            o.last = t[k - 1].line;
            o.hardware = std::ranges::any_of(o.bases, [](const std::string& b) { return b == "Component" || b == "BlackBox"; });
            out.push_back(std::move(o));
            next = {};
            if (is(t, k, "{")) next.kind = Brace::kClass, next.original = out.size() - 1;
            i = k - 1;
            continue;
        }
        if (w == "def") {
            next = {};
            next.kind = Brace::kDef;
            continue;
        }
        // The class it is in, and the scopes between.
        size_t cls = open.size();
        bool in_def = false;
        std::string prefix;
        for (size_t b = open.size(); b-- > 0 && cls == open.size();) {
            if (open[b].kind == Brace::kDef) in_def = true;
            if (open[b].kind == Brace::kScope) prefix = open[b].prefix + prefix;
            if (open[b].kind == Brace::kClass) cls = b;
        }
        if (cls == open.size() || in_def) continue;
        HdlOriginal& o = out[open[cls].original];
        if (w == "noIoPrefix" && is(t, i + 1, "(")) {
            for (HdlOriginal::Name& n : o.names)
                if (n.made.starts_with("io_")) n.made.erase(0, 3);
            continue;
        }
        if (w != "val" && w != "var") continue;
        next = {};
        std::vector<const GenTok*> named;
        size_t k = i + 1;
        const bool several = is(t, k, "(");  // val (a, b) =
        if (several) ++k;
        while (t[k].kind == GenTok::kIdent) {
            named.push_back(&t[k++]);
            if (!is(t, k, ",")) break;
            ++k;
        }
        if (several && is(t, k, ")")) ++k;
        if (is(t, k, ":")) {  // (its type)
            ++k;
            while (t[k].kind != GenTok::kEnd && !t[k].first && !is(t, k, "=")) k = is(t, k, "[") || is(t, k, "(") ? after_group(t, k) : k + 1;
        }
        std::string of;
        bool made_new = false;
        size_t q = k + 1;
        if (is(t, k, "=")) {
            if (is(t, q, "new")) made_new = true, ++q;
            while (t[q].kind == GenTok::kIdent) {
                of = t[q++].text;
                if (!is(t, q, ".")) break;
                ++q;
            }
        } else {
            q = k;
        }
        const bool type = !of.empty() && std::isupper(static_cast<unsigned char>(of[0]));
        for (const GenTok* n : named) {
            std::string written = prefix + n->text, made = written;
            std::ranges::replace(made, '.', '_');
            for (size_t b = cls + 1; b < open.size(); ++b)
                if (open[b].kind == Brace::kScope) open[b].names.push_back(o.names.size());
            o.names.push_back({std::move(made), std::move(written), {path, n->line, n->col}, 0, 0, type ? of : std::string()});
        }
        if (named.empty() || !type) continue;
        while (is(t, q, "[") || is(t, q, "(")) q = after_group(t, q);
        while (is(t, q, "with") && t[q + 1].kind == GenTok::kIdent) q += 2;
        if (is(t, q, "{") && (made_new || of.ends_with("Area") || of == "Bundle")) next.kind = Brace::kScope, next.original = open[cls].original, next.prefix = named[0]->text + ".", i = q - 1;
        else i = k;
    }
    while (!open.empty()) shut(t.back().line);
    for (HdlOriginal& o : out)  // (a class whose base is one of the project's own is known by its io)
        if (!o.hardware) o.hardware = !o.bases.empty() && std::ranges::any_of(o.names, [](const HdlOriginal::Name& n) { return n.written == "io"; });
    return out;
}

bool own(std::string_view text) { return text.find("spinal.") != std::string_view::npos; }

bool wrote(std::string_view verilog) { return verilog.substr(0, 4096).find(" Generator : SpinalHDL") != std::string_view::npos; }

}  // namespace

HdlFrontend hdl_spinal() {
    return {.name = "SpinalHDL",
            .endings = {".scala"},
            .own = own,
            .project = spinal_project,
            .wrote = wrote,
            .marks = marks,
            .read = read,
            .exact = false,
            .attributes = false,
            .comment = "//",
            .top = "",
            .join = "_",
            .assign = ":=",
            .make = "SpinalVerilog",
            .test_at = nullptr};
}

}  // namespace blit
