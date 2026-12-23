#include "simprobe.hpp"

#include <algorithm>
#include <functional>
#include <set>
#include <utility>

#include "hdlexpr.hpp"
#include "hdltokens.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kImports =
    " import \"DPI-C\" context function void blit_here(input int n);"
    " import \"DPI-C\" context function int blit_at(input int n);"
    " import \"DPI-C\" context function void blit_local(input string name, input string value);"
    " import \"DPI-C\" context function void blit_stop();";

const std::set<std::string_view> kNumbers = {"reg", "logic", "bit", "byte", "int", "integer", "shortint", "longint", "time"};
const std::set<std::string_view> kTypes = {"reg",   "logic",     "bit",    "byte",    "int",    "integer", "shortint", "longint", "time",       "real",       "realtime", "shortreal",
                                           "string", "event",     "chandle", "var",     "automatic", "static", "const",    "typedef", "parameter",  "localparam", "struct",   "union",
                                           "enum",  "import",    "virtual", "input",   "output", "inout",   "ref",      "let",     "nettype",    "genvar"};
// What a module, a class or a package has in it that is passed over whole, to the word that ends it.
const std::map<std::string_view, std::string_view> kPassed = {{"property", "endproperty"}, {"sequence", "endsequence"}, {"covergroup", "endgroup"}, {"specify", "endspecify"},
                                                              {"table", "endtable"},       {"primitive", "endprimitive"}, {"checker", "endchecker"}, {"config", "endconfig"}};

// The words, blank past their end.
struct Tokens {
    std::vector<HdlTok> all;
    const HdlTok& operator[](size_t k) const {
        static const HdlTok none;
        return k < all.size() ? all[k] : none;
    }
    size_t size() const { return all.size(); }
};

class Prober {
public:
    Prober(ProbeSource& s, ProbeCall call, const std::set<std::string>& constant, const ProbeWaves& waves, ProbeDesign* out) : s_(s), call_(call), constant_(constant), waves_(waves), out_(*out), t_{verilog_tokens(s.read.text)} {
        for (const std::string& f : s.read.files) {
            const auto it = std::ranges::find(out_.files, f);
            files_.push_back(static_cast<u32>(it - out_.files.begin()));
            if (it == out_.files.end()) out_.files.push_back(f);
        }
    }
    // The functions called where only a constant can be, and what each function calls.
    void constants(std::set<std::string>* called, std::map<std::string, std::set<std::string>>* calls);
    bool write();

private:
    using Scope = std::vector<ProbeLocal>;

    bool is(size_t k, std::string_view w) const { return k < t_.size() && t_[k].text == w; }
    bool name(size_t k) const { return k < t_.size() && t_[k].ident && !verilog_keyword(t_[k].text); }
    mutable size_t at_ = 0;  // (the last bracket or statement begun)
    // What does not read as expected ends the reading: every reader then
    // returns the end of the words. (failed_: where it was, + 1)
    mutable size_t failed_ = 0;
    bool must(bool ok) const {
        if (!ok && !failed_) failed_ = at_ + 1;
        return !failed_;
    }
    size_t group(size_t k) const {  // (after the bracket that closes t_[k])
        if (!must(k < t_.size())) return t_.size();
        at_ = k;
        const size_t e = hdl_skip_group(t_.all, k);
        if (!must(e < t_.size() && e > k)) return t_.size();
        return e + 1;
    }
    bool opens(size_t k) const { return is(k, "(") || is(k, "[") || is(k, "{"); }
    size_t to_semi(size_t k) const;  // after the ; that ends what starts at k
    size_t past(size_t k, std::string_view word) const {
        while (k < t_.size() && t_[k].text != word) ++k;
        if (!must(k < t_.size())) return t_.size();
        return label(k + 1);
    }
    size_t label(size_t k) const { return is(k, ":") && k + 1 < t_.size() && t_[k + 1].ident ? k + 2 : k; }
    size_t attributes(size_t k) const {
        while (is(k, "(") && is(k + 1, "*") && !is(k + 2, ")")) {
            for (k += 2; k + 1 < t_.size() && !(is(k, "*") && is(k + 1, ")")); ++k) {}
            if (!must(k + 1 < t_.size())) return t_.size();
            k += 2;
        }
        return k;
    }
    SvPre::Place place(size_t k) const {
        const u32 l = t_[k].line;
        if (!must(l && l <= s_.read.lines.size())) return {};
        return s_.read.lines[l - 1];
    }
    std::string text(size_t from, size_t to) const {  // [from, to), its spaces made one
        std::string out;
        if (from >= to) return out;
        for (const char c : hdl_text_of(s_.read.text, t_.all, from, to - 1)) {
            const bool space = std::isspace(static_cast<unsigned char>(c)) != 0;
            if (!space || (!out.empty() && out.back() != ' ')) out += space ? ' ' : c;
        }
        return out;
    }
    void insert(u32 off, std::string what) {
        if (on_) in_.emplace_back(off, std::move(what));
    }

    bool declares(size_t k) const;
    void declared(size_t k, size_t end, Scope* into) const;
    void arguments(size_t open, Scope* into) const;
    size_t module(size_t k);
    size_t items(size_t k, std::string_view end);
    size_t subprogram(size_t k, bool prototype);
    size_t process(size_t k);
    size_t assigns(size_t k);
    void assigned(size_t from, size_t to, size_t semi);
    size_t instance(size_t k);
    void enumeration(size_t k, size_t end);  // enum ... { ... } NAME
    void typed(size_t k, size_t end);        // TYPE NAME, NAME
    size_t block(size_t k);     // from after its begin, to after its end (and its label)
    size_t statement(size_t k, bool wrap);
    size_t body(size_t k, bool wrap);  // (what a statement is, its site and its wrapping done)
    size_t control(size_t k, std::vector<ProbeOwner::Edge>* edges) const;  // after a delay or an event control
    void site(size_t k, size_t until, bool wrap);
    u32 owner(ProbeOwner o, size_t k);
    std::string call(u32 n, const Scope& locals) const;

