// Herbgrind's findings read (precision.hpp): one run with
// `--output-sexp`, whose report has an entry for each place a number left
// the program's arithmetic (printed, compared, made an integer), and in it
// each operation the error there came from: its expression, the inputs that
// made it go wrong, and its bits of error.
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <functional>
#include <map>

#include "precision.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 200;       // (a report's lists in lists)
constexpr double kBitsThatMatter = 5;  // (Herbgrind's own threshold for following an operation)

// The report's text as lists of words.
struct Sexp {
    std::string word;  // (a list has none)
    bool list = false;
    std::vector<Sexp> in;
    const Sexp* of(std::string_view name) const {  // the list in it that begins with a word
        for (const Sexp& s : in)
            if (s.list && !s.in.empty() && !s.in[0].list && s.in[0].word == name) return &s;
        return nullptr;
    }
    std::string text(std::string_view name) const {
        const Sexp* s = of(name);
        return s && s->in.size() > 1 && !s->in[1].list ? s->in[1].word : std::string();
    }
    double number(std::string_view name, double none = -1) const {
        const std::string t = text(name);
        return t.empty() ? none : std::strtod(t.c_str(), nullptr);
    }
};

class SexpReader {
public:
    explicit SexpReader(std::string_view s) : s_(s) {}
    std::vector<Sexp> all() {
        std::vector<Sexp> out;
        while (blank(), at_ < s_.size()) {
            if (s_[at_] == ')') {  // (one too many)
                ++at_;
                continue;
            }
            out.push_back(one(0));
        }
        return out;
    }

private:
    void blank() {
        while (at_ < s_.size() && (static_cast<unsigned char>(s_[at_]) <= ' ' || s_[at_] == ',')) ++at_;
    }
    Sexp one(int depth) {
        Sexp x;
        if (s_[at_] == '(') {
            ++at_, x.list = true;
            while (blank(), at_ < s_.size() && s_[at_] != ')') {
                if (depth < kDeepest) x.in.push_back(one(depth + 1));
                else ++at_;
            }
            if (at_ < s_.size()) ++at_;
        } else if (s_[at_] == '"') {
            for (++at_; at_ < s_.size() && s_[at_] != '"'; ++at_) x.word += s_[at_];
            if (at_ < s_.size()) ++at_;
        } else {
            while (at_ < s_.size() && static_cast<unsigned char>(s_[at_]) > ' ' && s_[at_] != '(' && s_[at_] != ')' && s_[at_] != ',') x.word += s_[at_++];
        }
        return x;
    }
    std::string_view s_;
    size_t at_ = 0;
};

// 1.000000e16 as 1e+16, 0.500000 as 0.5: its digits, without the zeros they are filled with.
std::string number_short(const std::string& word) {
    double v = 0;
    const auto [end, err] = std::from_chars(word.data(), word.data() + word.size(), v);
    if (err != std::errc{} || end != word.data() + word.size()) return word;
    char buf[40];
    const auto done = std::to_chars(buf, buf + sizeof buf, v);
    return {buf, done.ptr};
}

// An FPCore expression as C would write it.
std::string infix(const Sexp& x, int around) {
    if (!x.list) return number_short(x.word);
    if (x.in.empty()) return "()";
    const std::string op = x.in[0].list ? infix(x.in[0], 0) : x.in[0].word;
    const int binds = op == "+" || op == "-" ? 1 : op == "*" || op == "/" ? 2 : 0;
    if (binds && x.in.size() == 2) return op + infix(x.in[1], 3);
    if (binds && x.in.size() > 2) {
        std::string s = infix(x.in[1], binds - 1);
        for (size_t i = 2; i < x.in.size(); ++i) {
            const std::string by = infix(x.in[i], binds);
            // (x - 4, as a compiler makes it: x + -4)
            if (op == "+" && !x.in[i].list && by.size() > 1 && by[0] == '-') s += " - " + by.substr(1);
            else s += " " + op + " " + by;
        }
        return binds <= around ? "(" + s + ")" : s;
    }
    std::string s = op + "(";
    for (size_t i = 1; i < x.in.size(); ++i) s += (i > 1 ? ", " : "") + infix(x.in[i], 0);
    return s + ")";
}

