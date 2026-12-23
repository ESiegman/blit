// VHDL's statements, processes, subprograms and instances, for the debugger
// of a simulation (simprobe.hpp's ProbeDesign).
#include <algorithm>
#include <utility>

#include "hdltokens.hpp"
#include "simprobe.hpp"

namespace blit {

namespace {

// The words, blank past their end.
struct Tokens {
    std::vector<HdlTok> all;
    const HdlTok& operator[](size_t k) const {
        static const HdlTok none;
        return k < all.size() ? all[k] : none;
    }
    size_t size() const { return all.size(); }
};

class Reader {
public:
    Reader(const ProbeText& s, u32 file, ProbeDesign* out) : s_(s), file_(file), out_(*out), t_{vhdl_tokens(s.text)} {}
    bool read();  // (false: not VHDL as it knows it)

private:
    bool is(size_t k, std::string_view w) const { return k < t_.size() && t_[k].low == w; }
    // What does not read as expected ends the reading: every reader then
    // returns the end of the words.
    mutable bool failed_ = false;
    bool must(bool ok) const { return failed_ = failed_ || !ok, !failed_; }
    size_t semi(size_t k) const {  // after the ; that ends what starts at k
        k = vhdl_to_semi(t_.all, k, t_.size());
        if (!must(k < t_.size())) return t_.size();
        return k + 1;
    }
    size_t group(size_t k) const {
        const size_t e = hdl_skip_group(t_.all, k);
        if (!must(e < t_.size() && e > k)) return t_.size();
        return e + 1;
    }
    size_t label(size_t k) const { return k + 1 < t_.size() && t_[k].ident && is(k + 1, ":") && !is(k + 2, "=") ? k + 2 : k; }
    std::string text(size_t from, size_t to) const {
        std::string out;
        if (from >= to) return out;
        for (const char c : hdl_text_of(s_.text, t_.all, from, to - 1)) {
            const bool space = c == ' ' || c == '\t' || c == '\n' || c == '\r';
            if (!space || (!out.empty() && out.back() != ' ')) out += space ? ' ' : c;
        }
        return out;
    }
    size_t entity(size_t k);
    size_t declarations(size_t k);         // to the begin or the end after them
    size_t concurrent(size_t k);           // to the end that ends them
    size_t process(size_t k, const std::string& named);
    size_t subprogram(size_t k);
    size_t sequence(size_t k);             // to the end, elsif, else or when that ends it
    void site(size_t k, size_t until);
    bool edges(size_t from, size_t to);    // (whether an edge is waited for there)
    u32 owner(ProbeOwner::Kind kind, std::string name, std::string shown, size_t k);