    ProbeSource& s_;
    ProbeCall call_;
    const std::set<std::string>& constant_;
    const ProbeWaves& waves_;
    ProbeDesign& out_;
    Tokens t_;
    std::vector<u32> files_;
    std::vector<std::pair<u32, std::string>> in_;
    std::string module_;
    size_t module_at_ = 0;      // (in out_.modules, when module_ is one)
    bool imported_ = false;     // (blit's functions are declared where this is: else they are named in their package)
    bool program_ = false;
    bool on_ = true;
    i64 owner_ = -1;
    std::vector<Scope> scopes_;

public:
    std::vector<std::pair<u32, std::string>> calls;  // a site, and a name it calls
};

size_t Prober::to_semi(size_t k) const {
    at_ = k;
    while (k < t_.size() && !is(k, ";")) k = opens(k) ? group(k) : k + 1;
    if (!must(k < t_.size())) return t_.size();
    return k + 1;
}

void Prober::constants(std::set<std::string>* called, std::map<std::string, std::set<std::string>>* calls_of) {
    std::string in;  // the function being passed over
    auto calls_in = [&](size_t from, size_t to, std::set<std::string>* into) {
        for (size_t k = from; k < to && k + 1 < t_.size(); ++k)
            if (name(k) && is(k + 1, "(") && !(k && is(k - 1, "."))) into->insert(t_[k].text);
    };
    auto semi = [&](size_t k) {
        while (k < t_.size() && !is(k, ";")) ++k;
        return k;
    };
    for (size_t k = 0; k < t_.size(); ++k) {
        const std::string& w = t_[k].text;
        if (w == "function") {
            size_t e = k + 1;
            while (e < t_.size() && !is(e, "(") && !is(e, ";")) e = is(e, "[") ? hdl_skip_group(t_.all, e) + 1 : e + 1;
            in = e < t_.size() && e ? t_[e - 1].text : std::string();
        } else if (w == "endfunction") {
            in.clear();
        } else if (w == "task") {
            while (k < t_.size() && !is(k, "endtask") && !(is(k, ";") && k && is(k - 1, "extern"))) ++k;
        } else if (w == "parameter" || w == "localparam") {
            calls_in(k, semi(k), called);
        } else if (w == "assign" || w == "always" || w == "always_ff" || w == "always_comb" || w == "always_latch" || w == "initial") {
            // (Passed over, all of its statement. What a constant is made with is not there, but in a declaration's range.)
            if (w == "assign") {
                k = semi(k);
                continue;
            }
            size_t e = k + 1;
            for (int deep = 0; e < t_.size(); ++e) {
                if (is(e, "(")) {
                    e = hdl_skip_group(t_.all, e);
                    continue;
                }
                const std::string& v = t_[e].text;
                if (v == "begin" || v == "case" || v == "casez" || v == "casex" || v == "randcase" || v == "fork") ++deep;
                const bool shut = v == "end" || v == "endcase" || v == "join" || v == "join_any" || v == "join_none";
                if (shut) --deep;
                if (deep <= 0 && (shut || v == ";") && !is(e + 1, "else")) break;
            }
            k = e;
        } else if (!in.empty()) {
            if (name(k) && is(k + 1, "(")) (*calls_of)[in].insert(w);
        } else if (name(k) && is(k + 1, "(") && !(k && is(k - 1, "."))) {
            called->insert(w);  // (a range, a generate's condition, an instance's parameter)
        }
    }
}

// Whether what starts at k declares something, rather than does it.
bool Prober::declares(size_t k) const {
    if (k >= t_.size()) return false;
    if (kTypes.contains(t_[k].text)) return true;
    static const std::set<std::string_view> does = {"randcase", "randsequence", "deassign", "expect", "restrict", "wait_order", "unique0"};
    if (!name(k) || does.contains(t_[k].text)) return false;
    ++k;
    while (is(k, ":") && is(k + 1, ":") && name(k + 2)) k += 3;
    if (is(k, "#") && is(k + 1, "(")) k = group(k + 1);
    while (is(k, ":") && is(k + 1, ":") && name(k + 2)) k += 3;
    while (is(k, "[")) k = group(k);
    return name(k);
}

// The names a declaration from k to its ; at `end` declares.
void Prober::declared(size_t k, size_t end, Scope* into) const {
    static const std::set<std::string_view> none = {"typedef", "parameter", "localparam", "import", "let", "nettype", "genvar", "event"};
    if (none.contains(t_[k].text)) return;
    std::string type;
    bool number = false, first = true;
    while (k < end) {
        size_t e = k, at = 0;
        bool array = false, value = false;
        for (; e < end && !is(e, ","); e = opens(e) ? group(e) : e + 1) {
            if (is(e, "=")) value = true;
            if (value) continue;
            if (t_[e].ident && !verilog_keyword(t_[e].text)) at = e, array = false;
            else if (is(e, "[") && at) array = true;
        }
        if (at) {
            if (first) {
                size_t from = k;
                while (is(from, "automatic") || is(from, "static") || is(from, "const") || is(from, "var")) ++from;
                type = text(from, at);
                while (type.ends_with(' ')) type.pop_back();
                number = from < at && kNumbers.contains(t_[from].text);
                if (from < at && t_[from].text == "signed") number = true;
            }
            into->push_back({t_[at].text, type, number && !array});
            first = false;
        }
        k = e + 1;
    }
}