PrecisionPlace place(const Sexp& x) {
    PrecisionPlace p;
    if (const std::string f = x.text("filename"); f != "Unknown") p.file = f;
    if (const double n = x.number("line-num", 0); !p.file.empty() && n > 0 && n < 4e9) p.line = static_cast<u32>(n);
    p.function = x.text("function");
    return p;
}

// (Ranges Herbgrind never filled in are the other way round, or endless.)
bool known_range(const std::string& low, const std::string& high) {
    const double a = std::strtod(low.c_str(), nullptr), b = std::strtod(high.c_str(), nullptr);
    return !low.empty() && !high.empty() && a <= b;
}

PrecisionLoss loss(const Sexp& x) {
    PrecisionLoss l;
    l.at = place(x);
    l.bits = x.number("avg-error"), l.most = x.number("max-error");
    l.times = static_cast<u64>(std::max(0.0, x.number("num-calls", 0)));
    if (const Sexp* e = x.of("expr"))
        if (const Sexp* core = e->of("FPCore"); core && core->in.size() > 2) {
            l.expression = infix(core->in.back(), 0);
            if (core->in[1].list)
                for (const Sexp& name : core->in[1].in) l.inputs.push_back({name.word, {}, {}, {}});
        }
    if (const Sexp* r = x.of("var-problematic-ranges"))
        for (PrecisionInput& in : l.inputs)
            if (const Sexp* v = r->of(in.name)) {
                const std::string low = v->text("range-min"), high = v->text("range-max");
                if (known_range(low, high)) in.low = number_short(low), in.high = number_short(high);
            }
    if (const Sexp* e = x.of("example"); e && !e->in.empty() && e->in.back().list)
        for (size_t i = 0; i < e->in.back().in.size() && i < l.inputs.size(); ++i) l.inputs[i].example = number_short(e->in.back().in[i].word);
    return l;
}

// Herbgrind's Valgrind is of 2019 and reads no DWARF 5, what compilers write
// today: it names the function then, and no line. So the program's own
// addresses are asked of addr2line too. One that can be loaded anywhere
// (ELF's type 3) stands where Valgrind puts it.
std::string lines_script(const std::string& program) {
    const std::string p = sh_word(program);
    return precision_part("lines", "b=0; [ \"$(od -An -tu1 -j16 -N1 " + p + " | tr -d ' ')\" = 3 ] && b=$((0x108000))\n"
                                   "sed -n 's/.*(instr-addr \\([0-9A-Fa-f]*\\)).*/\\1/p' \"$d/report\" | sort -u | while read -r a; do\n"
                                   "printf '%s\\t' \"$a\"; addr2line -f -C -e " + p + " \"$(printf '0x%x' $((0x$a - b)))\" 2>/dev/null | tr '\\n' '\\t'; echo; done");
}

// Its lines: the address, the function, and file:line, with a tab between.
std::map<std::string, PrecisionPlace> lines_read(std::string_view text) {
    std::map<std::string, PrecisionPlace> out;
    for (const std::string_view l : str_split(text, '\n')) {
        const std::vector<std::string_view> f = str_split(l, '\t');
        if (f.size() < 3) continue;
        const std::string_view at = f[2].substr(0, f[2].find(" (discriminator"));
        const size_t colon = at.rfind(':');
        if (colon == std::string_view::npos || at.starts_with('?')) continue;
        if (const int line = std::atoi(std::string(at.substr(colon + 1)).c_str()); line > 0) out[std::string(f[0])] = {std::string(at.substr(0, colon)), static_cast<u32>(line), std::string(f[1])};
    }
    return out;
}