    const ProbeText& s_;
    u32 file_;
    ProbeDesign& out_;
    Tokens t_;
    std::string module_;
    i64 owner_ = -1;
    bool edge_ = false;  // (the next statement is the one after an edge)

public:
    std::vector<std::pair<u32, std::string>> calls;
};

u32 Reader::owner(ProbeOwner::Kind kind, std::string name, std::string shown, size_t k) {
    ProbeOwner o;
    o.kind = kind, o.name = std::move(name), o.shown = std::move(shown), o.module = module_;
    if (o.shown.size() > 80) o.shown = o.shown.substr(0, 77) + "...";
    o.file = file_, o.line = t_[k].line, o.first = ~0u;
    out_.owners.push_back(std::move(o));
    return static_cast<u32>(out_.owners.size() - 1);
}

void Reader::site(size_t k, size_t until) {
    if (owner_ < 0) return;
    ProbeSite s;
    s.file = file_, s.line = t_[k].line, s.last = t_[until > k ? until - 1 : k].line, s.col = t_[k].col, s.owner = static_cast<u32>(owner_);
    const u32 n = static_cast<u32>(out_.sites.size());
    ProbeOwner& o = out_.owners[static_cast<size_t>(owner_)];
    if (o.first == ~0u) o.first = n;
    if (std::exchange(edge_, false) && o.clocked == ~0u) o.clocked = n;
    for (size_t i = k; i < until; ++i)
        if (t_[i].ident && !vhdl_reserved(t_[i].low) && (is(i + 1, "(") || (i == k && is(i + 1, ";")))) calls.emplace_back(n, t_[i].low);
    out_.sites.push_back(std::move(s));
}

bool Reader::edges(size_t from, size_t to) {
    if (owner_ < 0) return false;
    bool any = false;
    for (size_t k = from; k < to; ++k) {
        const bool rising = is(k, "rising_edge"), falling = is(k, "falling_edge");
        ProbeOwner::Edge e;
        if ((rising || falling) && is(k + 1, "(")) {
            const size_t end = group(k + 1) - 1;
            for (size_t i = k + 2; i < end; ++i) e.signal += t_[i].low;
            e.rising = rising;
        } else if (is(k, "event") && k > 1 && is(k - 1, "'") && t_[k - 2].ident) {  // (clk'event and clk = '1')
            e.signal = t_[k - 2].low;
            for (size_t i = from; i + 2 < to + 1; ++i)
                if (t_[i].low == e.signal && is(i + 1, "=")) e.rising = !is(i + 2, "'0'");
        } else {
            continue;
        }
        any = true;
        auto& all = out_.owners[static_cast<size_t>(owner_)].edges;
        if (std::ranges::none_of(all, [&](const ProbeOwner::Edge& o) { return o.signal == e.signal && o.rising == e.rising; })) all.push_back(std::move(e));
    }
    return any;
}

size_t Reader::sequence(size_t k) {
    for (;;) {
        if (!must(k < t_.size())) return t_.size();
        if (is(k, "end") || is(k, "elsif") || is(k, "else") || is(k, "when")) return k;
        k = label(k);
        if (is(k, "if")) {
            size_t then = k;
            while (then < t_.size() && !is(then, "then")) then = is(then, "(") ? group(then) : then + 1;
            if (!must(then < t_.size())) return t_.size();
            site(k, then);
            if (edges(k, then)) edge_ = true;
            k = sequence(then + 1);
            while (is(k, "elsif")) {
                for (then = k; then < t_.size() && !is(then, "then");) then = is(then, "(") ? group(then) : then + 1;
                if (!must(then < t_.size())) return t_.size();
                edge_ = edges(k, then);
                k = sequence(then + 1);
            }
            edge_ = false;
            if (is(k, "else")) k = sequence(k + 1);
            if (!must(is(k, "end"))) return t_.size();
            k = semi(k);
        } else if (is(k, "case")) {
            size_t e = k;
            while (e < t_.size() && !is(e, "is")) e = is(e, "(") ? group(e) : e + 1;
            if (!must(e < t_.size())) return t_.size();
            site(k, e);
            for (k = e + 1; is(k, "when");) {
                while (k + 1 < t_.size() && !(is(k, "=") && is(k + 1, ">")) && !is(k, "=>")) k = is(k, "(") ? group(k) : k + 1;
                k = sequence(k + (is(k, "=>") ? 1 : 2));
            }
            if (!must(is(k, "end"))) return t_.size();
            k = semi(k);
        } else if (is(k, "loop") || is(k, "while") || is(k, "for")) {
            size_t e = k;
            while (e < t_.size() && !is(e, "loop")) e = is(e, "(") ? group(e) : e + 1;
            if (!must(e < t_.size())) return t_.size();
            site(k, e);
            k = sequence(e + 1);
            if (!must(is(k, "end"))) return t_.size();
            k = semi(k);
        } else if (is(k, "block") || is(k, "begin")) {
            if (!must(false)) return t_.size();  // (VHDL-2019's sequential block)
        } else {
            const size_t e = semi(k);
            site(k, e);
            if (is(k, "wait") && edges(k, e)) edge_ = true;
            k = e;
        }
    }
}

size_t Reader::subprogram(size_t k) {
    const size_t start = k;
    while (is(k, "pure") || is(k, "impure")) ++k;
    const bool task = is(k, "procedure");
    const size_t named = k + 1;
    size_t e = named;
    while (e < t_.size() && !is(e, "is") && !is(e, ";")) e = is(e, "(") ? group(e) : e + 1;
    if (!must(named < t_.size() && e < t_.size())) return t_.size();
    if (is(e, ";") || is(e + 1, "new")) return semi(e);  // (declared, or an instance of one)
    const i64 was = owner_;
    owner_ = owner(task ? ProbeOwner::Kind::kTask : ProbeOwner::Kind::kFunction, t_[named].low, (task ? "procedure " : "function ") + t_[named].text, start);
    const i64 mine = owner_;
    k = declarations(e + 1);
    owner_ = mine;
    if (!must(is(k, "begin"))) return t_.size();
    k = sequence(k + 1);
    if (!must(is(k, "end"))) return t_.size();
    owner_ = was;
    return semi(k);
}

size_t Reader::declarations(size_t k) {
    while (k < t_.size() && !is(k, "begin") && !is(k, "end")) {
        if (is(k, "function") || is(k, "procedure") || is(k, "pure") || is(k, "impure")) {
            k = subprogram(k);
        } else if (is(k, "component") || is(k, "record") || is(k, "units") || is(k, "protected")) {
            const std::string what = t_[k].low;
            while (k + 1 < t_.size() && !(is(k, "end") && (is(k + 1, what) || what == "component"))) ++k;
            k = semi(k);
        } else if (is(k, "type")) {  // (a record's fields end with ; too)
            size_t e = k;
            while (e < t_.size() && !is(e, ";") && !is(e, "record") && !is(e, "protected") && !is(e, "units")) e = is(e, "(") ? group(e) : e + 1;
            k = is(e, ";") ? e + 1 : e;
        } else {
            k = semi(k);
        }
    }
    if (!must(k < t_.size())) return t_.size();
    return k;
}

size_t Reader::process(size_t k, const std::string& named) {
    const size_t start = k++;
    if (is(k, "(")) k = group(k);
    owner_ = owner(ProbeOwner::Kind::kProcess, named, (named.empty() ? "" : named + ": ") + text(start, k), start);
    const i64 mine = owner_;
    if (is(k, "is")) ++k;
    k = declarations(k);
    if (!must(is(k, "begin"))) return t_.size();
    owner_ = mine;
    edge_ = false;
    k = sequence(k + 1);
    if (!must(is(k, "end"))) return t_.size();
    edge_ = false;
    owner_ = -1;
    return semi(k);
}

size_t Reader::concurrent(size_t k) {
    while (!is(k, "end") && !is(k, "elsif") && !is(k, "else") && !is(k, "when")) {
        if (!must(k < t_.size())) return t_.size();
        const size_t start = k;
        k = label(k);
        const std::string named = k > start ? t_[start].low : std::string();
        if (is(k, "postponed")) ++k;
        if (is(k, "begin")) {
            ++k;
        } else if (is(k, "process")) {
            k = process(k, named);
        } else if (is(k, "block")) {
            ++k;
            if (is(k, "(")) k = group(k);
            if (is(k, "is")) ++k;
            k = concurrent(declarations(k) + 1);
            k = semi(k);
        } else if (is(k, "for") || is(k, "if") || is(k, "case")) {
            for (;;) {  // (each arm of an if, or of a case)
                while (k < t_.size() && !is(k, "generate")) k = is(k, "(") ? group(k) : k + 1;
                if (!must(k < t_.size())) return t_.size();
                ++k;
                if (is(k, "when"))
                    while (k < t_.size() && !(is(k, "=") && is(k + 1, ">"))) ++k;
                if (is(k, "=")) k += 2;
                static const char* const kDeclares[] = {"signal", "constant", "type", "subtype", "function", "procedure", "attribute", "component", "alias"};
                if (std::ranges::any_of(kDeclares, [&](const char* w) { return is(k, w); })) k = declarations(k);
                k = concurrent(k);
                while (is(k, "end") && !is(k + 1, "generate")) k = concurrent(semi(k));  // (an arm's own end)
                if (is(k, "end")) break;
                if (is(k, "when")) {
                    while (k < t_.size() && !(is(k, "=") && is(k + 1, ">"))) ++k;
                    k = concurrent(k + 2);
                    while (is(k, "when")) {
                        while (k < t_.size() && !(is(k, "=") && is(k + 1, ">"))) ++k;
                        k = concurrent(k + 2);
                    }
                    if (is(k, "end")) break;
                }
            }
            k = semi(k);
        } else {
            const size_t e = semi(k);
            size_t i = k;
            bool instance = is(k, "entity") || is(k, "component") || is(k, "configuration"), assigned = false;
            for (; i < e && !instance && !assigned; i = is(i, "(") ? group(i) : i + 1) {
                instance = (is(i, "port") || is(i, "generic")) && is(i + 1, "map");
                assigned = (is(i, "<") && is(i + 1, "=")) || is(i, "<=");
            }
            if (instance && !named.empty()) {
                size_t n = k + (is(k, "entity") || is(k, "component") || is(k, "configuration"));
                while (is(n + 1, ".")) n += 2;
                if (n < e && !module_.empty())
                    for (ProbeModule& m : out_.modules)
                        if (m.name == module_) m.instances.push_back({named, t_[n].low, t_[start].line});
            } else if (assigned) {
                owner_ = owner(ProbeOwner::Kind::kAssign, named, "", k);
                size_t to = k;
                while (to < e && !is(to, "<") && !is(to, "<=")) to = is(to, "(") ? group(to) : to + 1;
                out_.owners.back().shown = text(k, to) + " <=";
                site(k, e);
                owner_ = -1;
            }
            k = e;
        }
    }
    return k;
}

size_t Reader::entity(size_t k) {
    const std::string named = t_[k + 1].low;
    const size_t start = k;
    ProbeModule m;
    m.name = named, m.file = file_, m.line = t_[start].line;
    for (k += 3; k < t_.size() && !is(k, "end") && !is(k, "begin"); k = semi(k)) {
        const bool ports = is(k, "port");
        if ((!ports && !is(k, "generic")) || !is(k + 1, "(")) continue;
        const size_t end = group(k + 1) - 1;
        for (size_t i = k + 2; i < end;) {
            std::vector<std::string> names;
            for (; i < end && !is(i, ":"); ++i)
                if (t_[i].ident && !is(i, "signal") && !is(i, "constant")) names.push_back(t_[i].low);
            const std::string way = is(i + 1, "out") || is(i + 1, "buffer") ? "output" : is(i + 1, "inout") ? "inout" : "input";
            for (std::string& n : names) {
                if (ports) m.ports.emplace_back(std::move(n), way);
                else m.parameters.push_back(std::move(n));
            }
            while (i < end && !is(i, ";")) i = is(i, "(") ? group(i) : i + 1;
            ++i;
        }
    }
    const auto it = std::ranges::find_if(out_.modules, [&](const ProbeModule& o) { return o.name == named; });
    if (it == out_.modules.end()) {
        out_.modules.push_back(std::move(m));
    } else {  // (its architecture was read first)
        m.instances = std::move(it->instances);
        *it = std::move(m);
    }
    if (is(k, "begin"))
        while (k < t_.size() && !is(k, "end")) k = semi(k);
    return semi(k);
}

bool Reader::read() {
    for (size_t k = 0; k < t_.size();) {
        if (is(k, "entity") && is(k + 2, "is")) {
            k = entity(k);
        } else if (is(k, "architecture") && is(k + 2, "of") && k + 3 < t_.size()) {
            module_ = t_[k + 3].low;
            if (!out_.module(module_)) {
                ProbeModule m;
                m.name = module_, m.file = file_, m.line = t_[k].line;
                out_.modules.push_back(std::move(m));
            }
            k = declarations(k + 5);
            if (!must(is(k, "begin"))) return false;
            k = semi(concurrent(k + 1));
            module_.clear();
        } else if (is(k, "package") && is(k + 1, "body")) {
            k = semi(declarations(k + 4));
        } else if (is(k, "package") && !is(k + 3, "new")) {
            k = semi(declarations(k + 3));
        } else {
            k = semi(k);
        }
    }
    return !failed_;
}

}  // namespace

void vhdl_probe(const std::vector<ProbeText>& sources, ProbeDesign* out) {
    *out = {};
    std::vector<std::pair<u32, std::string>> called;
    for (const ProbeText& s : sources) {
        const size_t sites = out->sites.size(), owners = out->owners.size(), files = out->files.size();
        Reader r(s, static_cast<u32>(files), out);
        out->files.push_back(s.path);
        if (r.read()) called.insert(called.end(), r.calls.begin(), r.calls.end());
        else out->sites.resize(sites), out->owners.resize(owners), out->files.resize(files);  // (what was read of it is not to be trusted)
    }
    for (const auto& [n, name] : called)
        for (u32 i = 0; i < out->owners.size(); ++i)
            if (out->owners[i].sub() && out->owners[i].name == name && std::ranges::find(out->sites[n].calls, i) == out->sites[n].calls.end()) out->sites[n].calls.push_back(i);
}

}  // namespace blit