// Those of a function's or a task's arguments, in the brackets at `open`.
void Prober::arguments(size_t open, Scope* into) const {
    const size_t end = group(open) - 1;
    std::string type;
    bool number = true;
    for (size_t k = open + 1; k < end;) {
        size_t e = k, at = 0;
        bool array = false, value = false;
        for (; e < end && !is(e, ","); e = opens(e) ? group(e) : e + 1) {
            if (is(e, "=")) value = true;
            if (value) continue;
            if (t_[e].ident && !verilog_keyword(t_[e].text)) at = e, array = false;
            else if (is(e, "[") && at) array = true;
        }
        if (at) {
            size_t from = k;
            static const std::set<std::string_view> before = {"input", "output", "inout", "ref", "const", "var", "static"};
            while (before.contains(t_[from].text)) ++from;
            if (from < at || from > k) {  // (else as the one before it)
                type = text(from, at);
                while (type.ends_with(' ')) type.pop_back();
                number = from == at || kNumbers.contains(t_[from].text) || t_[from].text == "signed" || is(from, "[");
            }
            into->push_back({t_[at].text, type, number && !array});
        }
        k = e + 1;
    }
}

std::string Prober::call(u32 n, const Scope& locals) const {
    const std::string id = std::to_string(n);
    if (call_ == ProbeCall::kVpi) {
        std::string c = "$blit_at(" + id;
        for (const ProbeLocal& l : locals)
            if (l.bits) c += ", \"" + l.name + "\", " + l.name + (l.name.starts_with('\\') ? " " : "");  // (Icarus gives a call no array, and no object)
        return c + "); ";
    }
    const std::string at = imported_ ? "" : "blit_sim::";
    if (locals.empty()) return at + "blit_here(" + id + "); ";
    std::string c = "if (" + at + "blit_at(" + id + ") != 0) begin ";
    for (const ProbeLocal& l : locals) c += at + "blit_local(\"" + l.name + "\", $sformatf(\"" + (l.bits ? "%b" : "%0p") + "\", " + l.name + (l.name.starts_with('\\') ? " " : "") + ")); ";
    return c + at + "blit_stop(); end ";
}

// A statement's call put before it. It starts at t_[k], and is shown as ending before `until`.
void Prober::site(size_t k, size_t until, bool wrap) {
    if (!on_ || owner_ < 0) return;
    const SvPre::Place at = place(k), end = place(until > k ? until - 1 : k);
    ProbeSite s;
    s.file = files_[at.file], s.line = at.line, s.last = end.file == at.file ? std::max(end.line, at.line) : at.line;
    s.col = t_[k].col;
    s.owner = static_cast<u32>(owner_);
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it)  // (the innermost of a name)
        for (const ProbeLocal& l : *it)
            if (std::ranges::none_of(s.locals, [&](const ProbeLocal& o) { return o.name == l.name; })) s.locals.push_back(l);
    const u32 n = static_cast<u32>(out_.sites.size());
    ProbeOwner& o = out_.owners[static_cast<size_t>(owner_)];
    if (o.first == ~0u) o.first = n;
    for (size_t i = k; i < until; ++i)
        if (name(i) && (is(i + 1, "(") || (i == k && is(i + 1, ";")))) calls.emplace_back(n, t_[i].text);
    in_.emplace_back(t_[k].off, (wrap ? "begin " : "") + call(n, s.locals));
    out_.sites.push_back(std::move(s));
}

u32 Prober::owner(ProbeOwner o, size_t k) {
    const SvPre::Place at = place(k);
    o.file = files_[at.file], o.line = at.line, o.module = module_, o.first = ~0u;
    if (o.shown.size() > 80) o.shown = o.shown.substr(0, 77) + "...";
    out_.owners.push_back(std::move(o));
    return static_cast<u32>(out_.owners.size() - 1);
}

size_t Prober::control(size_t k, std::vector<ProbeOwner::Edge>* edges) const {
    const bool event = is(k, "@");
    ++k;
    if (!event && is(k, "#")) ++k;  // (##1)
    if (is(k, "(")) {
        const size_t e = group(k);
        if (event && edges)
            for (size_t i = k + 1; i < e; ++i) {
                if (!is(i, "posedge") && !is(i, "negedge")) continue;
                size_t to = i + 1;
                while (to < e - 1 && !is(to, ",") && !is(to, "or") && !is(to, "iff")) to = opens(to) ? group(to) : to + 1;
                std::string s = text(i + 1, to);
                std::erase(s, ' ');
                edges->push_back({s, is(i, "posedge")});
            }
        return e;
    }
    if (is(k, "*")) return k + 1;
    if (!must(k < t_.size())) return t_.size();
    if (event && edges && (is(k, "posedge") || is(k, "negedge"))) must(false);
    ++k;  // (a number or a name, with its scope and its fields)
    while ((is(k, ".") && name(k + 1)) || (is(k, ":") && is(k + 1, ":"))) k += is(k, ".") ? 2 : 3;
    while (event && is(k, "[")) k = group(k);
    return k;
}

size_t Prober::block(size_t k) {
    k = label(k);
    scopes_.emplace_back();
    for (;;) {
        k = attributes(k);
        if (!must(k < t_.size())) return t_.size();
        if (is(k, "end")) break;
        if (declares(k)) {
            const size_t e = to_semi(k);
            declared(k, e - 1, &scopes_.back());
            k = e;
        } else {
            k = statement(k, false);
        }
    }
    scopes_.pop_back();
    return label(k + 1);
}