class HerbgrindRun : public PrecisionRun {
public:
    explicit HerbgrindRun(PrecisionTarget t) : target_(std::move(t)) {}
    std::optional<PrecisionStep> next() override {
        if (ran_) return {};
        return PrecisionStep{precision_script(target_, "herbgrind", "--output-sexp --outfile=\"$d/report\"", precision_part("report", "cat \"$d/report\"") + lines_script(target_.program)), {}, "following every operation with exact numbers beside it"};
    }
    bool take(std::string_view out, std::string* why) override {
        ran_ = true;
        const std::map<std::string, std::string> parts = precision_parts(out);
        if (*why = precision_failed(parts); !why->empty()) return false;
        if (!parts.contains("report")) return *why = "it did not run to its end", false;
        const std::string& said = parts.at("report");
        if (str_trim(said).empty() && parts.at("err").find("Didn't find any marks") == std::string::npos) return *why = "it wrote no report", false;
        if (const auto l = parts.find("lines"); l != parts.end()) lines_ = lines_read(l->second);
        read(said);
        if (std::ranges::any_of(r_.losses, [](const PrecisionLoss& l) { return !l.at.line; }))
            r_.notes.push_back("Some operations have no line: they are a library's, or the program was built without -g (and with DWARF 5, addr2line is needed to read it).");
        if (const std::string status(str_trim(parts.at("status"))); status != "0") r_.notes.push_back("The program ended with status " + status + ".");
        return true;
    }
    PrecisionReport report() override { return r_; }

private:
    PrecisionPlace placed(const Sexp& x) const {
        const PrecisionPlace p = place(x);
        const auto at = lines_.find(x.text("instr-addr"));
        return p.line || at == lines_.end() ? p : at->second;
    }
    void read(std::string_view said) {
        std::map<std::string, size_t> known;  // (an operation, by its address: it is said again under each result it spoils)
        for (const Sexp& x : SexpReader(said).all()) {
            if (!x.list || x.in.empty() || x.in[0].list) continue;
            PrecisionResult to;
            const std::string& kind = x.in[0].word;
            to.kind = kind == "output" ? PrecisionResult::kPrinted : kind == "compare" ? PrecisionResult::kBranch : kind == "convert" ? PrecisionResult::kInteger : PrecisionResult::kOther;
            to.at = placed(x);
            to.bits = x.number("avg-error"), to.most = x.number("max-error");
            to.times = static_cast<u64>(std::max(0.0, x.number("num-calls", 0)));
            to.wrong = static_cast<u64>(std::max(0.0, x.number("num-wrong", 0)));
            if (kind == "output") to.nth = static_cast<u32>(std::max(0.0, x.number("argIdx", 0))) + 1;
            if (const Sexp* in = x.of("influences"); in && in->in.size() > 1)
                for (const Sexp& i : in->in[1].in) {
                    if (!i.list) continue;
                    PrecisionLoss l = loss(i);
                    l.at = placed(i);
                    const std::string key = i.text("instr-addr") + " " + l.at.file + ":" + std::to_string(l.at.line);
                    const auto [at, fresh] = known.emplace(key, r_.losses.size());
                    if (fresh) r_.losses.push_back(std::move(l));
                    if (std::ranges::find(to.causes, at->second) == to.causes.end()) to.causes.push_back(at->second);
                }
            if (!to.causes.empty() || to.wrong || to.most >= kBitsThatMatter) r_.results.push_back(std::move(to));
        }
    }
    PrecisionTarget target_;
    std::map<std::string, PrecisionPlace> lines_;  // by address
    PrecisionReport r_;
    bool ran_ = false;
};

}  // namespace

std::unique_ptr<PrecisionRun> herbgrind_run(const PrecisionTarget& target) { return std::make_unique<HerbgrindRun>(target); }

}  // namespace blit
