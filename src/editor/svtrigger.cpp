#include "svtrigger.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>
#include <vector>

#include "hdltokens.hpp"

namespace blit {

namespace {

using Toks = std::vector<HdlTok>;

struct Insert {
    u32 at = 0;
    std::string text;
};

bool is(const Toks& t, size_t k, std::string_view w) { return k < t.size() && t[k].text == w; }

// The text of tokens [from, to), on one line.
std::string flat(std::string_view src, const Toks& t, size_t from, size_t to) {
    if (from >= to) return {};
    std::string out;
    bool directive = false;  // (a `line between them: its line left out)
    for (size_t k = from; k < to; ++k) {
        if (k > from) {
            const std::string_view gap = src.substr(t[k - 1].end, t[k].off - t[k - 1].end);
            // (a string is no token: what is between two is kept but for its line ends and directives)
            for (size_t i = 0; i < gap.size(); ++i) {
                if (gap[i] == '`') directive = true;
                if (gap[i] == '\n') directive = false, out += ' ';
                else if (!directive) out += gap[i];
            }
            directive = false;
        }
        out += t[k].text;
    }
    return out;
}

// Where the left side of a property's implication ends: the first |-> or
// |=> outside brackets in [from, to), else npos.
size_t implication(const Toks& t, size_t from, size_t to) {
    for (size_t k = from; k < to; ++k) {
        if (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") {
            k = hdl_skip_group(t, k);
            continue;
        }
        if (t[k].text == "|" && k + 2 < to && (t[k + 1].text == "-" || t[k + 1].text == "=") && t[k + 2].text == ">" && t[k + 1].off == t[k].end && t[k + 2].off == t[k + 1].end) return k;
    }
    return std::string::npos;
}

// A property's text: its clock and its `disable iff`, then what it says.
struct Spec {
    std::string clock;    // "@(posedge clk) disable iff (rst) " ("" none)
    std::string trigger;  // its implication's left side ("1'b1": it has none)
    size_t body = 0, end = 0;
};

Spec spec_of(std::string_view src, const Toks& t, size_t from, size_t to) {
    Spec s;
    size_t k = from;
    if (is(t, k, "@")) {
        size_t e = k + 1;
        if (is(t, e, "(")) e = hdl_skip_group(t, e);
        else
            while (e + 2 < to && t[e + 1].text == ".") e += 2;
        s.clock = flat(src, t, k, std::min(e + 1, to)) + " ";
        k = e + 1;
    }
    if (is(t, k, "disable") && is(t, k + 1, "iff") && is(t, k + 2, "(")) {
        const size_t e = hdl_skip_group(t, k + 2);
        s.clock += flat(src, t, k, std::min(e + 1, to)) + " ";
        k = e + 1;
    }
    // (brackets around the whole of it)
    while (k < to && is(t, k, "(") && hdl_skip_group(t, k) == to - 1) ++k, --to;
    s.body = k, s.end = to;
    s.trigger = "1'b1";
    static const std::set<std::string_view> kOperators{"not", "always", "s_always", "nexttime", "s_nexttime", "eventually", "s_eventually", "if", "case", "accept_on", "reject_on", "sync_accept_on", "sync_reject_on", "strong", "weak", "@"};
    if (const size_t i = implication(t, k, to); i != std::string::npos && i > k && !kOperators.contains(t[k].text)) s.trigger = flat(src, t, k, i);
    return s;
}

// The last token of the statement from t[k]; npos for one whose end is not
// said by its first word (an if, a loop, ...).
size_t statement_end(const Toks& t, size_t k) {
    static const std::set<std::string_view> kNested{"if", "for", "foreach", "while", "do", "repeat", "forever", "case", "casez", "casex", "unique", "unique0", "priority", "fork", "assert", "assume", "cover", "wait", "randcase"};
    if (k >= t.size() || kNested.contains(t[k].text)) return std::string::npos;
    if (t[k].text == "begin") {
        int depth = 0;
        for (; k < t.size(); ++k) {
            if (t[k].text == "begin") ++depth;
            else if (t[k].text == "end" && --depth == 0) {
                return is(t, k + 1, ":") && k + 2 < t.size() ? k + 2 : k;
            }
        }
        return std::string::npos;
    }
    for (; k < t.size(); ++k) {
        if (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") k = hdl_skip_group(t, k);
        else if (t[k].text == ";") return k;
        else if (t[k].text == "end" || t[k].text == "endmodule") break;
    }
    return std::string::npos;
}

// The last token of an assertion's action, `close` the bracket that ends
// what it asserts: STATEMENT, else STATEMENT, both, or a lone ;. npos: not known.
size_t action_end(const Toks& t, size_t close) {
    size_t end = close + 1;
    if (end >= t.size()) return std::string::npos;
    if (t[end].text == ";") return end;  // (an else after it is that of an if around the assertion)
    if (t[end].text != "else") {
        end = statement_end(t, end);
        if (end == std::string::npos || !is(t, end + 1, "else")) return end;
        ++end;
    }
    return statement_end(t, end + 1);
}

// Each line's number in the source it is from, as the `line directives say.
class SourceLines {
public:
    explicit SourceLines(std::string_view src) {
        u32 line = 1;
        for (size_t at = 0; at < src.size();) {
            starts_.push_back(static_cast<u32>(at));
            lines_.push_back(line++);
            const size_t nl = std::min(src.size(), src.find('\n', at));
            const std::string_view l = src.substr(at, nl - at);
            if (l.starts_with("`line ")) line = static_cast<u32>(std::strtoul(std::string(l.substr(6)).c_str(), nullptr, 10));
            at = nl + 1;
        }
    }
    u32 at(u32 off) const {
        const auto it = std::ranges::upper_bound(starts_, off);
        return it == starts_.begin() ? 0 : lines_[static_cast<size_t>(it - starts_.begin()) - 1];
    }

private:
    std::vector<u32> starts_, lines_;
};

// Whether an item may be put before t[k]: a module's item or a block's statement starts there.
bool item_starts(const Toks& t, size_t k) {
    if (k == 0) return true;
    const std::string& w = t[k - 1].text;
    static const std::set<std::string_view> kBefore{";", "begin", "end", "generate", "endgenerate", "endproperty", "endsequence", "endfunction", "endtask", "endclocking", "endcase", "join", "join_any", "join_none", "endmodule", "endinterface"};
    if (kBefore.contains(w)) return true;
    return t[k - 1].ident && k >= 3 && t[k - 2].text == ":" && (t[k - 3].text == "begin" || (t[k - 3].text.starts_with("end") && kBefore.contains(t[k - 3].text)));
}

}  // namespace

std::string sva_with_triggers(std::string_view source, u32* covers) {
    const Toks t = verilog_tokens(source);
    std::vector<Insert> in;
    std::set<std::string, std::less<>> props;  // (the module's properties that have a twin made here)
    u32 n = 0, nameless = 0;
    int closed = 0;  // (inside functions, classes and programs' own classes: no cover goes there)
    const SourceLines lines(source);
    // (its label, for the assertion t[from] to t[to], npos: its end is not known)
    auto label_of = [&](const std::string& name, size_t from, size_t to) {
        if (!name.empty()) return std::string(kTriggerLabel) + name;
        const u32 first = lines.at(t[from].off), last = to == std::string::npos ? first : lines.at(t[to].off);
        return std::string(kTriggerNameless) + std::to_string(++nameless) + "_" + std::to_string(last > first ? last - first : 0);
    };
    for (size_t k = 0; k < t.size(); ++k) {
        const std::string& w = t[k].text;
        if (w == "endmodule" || w == "endinterface" || w == "endprogram") props.clear();
        if (w == "class" && !(k && (t[k - 1].text == "typedef" || t[k - 1].text == "interface"))) ++closed;
        else if (w == "endclass" && closed) --closed;
        // (a function's own body: not an extern one's, an import's or a call's)
        if (w == "function" && !(k && (t[k - 1].text == "import" || t[k - 1].text == "extern" || t[k - 1].text == "virtual" || t[k - 1].text == "with"))) {
            bool body = true;
            for (size_t b = k; b-- > 0 && k - b < 8 && t[b].text != ";";)
                if (t[b].text == "import" || t[b].text == "extern" || t[b].text == "pure" || t[b].text == "export") body = false;
            if (body) {
                size_t e = k + 1;
                while (e < t.size() && t[e].text != "endfunction") ++e;
                k = e;
                continue;
            }
        }
        if (closed) continue;
        // property NAME (ARGS); SPEC [;] endproperty
        if (w == "property" && k + 1 < t.size() && t[k + 1].ident && !(k && (t[k - 1].text == "assert" || t[k - 1].text == "assume" || t[k - 1].text == "cover" || t[k - 1].text == "restrict"))) {
            const std::string name = t[k + 1].text;
            size_t s = k + 2;
            std::string args;
            if (is(t, s, "(")) {
                const size_t e = hdl_skip_group(t, s);
                args = flat(source, t, s, e + 1);
                s = e + 1;
            }
            size_t e = s;
            while (e < t.size() && t[e].text != "endproperty") ++e;
            if (e >= t.size() || !is(t, s, ";")) continue;
            size_t to = e;
            if (is(t, to - 1, ";") && to - 1 > s) --to;
            bool plain = true;  // (no variables of its own before what it says)
            for (size_t i = s + 1; i < to; ++i) plain = plain && t[i].text != ";";
            if (plain && s + 1 < to) {
                const Spec sp = spec_of(source, t, s + 1, to);
                const size_t last = is(t, e + 1, ":") && e + 2 < t.size() ? e + 2 : e;
                in.push_back({t[last].end, " property blit_p_" + name + args + "; " + sp.clock + sp.trigger + "; endproperty"});
                props.insert(name);
            }
            k = e;
            continue;
        }
        if (w != "assert" && w != "assume") continue;
        const bool labelled = k >= 2 && t[k - 1].text == ":" && t[k - 2].ident && !verilog_keyword(t[k - 2].text);
        const std::string name = labelled ? t[k - 2].text : std::string();
        // assert property ( SPEC ) ...: a cover property before it.
        if (is(t, k + 1, "property") && is(t, k + 2, "(")) {
            const size_t start = labelled ? k - 2 : k, close = hdl_skip_group(t, k + 2);
            if (close + 1 >= t.size() || !item_starts(t, start)) continue;
            const Spec sp = spec_of(source, t, k + 3, close);
            std::string what = sp.clock + sp.trigger;
            if (sp.trigger == "1'b1" && sp.body < sp.end && t[sp.body].ident) {  // (a property by its name, with what it is given)
                const size_t after = is(t, sp.body + 1, "(") ? hdl_skip_group(t, sp.body + 1) + 1 : sp.body + 1;
                if (after == sp.end && props.contains(t[sp.body].text)) what = sp.clock + "blit_p_" + flat(source, t, sp.body, sp.end);
            }
            in.push_back({t[start].off, label_of(name, k, action_end(t, close)) + ": cover property (" + what + "); "});
            ++n;
            k = close;
            continue;
        }
        // assert ( EXPR ) [STATEMENT] [else STATEMENT]: a cover before it, the two in a block of their own.
        if (!is(t, k + 1, "(")) continue;
        const size_t close = hdl_skip_group(t, k + 1);
        const size_t end = action_end(t, close);
        if (end == std::string::npos) continue;
        in.push_back({t[k].off, "begin " + label_of(name, k, end) + ": cover (1'b1); "});
        in.push_back({t[end].end, " end"});
        ++n;
        k = close;
    }
    std::ranges::stable_sort(in, {}, &Insert::at);
    std::string out;
    out.reserve(source.size() + in.size() * 64);
    size_t at = 0;
    for (const Insert& i : in) {
        out += source.substr(at, i.at - at);
        out += i.text;
        at = i.at;
    }
    out += source.substr(at);
    if (covers) *covers = n;
    return out;
}

}  // namespace blit