size_t Prober::statement(size_t k, bool wrap) {
    k = attributes(k);
    if (!must(k < t_.size())) return t_.size();
    if (is(k, ";")) return k + 1;
    const size_t start = k;
    if (name(k) && is(k + 1, ":") && !is(k + 2, ":")) k += 2;  // (a label)
    if (is(k, "begin")) return block(k + 1);
    if (is(k, "fork")) {
        k = label(k + 1);
        scopes_.emplace_back();
        while (!is(k, "join") && !is(k, "join_any") && !is(k, "join_none")) {
            if (!must(k < t_.size())) return t_.size();
            if (declares(k)) {
                const size_t e = to_semi(k);
                declared(k, e - 1, &scopes_.back());
                k = e;
            } else {
                k = statement(k, true);
            }
        }
        scopes_.pop_back();
        return label(k + 1);
    }
    // (How far it is shown to go: to its ;, or to the end of its condition.)
    size_t until = k;
    if (is(k, "unique") || is(k, "unique0") || is(k, "priority")) ++until;
    static const std::set<std::string_view> headed = {"if", "case", "casex", "casez", "for", "foreach", "while", "repeat", "wait"};
    if (until < t_.size() && headed.contains(t_[until].text) && is(until + 1, "(")) until = group(until + 1);
    else if (is(k, "forever") || is(k, "do") || is(k, "randcase")) until = k + 1;
    else if (is(k, "@") || is(k, "#")) until = control(k, nullptr);
    else if ((is(k, "assert") || is(k, "assume") || is(k, "cover")) && !is(k + 1, "property") && !is(k + 1, "sequence")) {
        until = k + 1;
        while (until < t_.size() && !is(until, "(")) ++until;
        until = group(until);
    } else until = to_semi(k);
    const bool concurrent = (is(k, "assert") || is(k, "assume") || is(k, "cover") || is(k, "restrict")) && (is(k + 1, "property") || is(k + 1, "sequence"));
    const size_t had = in_.size();
    if (!concurrent && !is(k, "expect")) site(start, until, wrap);
    const bool put = in_.size() > had;
    const size_t e = body(k, wrap);
    if (put && wrap) insert(t_[e - 1].end, " end");
    return e;
}

size_t Prober::body(size_t k, bool) {
    bool chain = false;  // (the ifs after an else are part of what unique says)
    if (is(k, "unique") || is(k, "unique0") || is(k, "priority")) ++k, chain = true;
    if (is(k, "if")) {
        k = statement(group(k + 1), true);
        while (is(k, "else")) {
            ++k;
            if (chain && is(k, "if")) {
                k = statement(group(k + 1), true);
                continue;
            }
            return statement(k, true);
        }
        return k;
    }
    if (is(k, "case") || is(k, "casex") || is(k, "casez") || is(k, "randcase")) {
        k = is(k, "randcase") ? k + 1 : group(k + 1);
        if (is(k, "inside") || is(k, "matches")) ++k;
        while (!is(k, "endcase")) {
            if (!must(k < t_.size())) return t_.size();
            const bool other = is(k, "default");
            int asked = 0;        // (a ? : in a choice)
            bool literal = false;  // (4'b1??0: its ?s are its own)
            while (k < t_.size()) {
                if (is(k, ":") && is(k + 1, ":")) {
                    k += 2;
                    continue;
                }
                literal = t_[k].text.find('\'') != std::string::npos || (literal && t_[k - 1].end == t_[k].off);
                if (is(k, "?") && !literal) ++asked;
                if (is(k, ":") && !asked--) break;
                if (is(k, ":")) {
                    ++k;
                    continue;
                }
                if (other && k && is(k - 1, "default") && !is(k, ":")) break;
                k = opens(k) ? group(k) : k + 1;
            }
            if (!must(k < t_.size())) return t_.size();
            k = statement(is(k, ":") ? k + 1 : k, true);
        }
        return k + 1;
    }
    if (is(k, "for") || is(k, "foreach")) {
        const bool each = is(k, "foreach");
        const size_t open = k + 1, e = group(open);
        Scope s;
        if (each) {  // (foreach (a[i, j]))
            for (size_t i = e - 2; i > open; --i)
                if (is(i, "[")) {
                    for (size_t n = i + 1; n < e - 2; ++n)
                        if (name(n)) s.push_back({t_[n].text, "int", true});
                    break;
                }
        } else if (declares(open + 1)) {
            size_t semi = open + 1;
            while (semi < e && !is(semi, ";")) semi = opens(semi) ? group(semi) : semi + 1;
            declared(open + 1, semi, &s);
        }
        scopes_.push_back(std::move(s));
        k = statement(e, true);
        scopes_.pop_back();
        return k;
    }
    if (is(k, "while") || is(k, "repeat")) return statement(group(k + 1), true);
    if (is(k, "wait") && is(k + 1, "(")) return statement(group(k + 1), true);
    if (is(k, "forever")) return statement(k + 1, true);
    if (is(k, "do")) {
        k = statement(k + 1, true);
        if (!must(is(k, "while"))) return t_.size();
        k = group(k + 1);
        if (!must(is(k, ";"))) return t_.size();
        return k + 1;
    }
    if (is(k, "@") || is(k, "#")) return statement(control(k, nullptr), true);
    if (is(k, "randsequence")) return past(k, "endsequence");
    if (is(k, "assert") || is(k, "assume") || is(k, "cover") || is(k, "restrict") || is(k, "expect")) {
        const bool property = is(k + 1, "property") || is(k + 1, "sequence") || is(k, "expect"), was = on_;
        while (k < t_.size() && !is(k, "(")) ++k;
        k = group(k);
        if (property) on_ = false;
        if (!is(k, "else")) k = statement(k, true);
        if (is(k, "else")) k = statement(k + 1, true);
        on_ = was;
        return k;
    }
    return to_semi(k);
}

size_t Prober::process(size_t k) {
    const size_t start = k++;
    ProbeOwner o;
    size_t shown = k;
    while (is(k, "@") || (is(k, "#") && !is(start, "initial"))) shown = k = control(k, is(start, "initial") ? nullptr : &o.edges);
    o.shown = text(start, shown);
    if (is(k, "begin") && is(k + 1, ":") && k + 2 < t_.size()) o.name = t_[k + 2].text;
    const size_t begin = k;
    // (always #5 ...: the statement is what happens then.)
    const i64 was = owner_;
    owner_ = owner(std::move(o), start);
    k = statement(begin, true);
    ProbeOwner& mine = out_.owners[static_cast<size_t>(owner_)];
    if (!mine.edges.empty()) mine.clocked = mine.first;
    if (mine.first == ~0u && static_cast<size_t>(owner_) + 1 == out_.owners.size()) out_.owners.pop_back();
    owner_ = was;
    return k;
}

// The left of an assignment, [from, to), stopped at as it changes, by a process after the ; at `semi`.
void Prober::assigned(size_t from, size_t to, size_t semi) {
    if (!on_ || !s_.assigns || program_ || from >= to || module_.empty()) return;
    std::string when;
    if (is(from, "{")) {
        for (size_t k = from + 1; k + 1 < to;) {
            size_t e = k;
            while (e + 1 < to && !is(e, ",")) {
                if (is(e, "{")) return;
                e = opens(e) ? group(e) : e + 1;
            }
            when += (when.empty() ? "" : " or ") + text(k, e);
            k = e + 1;
        }
    } else {
        when = text(from, to);
    }
    if (when.empty() || when.find('\'') != std::string::npos || when.find('.') != std::string::npos) return;
    ProbeOwner o;
    o.kind = ProbeOwner::Kind::kAssign;
    o.shown = "assign " + text(from, to);
    const i64 was = owner_;
    owner_ = owner(std::move(o), from);
    const u32 n = static_cast<u32>(out_.sites.size());
    const SvPre::Place at = place(from), end = place(semi);
    out_.sites.push_back({files_[at.file], at.line, end.file == at.file ? end.line : at.line, t_[from].col, static_cast<u32>(owner_), {}, {}});
    out_.owners.back().first = n;
    insert(t_[semi].end, " always @(" + when + ") " + call(n, {}));
    owner_ = was;
}

size_t Prober::assigns(size_t k) {
    const size_t end = to_semi(k) - 1;
    ++k;
    if (is(k, "(")) k = group(k);  // (a strength)
    if (is(k, "#")) k = control(k, nullptr);
    while (k < end) {
        size_t eq = k;
        while (eq < end && !is(eq, "=")) eq = opens(eq) ? group(eq) : eq + 1;
        assigned(k, eq, end);
        while (eq < end && !is(eq, ",")) eq = opens(eq) ? group(eq) : eq + 1;
        k = eq + 1;
    }
    return end + 1;
}

size_t Prober::subprogram(size_t k, bool prototype) {
    const bool task = is(k, "task");
    const size_t start = k;
    while (k < t_.size() && !is(k, "(") && !is(k, ";")) k = is(k, "[") ? group(k) : is(k, "#") && is(k + 1, "(") ? group(k + 1) : k + 1;
    if (!must(k < t_.size() && k > start + 1)) return t_.size();
    const std::string called = t_[k - 1].text;
    Scope args;
    const size_t open = k;
    if (is(k, "(")) k = group(k);
    if (!must(is(k, ";"))) return t_.size();
    if (prototype) return k + 1;
    if (is(open, "(")) arguments(open, &args);
    ProbeOwner o;
    o.kind = task ? ProbeOwner::Kind::kTask : ProbeOwner::Kind::kFunction;
    o.name = called;
    o.shown = std::string(task ? "task " : "function ") + called;
    const i64 was = owner_;
    const bool on = on_;
    if (called == "new" || constant_.contains(called)) on_ = false;
    owner_ = owner(std::move(o), start);
    const u32 mine = static_cast<u32>(owner_);
    std::vector<Scope> outer = std::exchange(scopes_, {});
    scopes_.push_back(std::move(args));
    for (++k; !is(k, task ? "endtask" : "endfunction");) {
        k = attributes(k);
        if (!must(k < t_.size())) return t_.size();
        if (is(k, "input") || is(k, "output") || is(k, "inout") || declares(k)) {
            const size_t e = to_semi(k);
            size_t from = k;
            while (is(from, "input") || is(from, "output") || is(from, "inout") || is(from, "ref")) ++from;
            Scope s;
            if (from > k && (name(from) || is(from, "["))) {  // (input [7:0] a, b;)
                declared(from, e - 1, &s);
                for (ProbeLocal& l : s) l.bits = true;
            } else {
                declared(from, e - 1, &s);
            }
            for (ProbeLocal& l : s)
                if (std::ranges::none_of(scopes_.back(), [&](const ProbeLocal& h) { return h.name == l.name; })) scopes_.back().push_back(l);
            k = e;
        } else {
            k = statement(k, false);
        }
    }
    scopes_ = std::move(outer);
    owner_ = was;
    on_ = on;
    if (out_.owners[mine].first == ~0u && mine + 1 == out_.owners.size()) out_.owners.pop_back();
    return label(k + 1);
}

// type [#(...)] name [range] (...), ...; at k: its instances noted.
size_t Prober::instance(size_t k) {
    const size_t start = k, end = to_semi(k) - 1;
    ++k;
    if (is(k, "#")) k = is(k + 1, "(") ? group(k + 1) : k + 2;
    while (k < end && name(k)) {
        const size_t at = k++;
        while (is(k, "[")) k = group(k);
        if (!is(k, "(") || module_.empty()) break;
        out_.modules[module_at_].instances.push_back({t_[at].text, t_[start].text, place(at).line});
        k = group(k);
        if (!is(k, ",")) break;
        ++k;
    }
    return end + 1;
}

void Prober::enumeration(size_t k, size_t end) {
    if (module_.empty()) return;
    while (k < end && !is(k, "{")) k = is(k, "[") ? group(k) : k + 1;
    if (k >= end) return;
    const size_t close = group(k) - 1;
    std::vector<std::pair<u64, std::string>> values;
    u64 next = 0;
    for (size_t i = k + 1; i < close; ++i) {
        if (!t_[i].ident) return;
        const std::string& n = t_[i++].text;
        if (is(i, "[")) return;  // (NAME[4]: a run of them)
        if (is(i, "=")) {
            size_t e = i + 1;
            while (e < close && !is(e, ",")) e = opens(e) ? group(e) : e + 1;
            if (!HdlExpr::literal(text(i + 1, e), &next)) return;
            i = e;
        }
        values.emplace_back(next++, n);
        if (i < close && !is(i, ",")) return;
    }
    // (With no typedef, the signals declared so have it as a type by the first one's name.)
    ProbeModule& m = out_.modules[module_at_];
    if (close + 1 >= end || !name(close + 1)) return;
    const std::string type = t_[close + 1].text;
    m.enums[type] = std::move(values);
    for (size_t i = close + 1; i < end; i = opens(i) ? group(i) : i + 1)
        if (name(i)) m.types[t_[i].text] = type;
}

void Prober::typed(size_t k, size_t end) {
    if (module_.empty()) return;
    size_t at = k;
    while (is(at + 1, ":") && is(at + 2, ":") && name(at + 3)) at += 3;
    for (size_t i = at + 1; i < end; i = opens(i) ? group(i) : i + 1) {
        if (is(i, "=")) {
            while (i < end && !is(i, ",")) i = opens(i) ? group(i) : i + 1;
        } else if (name(i)) {
            out_.modules[module_at_].types[t_[i].text] = t_[at].text;
        }
    }
}

size_t Prober::module(size_t k) {
    const std::string kind = t_[k].text;
    const size_t start = k++;
    while (is(k, "automatic") || is(k, "static")) ++k;
    if (!must(k < t_.size() && t_[k].ident)) return t_.size();
    const std::string was = module_, called = t_[k].text;
    const size_t was_at = module_at_;
    const bool imported = imported_, program = program_;
    const bool real = kind != "class";
    const SvPre::Place at = place(start);
    ProbeModule m;
    m.name = called, m.file = files_[at.file], m.line = at.line;
    size_t semi = k;
    while (!is(semi, ";")) {
        if (!must(semi < t_.size())) return t_.size();
        if (is(semi, "import")) {
            semi = to_semi(semi);
        } else if (is(semi, "#") && is(semi + 1, "(")) {
            const size_t e = group(semi + 1);
            for (size_t i = semi + 2; i < e - 1; ++i) {
                if (is(i, "=") && t_[i - 1].ident) m.parameters.push_back(t_[i - 1].text);
                if (opens(i)) i = group(i) - 1;
            }
            semi = e;
        } else if (is(semi, "(") && real) {
            const size_t e = group(semi) - 1;
            std::string way = "input";
            for (size_t i = semi + 1; i < e;) {
                size_t to = i, last = 0, type = 0;
                bool value = false;
                for (; to < e && !is(to, ","); to = opens(to) ? group(to) : to + 1) {
                    if (is(to, "input") || is(to, "output") || is(to, "inout") || is(to, "ref")) way = t_[to].text;
                    if (is(to, "=")) value = true;
                    if (!value && name(to)) type = last, last = to;
                }
                if (last) m.ports.emplace_back(t_[last].text, way);
                if (type) m.types[t_[last].text] = t_[type].text;
                i = to + 1;
            }
            semi = e + 1;
        } else {
            semi = opens(semi) ? group(semi) : semi + 1;
        }
    }
    if (real) {
        module_ = called, module_at_ = out_.modules.size();
        out_.modules.push_back(std::move(m));
        imported_ = call_ == ProbeCall::kDpi;
        program_ = kind == "program";
        if (imported_) insert(t_[semi].end, std::string(kImports));
        if (called == waves_.top) insert(t_[semi].end, " initial begin $dumpfile(\"" + waves_.file + "\"); $dumpvars; end");
    }
    k = items(semi + 1, "end" + (kind == "macromodule" ? std::string("module") : kind));
    module_ = was, module_at_ = was_at, imported_ = imported, program_ = program;
    return k;
}

// What a module, a package, a class or the file itself has in it, to after `end`.
size_t Prober::items(size_t k, std::string_view end) {
    bool prototype = false;
    while (k < t_.size()) {
        k = attributes(k);
        if (k >= t_.size()) break;
        const std::string& w = t_[k].text;
        if (!end.empty() && w == end) return label(k + 1);
        if (w == "module" || w == "macromodule" || w == "interface" || w == "program" || w == "package" || w == "class") {
            if (w == "interface" && is(k + 1, "class")) ++k;
            k = prototype ? to_semi(k) : module(k);
        } else if (w == "function" || w == "task") {
            k = subprogram(k, prototype);
        } else if (w == "extern" || w == "pure") {
            ++k, prototype = true;
            continue;
        } else if (prototype && (w == "virtual" || w == "static" || w == "protected" || w == "local" || w == "forkjoin")) {
            ++k;
            continue;
        } else if ((w == "virtual" || w == "static" || w == "protected" || w == "local") && k + 1 < t_.size() &&
                   (is(k + 1, "function") || is(k + 1, "task") || is(k + 1, "class") || is(k + 1, "virtual") || is(k + 1, "static") || is(k + 1, "protected") || is(k + 1, "local"))) {
            ++k;
        } else if (w == "always" || w == "always_ff" || w == "always_comb" || w == "always_latch" || w == "initial" || w == "final") {
            k = process(k);
        } else if (w == "assign") {
            k = assigns(k);
        } else if (w == "begin") {
            k = label(k + 1);
            if (imported_ && k) insert(t_[k - 1].end, std::string(kImports));  // (a generate's: what is called there is told which it is of)
        } else if (w == "generate" || w == "endgenerate" || w == "else" || w == "endcase" || w == ";") {
            ++k;
        } else if (w == "end") {
            k = label(k + 1);
        } else if ((w == "if" || w == "for" || w == "case") && is(k + 1, "(")) {
            k = group(k + 1);
        } else if (const auto it = kPassed.find(w); it != kPassed.end()) {
            k = past(k, it->second);
        } else if (w == "clocking" || ((w == "default" || w == "global") && is(k + 1, "clocking"))) {
            size_t e = to_semi(k) - 1;
            bool event = false;
            for (size_t i = k; i < e; ++i) event = event || is(i, "@");
            k = event ? past(e, "endclocking") : e + 1;
        } else if (w == "default" && !is(k + 1, "disable")) {
            k += is(k + 1, ":") ? 2 : 1;
        } else if (w == "constraint") {
            while (k < t_.size() && !is(k, "{") && !is(k, ";")) ++k;
            k = is(k, "{") ? group(k) : k + 1;
        } else if (w == "assert" || w == "assume" || w == "cover" || w == "restrict") {
            const bool was = on_;
            on_ = false;
            k = body(k, false);
            on_ = was;
        } else if (w == "input" || w == "output" || w == "inout") {
            const size_t e = to_semi(k);
            if (!module_.empty()) {
                ProbeModule& m = out_.modules[module_at_];
                Scope s;
                declared(k, e - 1, &s);
                for (const ProbeLocal& l : s) {
                    const auto had = std::ranges::find_if(m.ports, [&](const auto& p) { return p.first == l.name; });
                    if (had != m.ports.end()) had->second = w;
                    else m.ports.emplace_back(l.name, w);
                }
            }
            k = e;
        } else if (w == "parameter" || w == "localparam") {
            const size_t e = to_semi(k);
            if (!module_.empty())
                for (size_t i = k; i < e; i = opens(i) ? group(i) : i + 1)
                    if (is(i, "=") && t_[i - 1].ident) out_.modules[module_at_].parameters.push_back(t_[i - 1].text);
            k = e;
        } else if (w == "wire") {  // (wire x = a & b;)
            const size_t e = to_semi(k) - 1;
            for (size_t i = k; i < e; i = opens(i) ? group(i) : i + 1)
                if (is(i, "=") && name(i - 1) && !is(i + 1, "=")) assigned(i - 1, i, e);
            k = e + 1;
        } else if (name(k) && is(k + 1, ":") && !is(k + 2, ":")) {
            k += 2;  // (a label, a generate case's choice)
        } else if (w == "typedef" || w == "enum") {
            const size_t e = to_semi(k);
            if (w == "enum" || is(k + 1, "enum")) enumeration(k, e - 1);
            k = e;
        } else if (name(k)) {
            size_t e = k + 1;
            if (is(e, "#")) e = is(e + 1, "(") ? group(e + 1) : e + 2;
            size_t n = e + 1;
            while (name(e) && is(n, "[")) n = group(n);
            if (name(e) && is(n, "(")) {
                k = instance(k);
            } else {
                e = to_semi(k);
                typed(k, e - 1);
                k = e;
            }
        } else if (!t_[k].ident && t_[k].text[0] != '$') {  // (a generate case's choice: a number)
            while (k < t_.size() && !is(k, ":") && !is(k, ";")) k = opens(k) ? group(k) : k + 1;
            ++k;
        } else {
            k = to_semi(k);
        }
        prototype = false;
    }
    if (!must(end.empty())) return t_.size();
    return k;
}

bool Prober::write() {
    const size_t sites = out_.sites.size(), owners = out_.owners.size(), modules = out_.modules.size();
    (void)items(0, {});
    if (failed_) {
        const u32 l = t_[failed_ - 1].line;
        const SvPre::Place at = l && l <= s_.read.lines.size() ? s_.read.lines[l - 1] : SvPre::Place{};
        s_.why = std::string(path_base(s_.read.files[at.file])) + ":" + std::to_string(at.line) + ": not read as SystemVerilog's statements";
        out_.sites.resize(sites), out_.owners.resize(owners), out_.modules.resize(modules);
        calls.clear();
        return false;
    }
    std::ranges::stable_sort(in_, {}, [](const auto& p) { return p.first; });
    // (Each line said to be the one it came from: what the compiler says of it is then said of the source.)
    std::string& out = s_.text;
    out.clear();
    const std::string& src = s_.read.text;
    size_t next = 0, line = 0;
    u32 file = ~0u, want = 0;
    for (size_t i = 0; i < src.size(); ++line) {
        const SvPre::Place at = line < s_.read.lines.size() ? s_.read.lines[line] : SvPre::Place{0, want};
        if (at.file != file || at.line != want) out += "`line " + std::to_string(at.line) + " \"" + s_.read.files[at.file] + "\" 0\n";
        file = at.file, want = at.line + 1;
        size_t nl = src.find('\n', i);
        nl = nl == std::string::npos ? src.size() : nl + 1;
        for (; next < in_.size() && in_[next].first < nl; ++next) {
            out.append(src, i, in_[next].first - i);
            i = in_[next].first;
            out += in_[next].second;
        }
        out.append(src, i, nl - i);
        i = nl;
    }
    return true;
}

}  // namespace

void sv_probe(std::vector<ProbeSource>* sources, ProbeCall call, ProbeDesign* out, const ProbeWaves& waves) {
    *out = {};
    std::set<std::string> constant, seen;
    std::map<std::string, std::set<std::string>> calls;
    for (ProbeSource& s : *sources)
        if (!s.left) Prober(s, call, seen, waves, out).constants(&constant, &calls);
    std::vector<std::string> todo(constant.begin(), constant.end());
    while (!todo.empty()) {
        const std::string f = std::move(todo.back());
        todo.pop_back();
        if (const auto it = calls.find(f); it != calls.end())
            for (const std::string& c : it->second)
                if (constant.insert(c).second) todo.push_back(c);
    }
    std::vector<std::pair<u32, std::string>> called;
    for (ProbeSource& s : *sources) {
        if (s.left) continue;
        Prober p(s, call, constant, waves, out);
        if (!p.write()) {
            s.left = true;
            continue;
        }
        called.insert(called.end(), p.calls.begin(), p.calls.end());
    }
    std::map<std::string, std::vector<u32>, std::less<>> subs;
    for (u32 i = 0; i < out->owners.size(); ++i)
        if (out->owners[i].sub()) subs[out->owners[i].name].push_back(i);
    for (const auto& [n, name] : called)
        if (const auto it = subs.find(name); it != subs.end())
            for (const u32 o : it->second)
                if (std::ranges::find(out->sites[n].calls, o) == out->sites[n].calls.end()) out->sites[n].calls.push_back(o);
}

std::string_view probe_package() {
    static const std::string text = "package blit_sim;" + std::string(kImports) + " endpackage\n";
    return text;
}

const ProbeModule::Instance* ProbeModule::instance(std::string_view n) const {
    const auto it = std::ranges::find_if(instances, [&](const Instance& i) { return i.name == n; });
    return it == instances.end() ? nullptr : &*it;
}

const ProbeModule* ProbeDesign::module(std::string_view n) const {
    const auto it = std::ranges::find_if(modules, [&](const ProbeModule& m) { return m.name == n; });
    return it == modules.end() ? nullptr : &*it;
}

std::string_view ProbeDesign::named(const ProbeModule& m, const std::string& signal, u64 value) const {
    const auto t = m.types.find(signal);
    if (t == m.types.end()) return {};
    const std::vector<std::pair<u64, std::string>>* values = nullptr;
    if (const auto e = m.enums.find(t->second); e != m.enums.end()) values = &e->second;
    for (size_t i = 0; !values && i < modules.size(); ++i)  // (a package's)
        if (const auto e = modules[i].enums.find(t->second); e != modules[i].enums.end()) values = &e->second;
    if (values)
        for (const auto& [v, n] : *values)
            if (v == value) return n;
    return {};
}

i64 ProbeDesign::at(std::string_view path, u32 line, std::string* why) const {
    const auto f = std::ranges::find(files, path);
    if (f == files.end()) return *why = "this file is not one of the simulation's, or could not be made to stop", -1;
    const u32 file = static_cast<u32>(f - files.begin());
    i64 starts = -1, within = -1, next = -1;
    for (size_t i = 0; i < sites.size(); ++i) {
        const ProbeSite& s = sites[i];
        if (s.file != file) continue;
        if (s.line == line && (starts < 0 || s.col < sites[static_cast<size_t>(starts)].col)) starts = static_cast<i64>(i);
        if (s.line < line && line <= s.last && (within < 0 || s.line > sites[static_cast<size_t>(within)].line)) within = static_cast<i64>(i);
        if (s.line > line && (next < 0 || s.line < sites[static_cast<size_t>(next)].line)) next = static_cast<i64>(i);
    }
    if (starts >= 0) return starts;
    if (within >= 0) return within;
    // (The next one, if no other module starts between.)
    if (next >= 0) {
        const u32 to = sites[static_cast<size_t>(next)].line;
        if (std::ranges::none_of(modules, [&](const ProbeModule& m) { return m.file == file && m.line > line && m.line <= to; })) return next;
    }
    return *why = "nothing is done on this line or after it in its module", -1;
}

std::vector<u32> ProbeDesign::beside(u32 site) const {
    std::vector<u32> out;
    for (u32 i = 0; i < sites.size(); ++i)
        if (i == site || (sites[i].file == sites[site].file && sites[i].line == sites[site].line && sites[i].col == sites[site].col)) out.push_back(i);
    return out;
}

const ProbeModule* ProbeDesign::of(std::string_view path, const std::string& top, u32* line) const {
    if (line) *line = 0;
    std::vector<std::string_view> parts;  // (an escaped name has its dots to itself)
    for (size_t i = 0, from = 0; i <= path.size(); ++i) {
        if (i < path.size() && path[i] == '\\')
            while (i < path.size() && path[i] != ' ') ++i;
        if (i >= path.size() || path[i] == '.') parts.push_back(path.substr(from, i - from)), from = i + 1;
    }
    const ProbeModule* m = module(top.empty() && !parts.empty() ? parts[0] : std::string_view(top));
    for (size_t i = 1; m && i < parts.size(); ++i) {
        std::string_view n = parts[i];
        while (n.ends_with(' ')) n.remove_suffix(1);
        const ProbeModule::Instance* in = m->instance(n);
        if (!in && (n.ends_with(']') || n.ends_with(')'))) in = m->instance(n.substr(0, n.find_first_of("[(")));
        if (!in) continue;  // (a generate's block, a named one)
        if (line) *line = in->line;
        m = module(in->type);
    }
    return m;
}

}  // namespace blit
