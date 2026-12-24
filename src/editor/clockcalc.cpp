// A PLL's settings worked out (clockcalc.hpp).
#include "clockcalc.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "calc.hpp"
#include "compat.hpp"
#include "json.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kXilinx[] = {
#embed "clocks/xilinx.json" suffix(, )
    0};
constexpr char kLattice[] = {
#embed "clocks/lattice.json" suffix(, )
    0};
constexpr char kStm32[] = {
#embed "clocks/stm32.json" suffix(, )
    0};
constexpr char kOthers[] = {
#embed "clocks/others.json" suffix(, )
    0};
#else
constexpr char kXilinx[] = {
#include "embed/xilinx.json.inc"
    0};
constexpr char kLattice[] = {
#include "embed/lattice.json.inc"
    0};
constexpr char kStm32[] = {
#include "embed/stm32.json.inc"
    0};
constexpr char kOthers[] = {
#include "embed/others.json.inc"
    0};
#endif

constexpr size_t kMostWays = 8;
constexpr size_t kMostTries = 40'000'000;   // (a project's own description may say any range)
constexpr size_t kMostDividers = 1u << 20;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    return out;
}

std::string number(double v, int places = 6) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    std::string s = b;
    if (s.find('.') == std::string::npos) return s;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

// ---- the descriptions read

void read_range(const json::Value& v, TimingRange* r) {
    if (!v) return;
    *r = {};
    for (const json::Value x : v["values"]) r->values.push_back(x.number());
    r->from = v["from"].number(1);
    r->to = std::max(r->from, v["to"].number(r->from));
    r->step = v["step"].number(1);
    if (!(r->step > 0)) r->step = 1;
    if ((r->to - r->from) / r->step > 1e7) r->to = r->from + r->step * 1e7;
    if (v["one"].boolean(false)) {  // (1 too, before a range of even ones)
        r->values = {1};
        for (size_t i = 0; i < std::min<size_t>(static_cast<size_t>((r->to - r->from) / r->step + 1e-9) + 1, 4096); ++i) r->values.push_back(r->from + static_cast<double>(i) * r->step);
    }
    std::ranges::sort(r->values);
}

void read_span(const json::Value& v, ClockSpan* s) {
    if (v.size() == 2) *s = {v.at(0).number() * 1e6, v.at(1).number() * 1e6};
}

using Codes = std::map<std::string, std::shared_ptr<const ClockCode>, std::less<>>;

// What `v` says of a setup, over what it has (a PLL's own, then its source's, its grade's, its mode's).
void read_setup(const json::Value& v, const Codes& codes, ClockSetup* s) {
    if (v["hz"]) s->hz = v["hz"].number();
    read_span(v["in"], &s->in), read_span(v["pfd"], &s->pfd), read_span(v["vco"], &s->vco);
    read_range(v["d"], &s->d), read_range(v["m"], &s->m);
    if (const json::Value p = v["post"]) read_range(p, &s->post), s->post_output = std::string(p["output"].str());
    if (const json::Value p = v["prefer"]) {
        s->prefer = p.is_number() ? ClockSetup::kNear : p.str() == "low" ? ClockSetup::kLow : ClockSetup::kHigh;
        s->prefer_hz = p.number() * 1e6;
    }
    if (v["whole_first"]) s->whole_first = v["whole_first"].boolean();
    if (v["outputs"]) s->outputs.clear();
    for (const json::Value o : v["outputs"]) {
        ClockOutput out;
        out.name = std::string(o["name"].str()), out.what = std::string(o["for"].str()), out.from = std::string(o["from"].str());
        out.port = static_cast<int>(o["port"].number(static_cast<double>(s->outputs.size())));
        read_range(o["div"], &out.div), read_range(o["then"], &out.then);
        read_span(o["hz"], &out.hz);
        s->outputs.push_back(std::move(out));
    }
    if (const json::Value lim = v["out"])  // (the limits of every output)
        for (ClockOutput& o : s->outputs) read_span(lim, &o.hz);
    if (v["buses"]) s->buses.clear();
    for (const json::Value b : v["buses"]) {
        ClockBus bus;
        bus.name = std::string(b["name"].str()), bus.from = std::string(b["from"].str());
        bus.most = b["most"].number() * 1e6;
        read_range(b["div"], &bus.div);
        s->buses.push_back(std::move(bus));
    }
    const auto pairs = [](const json::Value& from, std::vector<std::pair<std::string, std::string>>* to) {
        for (const json::Value x : from) {
            const auto had = std::ranges::find(*to, x.key(), &std::pair<std::string, std::string>::first);
            if (had != to->end()) had->second = std::string(x.str());
            else to->emplace_back(std::string(x.key()), std::string(x.str()));
        }
    };
    pairs(v["set"], &s->set), pairs(v["words"], &s->words);
    if (v["file"]) s->file = std::string(v["file"].str());
    if (v["code"]) {
        const auto c = codes.find(v["code"].str());
        s->code = c == codes.end() ? nullptr : c->second;
    }
}

std::string name_of(const json::Value& v) { return std::string(v["name"].str()); }

// ---- expressions

struct Names {
    std::vector<std::pair<std::string, double>> all;
    void put(std::string n, double v) { all.emplace_back(std::move(n), v); }
    bool eval(std::string_view expr, double* out, std::string* why) const {
        CalcScope scope;
        scope.exact_divide = true;
        for (const auto& [n, v] : all) {
            CalcValue c;
            c.is_float = v != std::floor(v) || std::fabs(v) > 9e15;
            if (c.is_float) c.f = v;
            else c.i = static_cast<i64>(v);
            scope.names.emplace_back(n, c);
        }
        CalcValue v;
        if (!calc_eval(expr, &v, why, &scope)) return false;
        *out = v.is_float ? v.f : static_cast<double>(v.i);
        return std::isfinite(*out);
    }
};

// Every output and bus is a name, 0 where it is not used: a setting may ask of any.
Names names_of(const ClockWay& w) {
    Names n;
    n.put("in", w.in), n.put("d", w.d), n.put("m", w.m), n.put("post", w.post), n.put("pfd", w.pfd), n.put("vco", w.vco);
    const ClockSetup& s = *w.setup;
    for (size_t i = 0; i < s.outputs.size(); ++i) {
        const auto made = std::ranges::find(w.outs, i, &ClockMade::output);
        const bool on = made != w.outs.end();
        const std::string name = lower(s.outputs[i].name);
        n.put(name, on ? made->div : 0), n.put(name + "_then", on ? made->then : 0), n.put("f_" + name, on ? made->hz : 0);
    }
    for (const ClockWay::Bus& b : w.buses) n.put(lower(b.name), b.div), n.put("f_" + lower(b.name), b.hz);
    return n;
}

// "${n:.3}": three decimals; ":b7" seven binary digits; ":x" hexadecimal;
// ":mhz" MHz as they are said; else a whole number, or as few decimals as it needs.
std::string formatted(double v, std::string_view f) {
    char b[64];
    if (f == "mhz") return clock_mhz(v);
    if (f == "x") {
        std::snprintf(b, sizeof b, "0x%llX", static_cast<unsigned long long>(std::max(0.0, std::round(v))));
        return b;
    }
    if (f.starts_with('.')) {
        std::snprintf(b, sizeof b, "%.*f", std::clamp(std::atoi(std::string(f.substr(1)).c_str()), 0, 12), v);
        return b;
    }
    if (f.starts_with('b')) {
        const int bits = std::clamp(std::atoi(std::string(f.substr(1)).c_str()), 1, 64);
        const u64 x = static_cast<u64>(std::max(0.0, std::round(v)));
        std::string out;
        for (int i = bits - 1; i >= 0; --i) out += (x >> i) & 1 ? '1' : '0';
        return out;
    }
    return number(v, 9);
}

// ---- the search

const double* fixed_of(const ClockAsk& a, const std::string& name) {
    const auto it = std::ranges::find(a.fixed, name, &std::pair<std::string, double>::first);
    return it == a.fixed.end() ? nullptr : &it->second;
}

struct Wanted {
    size_t output = 0;
    double hz = 0;            // (0: only its divider was said)
    const double* div = nullptr;
    const double* then = nullptr;
    int from = -1;            // the wanted one it divides
};

struct Search {
    const ClockSetup& s;
    const ClockAsk& ask;
    double in = 0;
    std::vector<Wanted> want;
    bool check = false;  // (d and m were said: what the limits say against them is told, not refused)
    std::vector<ClockWay>* ways;
    size_t setup_at = 0;
    bool vco_reached = false;

    double miss(double vco) const {
        if (s.prefer == ClockSetup::kNear) return std::fabs(vco - s.prefer_hz);
        return s.prefer == ClockSetup::kLow ? vco : -vco;
    }
    // Whether x is the better of two.
    bool better(const ClockWay& x, const ClockWay& y) const {
        const auto off = [](const ClockWay& w) { return std::round(w.error * 1e9); };
        if (off(x) != off(y)) return off(x) < off(y);
        if (x.setup != y.setup) return x.setup < y.setup;
        const bool wx = x.m == std::floor(x.m), wy = y.m == std::floor(y.m);
        if (s.whole_first && wx != wy) return wx;
        const double mx = std::round(miss(x.vco) / 10), my = std::round(miss(y.vco) / 10);
        if (mx != my) return mx < my;
        return x.d < y.d;
    }

    // The divider that comes nearest to `hz` from `base`, within the output's limits.
    bool divide(const ClockOutput& o, const Wanted& w, double base, ClockMade* made) const {
        double best = 1e300;
        const auto attempt = [&](double div, double then) {
            const double hz = base / div / then;
            if (!check && !o.hz.has(hz)) return;
            const double off = w.hz ? std::fabs(hz / w.hz - 1) : 0;
            if (off >= best - 1e-12) return;
            best = off, made->div = div, made->then = then, made->hz = hz;
        };
        const auto over = [&](double then) {
            if (w.div) return attempt(*w.div, then);
            const double x = base / then / w.hz;
            attempt(o.div.clamp_near(x), then);
            attempt(o.div.clamp_up(x), then);
            attempt(o.div.clamp_up(x + (o.div.values.empty() ? o.div.step : 0)), then);
        };
        if (w.then) over(*w.then);
        else
            for (size_t i = 0; i < std::min<size_t>(o.then.size(), 64); ++i) {
                const double then = o.then.at(i);
                const double had = best;
                ClockMade was = *made;
                over(then);
                if (best < had && made->then > made->div) best = had, *made = was;  // (the larger one first)
            }
        made->output = w.output, made->want = w.hz;
        return best < 1e299;
    }

    void at(double d, double pfd, double m, double post) {
        ClockWay w;
        w.setup = &s, w.in = in, w.d = d, w.m = m, w.post = post, w.pfd = pfd, w.vco = pfd * m * post;
        if (!check && !s.vco.has(w.vco)) return;
        vco_reached = true;
        for (const Wanted& x : want) {
            const ClockOutput& o = s.outputs[x.output];
            ClockMade made;
            Wanted y = x;
            if (!s.post_output.empty() && s.post_output == o.name) y.div = &post;
            if (!divide(o, y, x.from < 0 ? w.vco : w.outs[static_cast<size_t>(x.from)].hz, &made)) return;
            w.error += std::fabs(made.error());
            w.outs.push_back(made);
        }
        if (ways->size() == kMostWays && !better(w, ways->back())) return;
        for (const ClockWay& had : *ways)  // (the same VCO and dividers from a slower phase detector)
            if (had.setup == w.setup && std::fabs(had.vco - w.vco) < 1 && std::ranges::equal(had.outs, w.outs, [](const ClockMade& a, const ClockMade& b) { return a.div == b.div && a.then == b.then; })) return;
        ways->insert(std::ranges::find_if(*ways, [&](const ClockWay& y) { return better(w, y); }), std::move(w));
        if (ways->size() > kMostWays) ways->pop_back();
    }

    bool run(std::string* why) {
        const double* const d_said = fixed_of(ask, "d");
        const double* const m_said = fixed_of(ask, "m");
        const double* post_said = fixed_of(ask, "post");
        if (!post_said && !s.post_output.empty()) post_said = fixed_of(ask, lower(s.post_output));
        check = d_said && m_said;
        size_t tries = 0;
        bool pfd_reached = false;
        const size_t ds = d_said ? 1 : std::min(s.d.size(), kMostDividers), posts = post_said ? 1 : std::min(s.post.size(), kMostDividers);
        for (size_t di = 0; di < ds; ++di) {
            const double d = d_said ? *d_said : s.d.at(di);
            const double pfd = in / d;
            if (!check && !s.pfd.has(pfd)) continue;
            pfd_reached = true;
            for (size_t pi = 0; pi < posts; ++pi) {
                const double post = post_said ? *post_said : s.post.at(pi);
                if (m_said) {
                    at(d, pfd, *m_said, post);
                    continue;
                }
                const double lo = s.vco.from ? s.vco.from / pfd / post : 0, hi = s.vco.to ? s.vco.to / pfd / post : 1e18;
                const auto over = [&](const TimingRange& r) {
                    size_t i = r.values.empty() && lo > r.from ? static_cast<size_t>(std::max(0.0, std::floor((lo - r.from) / r.step))) : 0;
                    for (; i < r.size(); ++i) {
                        const double m = r.at(i);
                        if (m > hi * (1 + 1e-9)) break;
                        if (++tries > kMostTries) return false;
                        if (m >= lo * (1 - 1e-9)) at(d, pfd, m, post);
                    }
                    return true;
                };
                bool in_time = true;
                if (s.m.size() <= 4096) {
                    in_time = over(s.m);
                } else {  // (finer than can be tried one by one: the whole ones, and those an output is right at)
                    TimingRange whole = s.m;
                    whole.values.clear(), whole.step = 1, whole.from = std::ceil(s.m.from);
                    in_time = over(whole);
                    for (const Wanted& x : want) {
                        if (x.from >= 0 || !x.hz) continue;
                        const TimingRange& r = s.outputs[x.output].div;
                        for (size_t i = 0; i < std::min<size_t>(r.size(), 4096); ++i) {
                            const double m = s.m.clamp_near(x.hz * r.at(i) / pfd / post);
                            if (m >= lo && m <= hi) at(d, pfd, m, post), ++tries;
                        }
                    }
                }
                if (!in_time) return *why = "there are too many settings to try: say d= or m=", false;
            }
        }
        const auto span = [](const ClockSpan& x) { return clock_mhz(x.from) + " to " + clock_mhz(x.to) + " MHz"; };
        if (!ways->empty()) return true;
        if (!pfd_reached) *why = "no divider brings " + clock_mhz(in) + " MHz to the phase detector's " + span(s.pfd);
        else if (!vco_reached) *why = "no setting reaches the VCO's " + span(s.vco) + " from " + clock_mhz(in) + " MHz";
        else *why = "no divider gives that";
        return false;
    }
};

void finish(ClockWay* w) {
    const ClockSetup& s = *w->setup;
    const auto span = [](const ClockSpan& x) { return clock_mhz(x.from) + " to " + clock_mhz(x.to) + " MHz"; };
    const auto outside = [&](const char* what, double v, const ClockSpan& x) {
        if (!x.has(v)) w->wrong.push_back(std::string(what) + " at " + clock_mhz(v) + " MHz is outside its " + span(x));
    };
    outside("the clock in", w->in, s.in), outside("the phase detector", w->pfd, s.pfd), outside("the VCO", w->vco, s.vco);
    const auto never = [&](const std::string& what, double v, const TimingRange& r) {
        if (!r.has(v)) w->wrong.push_back(what + " cannot be " + number(v));
    };
    never("d", w->d, s.d), never("m", w->m, s.m);
    if (s.post.size() > 1) never("post", w->post, s.post);
    for (const ClockMade& o : w->outs) {
        const ClockOutput& x = s.outputs[o.output];
        outside(x.name.c_str(), o.hz, x.hz), never(x.name + "'s divider", o.div, x.div);
    }
    for (const ClockBus& b : s.buses) {
        double base = 0;
        if (b.from.empty()) base = !w->outs.empty() && w->outs.front().output == 0 ? w->outs.front().hz : 0;
        for (const ClockWay::Bus& x : w->buses)
            if (x.name == b.from) base = x.hz;
        ClockWay::Bus bus{b.name, 1, base, false};
        if (base) bus.div = b.div.clamp_up(b.most ? base / b.most : 1), bus.hz = base / bus.div, bus.over = b.most && bus.hz > b.most * 1.000001;
        if (bus.over) w->wrong.push_back(b.name + " at " + clock_mhz(bus.hz) + " MHz is over its " + clock_mhz(b.most));
        w->buses.push_back(std::move(bus));
    }
    const Names names = names_of(*w);
    for (const auto& [name, expr] : s.set) {
        double v = 0;
        std::string why;
        const size_t colon = expr.rfind(':');
        const std::string_view e(expr), f = colon == std::string::npos ? std::string_view() : e.substr(colon + 1);
        const auto of = std::ranges::find_if(s.outputs, [&](const ClockOutput& o) { return name.starts_with(o.name + " "); });
        // ("CLKOS CLKOS_DIV": a setting only while CLKOS is used)
        const bool only = of != s.outputs.end();
        if (only && std::ranges::none_of(w->outs, [&](const ClockMade& o) { return &s.outputs[o.output] == &*of; })) continue;
        const std::string shown = only ? name.substr(of->name.size() + 1) : name;
        w->set.emplace_back(shown, names.eval(e.substr(0, colon), &v, &why) ? formatted(v, f) : "? (" + why + ")");
    }
}

}  // namespace

std::string clock_mhz(double hz) { return number(hz / 1e6, 6); }

std::vector<ClockUnit> clock_units_read(std::string_view text, std::vector<std::string>* errors) {
    std::vector<ClockUnit> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) {
        errors->push_back("it is not JSON (" + doc.error_where() + ")");
        return out;
    }
    Codes codes;
    for (const json::Value c : doc.root()["codes"]) {
        ClockCode code;
        code.verilog = c["language"].str() == "verilog";
        for (const json::Value l : c["lines"]) code.lines.emplace_back(l.str());
        codes.emplace(std::string(c.key()), std::make_shared<const ClockCode>(std::move(code)));
    }
    for (const json::Value v : doc.root()["plls"]) {
        ClockUnit u;
        u.name = name_of(v);
        u.clock = std::string(v["clock"].str()), u.note = std::string(v["note"].str()), u.usual = std::string(v["usual"].str());
        for (const json::Value x : v["chips"]) u.chips.push_back(lower(x.str()));
        for (const json::Value x : v["files"]) u.files.emplace_back(x.str());
        for (const json::Value x : v["ioc"]) u.ioc.emplace_back(x.str());
        ClockSetup base;
        read_setup(v, codes, &base);
        std::string bad;
        if (u.name.empty()) bad = "a PLL has no name";
        else if (base.outputs.empty() && !v["modes"]) bad = u.name + " has no outputs";
        else if (v["code"] && !base.code) bad = u.name + ": there is no code named \"" + std::string(v["code"].str()) + "\"";
        if (!bad.empty()) {
            errors->push_back(bad);
            continue;
        }
        const auto each = [](const json::Value& list, auto&& f) {  // (none: once, with nothing to say)
            if (!list.size()) f(json::Value());
            for (const json::Value x : list) f(x);
        };
        each(v["sources"], [&](const json::Value& source) {
            each(v["grades"], [&](const json::Value& grade) {
                each(v["modes"], [&](const json::Value& mode) {
                    ClockSetup s = base;
                    if (mode) read_setup(mode, codes, &s), s.mode = name_of(mode);
                    if (source) read_setup(source, codes, &s), s.source = name_of(source);
                    if (grade) read_setup(grade, codes, &s), s.grade = name_of(grade);
                    // (each expression must be one: tried on a setting of its own)
                    ClockWay w;
                    w.setup = &s, w.in = s.hz ? s.hz : 1e6, w.d = w.m = w.post = 1, w.pfd = w.vco = w.in;
                    for (size_t i = 0; i < s.outputs.size(); ++i) w.outs.push_back({i, 0, 1, 1, w.in});
                    for (const ClockBus& b : s.buses) w.buses.push_back({b.name, 1, w.in, false});
                    const Names names = names_of(w);
                    for (const auto& [name, expr] : s.set) {
                        double x = 0;
                        std::string why;
                        if (!names.eval(std::string_view(expr).substr(0, expr.rfind(':')), &x, &why) && bad.empty() && !why.empty()) bad = u.name + ": " + name + ": " + why;
                    }
                    u.setups.push_back(std::move(s));
                });
            });
        });
        if (!bad.empty()) errors->push_back(bad);
        else out.push_back(std::move(u));
    }
    return out;
}

const std::vector<ClockUnit>& clock_units() {
    static const std::vector<ClockUnit> all = [] {
        std::vector<ClockUnit> out;
        std::vector<std::string> errors;
        for (const char* const text : {kXilinx, kLattice, kStm32, kOthers})
            for (ClockUnit& u : clock_units_read(text, &errors)) out.push_back(std::move(u));
        return out;
    }();
    return all;
}

bool clock_ask_read(std::string_view text, const ClockUnit& unit, ClockAsk* out, std::string* why) {
    const auto known = [&](const std::string& name) {
        for (const ClockSetup& s : unit.setups)
            for (const ClockOutput& o : s.outputs)
                if (name == lower(o.name) || name == lower(o.name) + "_then" || (!o.what.empty() && name == lower(o.what))) return true;
        return name == "d" || name == "m" || name == "post";
    };
    const auto read = [](const std::string& w, double* v) {  // (MHz, where no unit is said)
        if (!timing_number(w, v) || !(*v > 0)) return false;
        if (w.find_first_not_of("0123456789._e+-") == std::string::npos) *v *= 1e6;
        return true;
    };
    bool first = true;
    for (size_t i = 0; i < text.size();) {
        const size_t at = text.find_first_not_of(" \t,;", i);
        if (at == std::string_view::npos) break;
        size_t end = text.find_first_of(" \t,;", at);
        if (end == std::string_view::npos) end = text.size();
        i = end;
        std::string w(text.substr(at, end - at));
        if (const size_t arrow = w.find("->"); arrow != std::string::npos) {  // ("100->25")
            i = at + arrow + 2;
            w.resize(arrow);
            if (w.empty()) continue;
        }
        if (w == "to" || w == "from") continue;
        const std::string small = lower(w);
        if (small == "mhz" || small == "khz" || small == "hz") {  // ("100 MHz")
            const double by = small == "mhz" ? 1 : small == "khz" ? 1e-3 : 1e-6;
            if (!out->outs.empty()) out->outs.back() *= by;
            else out->in *= by;
            continue;
        }
        if (const size_t eq = w.find('='); eq != std::string::npos) {
            std::string name = small.substr(0, eq);
            const std::string value = w.substr(eq + 1);
            if (name == "grade") {
                for (const ClockSetup& s : unit.setups)
                    if (lower(s.grade) == lower(value) || lower(s.grade) == "-" + lower(value)) out->grade = s.grade;
                if (out->grade.empty()) return *why = unit.name + " has no grade " + value, false;
                continue;
            }
            const auto source = std::ranges::find_if(unit.setups, [&](const ClockSetup& s) { return !s.source.empty() && lower(s.source) == name; });
            if (source != unit.setups.end()) {  // ("HSE=25 168")
                if (!read(value, &out->in)) return *why = "\"" + w + "\" is not a clock: " + source->source + "=8MHz", false;
                out->source = source->source, first = false;
                continue;
            }
            if (!known(name)) return *why = "\"" + w.substr(0, eq) + "\" is none of its settings or outputs", false;
            double v = 0;
            if (!timing_number(value, &v) || !(v > 0)) return *why = "\"" + w + "\" is not a number", false;
            const bool plain = value.find_first_not_of("0123456789.") == std::string::npos;  // (a divider; with a unit, a frequency)
            (plain ? out->fixed : out->named).emplace_back(name, v);
            continue;
        }
        if (first) {
            first = false;
            for (const ClockSetup& s : unit.setups)
                if (!s.source.empty() && lower(s.source) == small) out->source = s.source;
            if (!out->source.empty()) continue;
            if (!read(w, &out->in)) return *why = "\"" + w + "\" is not a clock: 8MHz, or 100 -> 25, 148.5", false;
            continue;
        }
        double v = 0;
        if (w != "-" && !read(w, &v)) return *why = "\"" + w + "\" is not a frequency", false;
        out->outs.push_back(v);
    }
    if (first) return *why = "Say the clock in, then those wanted out: 100 -> 25, 148.5", false;
    if (out->fixed.empty() && out->named.empty() && std::ranges::all_of(out->outs, [](double v) { return v == 0; })) return *why = "Say a frequency wanted out after the clock in: 100 -> 25, 148.5", false;
    return true;
}

ClockAnswer clock_solve(const ClockUnit& unit, const ClockAsk& ask) {
    ClockAnswer a;
    std::string first_why;
    const std::string source = !ask.source.empty() ? ask.source : unit.setups.empty() ? std::string() : unit.setups.front().source;
    const std::string grade = !ask.grade.empty() ? ask.grade : unit.setups.empty() ? std::string() : unit.setups.front().grade;
    for (const ClockSetup& s : unit.setups) {
        if (s.source != source || s.grade != grade) continue;
        std::string why;
        Search search{s, ask, ask.in ? ask.in : s.hz, {}, false, &a.ways};
        const auto asked = [&](const ClockOutput& o, const std::vector<std::pair<std::string, double>>& of, const char* after = "") -> const double* {
            for (const auto& [name, v] : of)
                if (name == lower(o.name) + after || (!o.what.empty() && name == lower(o.what) + after)) return &v;
            return nullptr;
        };
        size_t placed = 0, named = 0, said = 0;
        for (size_t i = 0; i < s.outputs.size(); ++i) {
            const ClockOutput& o = s.outputs[i];
            Wanted w;
            w.output = i;
            if (i < ask.outs.size()) w.hz = ask.outs[i], ++placed;
            if (const double* const v = asked(o, ask.named)) w.hz = *v, ++named;
            w.div = asked(o, ask.fixed), w.then = asked(o, ask.fixed, "_then");
            said += (w.div != nullptr) + (w.then != nullptr);
            if (!w.hz && !w.div) continue;
            if (w.div && *w.div < 1e-9) continue;
            if (!o.from.empty()) {
                const auto over = std::ranges::find_if(search.want, [&](const Wanted& x) { return s.outputs[x.output].name == o.from; });
                if (over == search.want.end()) {
                    why = o.name + " is made from " + o.from + ": ask for that too";
                    break;
                }
                w.from = static_cast<int>(over - search.want.begin());
            }
            search.want.push_back(w);
        }
        for (const auto& [name, v] : ask.fixed) said += name == "d" || name == "m" || name == "post" ? 1 : 0;
        if (why.empty() && placed < ask.outs.size()) why = "it has " + std::to_string(s.outputs.size()) + (s.outputs.size() == 1 ? " output" : " outputs");
        if (why.empty() && (named < ask.named.size() || said < ask.fixed.size())) why = "it has no such output" + (s.mode.empty() ? std::string() : " (" + s.mode + ")");
        if (why.empty() && !s.in.has(search.in) && !(fixed_of(ask, "d") && fixed_of(ask, "m"))) why = "the clock in must be " + clock_mhz(s.in.from) + " to " + clock_mhz(s.in.to) + " MHz";
        if (why.empty() && !(fixed_of(ask, "d") && fixed_of(ask, "m")))
            for (const Wanted& w : search.want)
                if (const ClockOutput& o = s.outputs[w.output]; w.hz && !o.hz.has(w.hz)) {
                    why = o.name + " can be " + clock_mhz(o.hz.from) + " to " + clock_mhz(o.hz.to) + " MHz";
                    break;
                }
        if (why.empty()) search.run(&why);
        if (!why.empty() && first_why.empty()) first_why = why;
    }
    for (ClockWay& w : a.ways) finish(&w);
    if (a.ways.empty()) a.why = first_why.empty() ? "nothing fits" : first_why;
    return a;
}

std::string clock_code(const ClockWay& w, const std::string& name) {
    const ClockSetup& s = *w.setup;
    if (!s.code) return {};
    const Names names = names_of(w);
    std::string about = (s.code->verilog ? name + ": " : "") + clock_mhz(w.in) + " MHz in; out";
    for (size_t i = 0; i < w.outs.size(); ++i) {
        const ClockMade& o = w.outs[i];
        about += (i ? ", " : " ") + clock_mhz(o.hz) + " MHz" + (o.want && std::fabs(o.hz - o.want) > 0.5 ? " (" + clock_mhz(o.want) + " asked)" : "");
    }
    const auto word = [&](const std::string& n) -> std::string {
        if (n == "name") return name;
        if (n == "about") return about + ".";
        for (const auto& [k, v] : s.words)
            if (k == n) return v;
        return "?" + n;
    };
    const auto used = [&](std::string_view tag) {
        if (tag == s.source || tag == s.mode) return true;
        return std::ranges::any_of(w.outs, [&](const ClockMade& o) { return s.outputs[o.output].name == tag; });
    };
    std::string out;
    for (const std::string& line : s.code->lines) {
        std::string_view l = line;
        if (l.starts_with('?') || l.starts_with('!')) {
            const size_t colon = l.find(':');
            if (colon == std::string_view::npos || used(l.substr(1, colon - 1)) != (l[0] == '?')) continue;
            l.remove_prefix(colon + 1);
        }
        for (size_t i = 0; i < l.size();) {
            const size_t at = l.find("${", i), end = at == std::string_view::npos ? at : l.find('}', at);
            if (end == std::string_view::npos) {
                out += l.substr(i);
                break;
            }
            out += l.substr(i, at - i);
            const std::string_view in = l.substr(at + 2, end - at - 2);
            i = end + 1;
            if (in.starts_with('@')) {
                out += word(std::string(in.substr(1)));
                continue;
            }
            const size_t colon = in.rfind(':');
            double v = 0;
            std::string why;
            if (names.eval(in.substr(0, colon), &v, &why)) out += formatted(v, colon == std::string_view::npos ? std::string_view() : in.substr(colon + 1));
            else out += "?" + std::string(in);
        }
        out += '\n';
    }
    return out;
}

std::string clock_instance(const ClockWay& w, const std::string& name, const std::string& ind, const std::string& clk) {
    std::vector<std::string> wires;
    for (const ClockMade& o : w.outs) {
        std::string n = "clk_" + number(o.hz / 1e6, 4) + "mhz";
        std::ranges::replace(n, '.', '_');
        const std::string base = n;
        for (int k = 2; std::ranges::contains(wires, n); ++k) n = base + "_" + std::to_string(k);
        wires.push_back(n);
    }
    std::string text;
    for (const std::string& n : wires) text += ind + "wire " + n + ";\n";
    text += ind + "wire " + name + "_locked;\n" + ind + name + " u_" + name + " (\n" + ind + "    .clk_in (" + clk + "),\n" + ind + "    .reset  (1'b0),\n";
    for (size_t i = 0; i < wires.size(); ++i) text += ind + "    .clk_out" + std::to_string(w.setup->outputs[w.outs[i].output].port) + "(" + wires[i] + "),\n";
    return text + ind + "    .locked (" + name + "_locked)\n" + ind + ");\n";
}

std::vector<TimingLine> clock_page(const ClockUnit& u, const ClockAnswer& a, size_t chosen) {
    std::vector<TimingLine> out;
    const auto put = [&](std::string text, u8 style = 0, int way = -1) { out.push_back({std::move(text), style, way, false}); };
    const auto cell = [](std::string s, size_t n) {
        while (static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (c & 0xC0) != 0x80; })) < n) s += ' ';
        return s + "  ";
    };
    const auto off = [](double e) {
        char b[48];
        std::snprintf(b, sizeof b, std::fabs(e) < 0.00095 ? "%+.1f ppm" : "%+.3f %%", std::fabs(e) < 0.00095 ? e * 1e6 : e * 100);
        return std::fabs(e) < 5e-8 ? std::string("exact") : std::string(b);
    };
    const ClockWay* const first = a.ways.empty() ? nullptr : &a.ways.front();
    std::string head = u.name;
    if (first) {
        head += "  \xC2\xB7 " + clock_mhz(first->in) + " MHz in (" + (first->setup->source.empty() ? u.clock : first->setup->source) + ")";
        if (!first->setup->grade.empty()) head += "  \xC2\xB7 grade " + first->setup->grade;
    }
    put(head, 3);
    put("Enter a row's settings    r other clocks    o another PLL    w write it    y copy it", 4);
    put("");
    if (!first) {
        put("! " + a.why, 3);
        return out;
    }
    const bool post = std::ranges::any_of(a.ways, [](const ClockWay& w) { return w.setup->post.size() > 1; });
    const bool modes = std::ranges::any_of(a.ways, [](const ClockWay& w) { return !w.setup->mode.empty(); });
    // Its columns, each as wide as what is in it.
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> titles;
    for (const ClockWay& w : a.ways) {
        std::vector<std::string> r;
        const bool top = rows.empty();
        const auto col = [&](std::string title, std::string text) {
            if (top) titles.push_back(std::move(title));
            r.push_back(std::move(text));
        };
        for (const ClockMade& o : w.outs) {
            const ClockOutput& x = w.setup->outputs[o.output];
            col((x.what.empty() ? x.name : x.what) + ", MHz", clock_mhz(o.hz));
            col("Off", o.want ? off(o.error()) : "");
        }
        col("VCO", clock_mhz(w.vco)), col("d", number(w.d)), col("m", number(w.m, 4));
        if (post) col("post", number(w.post));
        for (const ClockMade& o : w.outs) {
            const std::string& name = w.setup->outputs[o.output].name;
            const std::string& title = top ? name : titles[r.size()];  // (another mode may give the same clock from another output)
            const std::string text = (name == title ? "" : name + " ") + number(o.div, 4) + (o.then != 1 ? " and " + number(o.then) : "");
            col(name, text);
        }
        if (modes) col("Mode", w.setup->mode);
        rows.push_back(std::move(r));
    }
    std::vector<size_t> wide;
    for (const std::string& t : titles) wide.push_back(t.size());
    for (const auto& r : rows)
        for (size_t c = 0; c < std::min(r.size(), wide.size()); ++c) wide[c] = std::max(wide[c], r[c].size());
    std::string line = "  ";
    for (size_t c = 0; c < titles.size(); ++c) line += cell(titles[c], wide[c]);
    put(line, 4);
    for (size_t i = 0; i < rows.size(); ++i) {
        line = i == chosen ? "\xE2\x96\xB8 " : "  ";
        for (size_t c = 0; c < std::min(rows[i].size(), wide.size()); ++c) line += cell(rows[i][c], wide[c]);
        put(line + (a.ways[i].wrong.empty() ? "" : "!"), 0, static_cast<int>(i));
    }
    put("");
    const ClockWay& w = a.ways[std::min(chosen, a.ways.size() - 1)];
    for (const std::string& x : w.wrong) put("  ! " + x, 3);
    if (!w.wrong.empty()) put("");
    size_t name_wide = 3;
    for (const auto& [name, v] : w.set) name_wide = std::max(name_wide, name.size());
    for (const auto& [name, v] : w.set) put("  " + cell(name, name_wide) + v);
    bool any = false;
    for (const ClockWay::Bus& b : w.buses)
        if (b.hz) {
            if (!any) put("");
            any = true;
            put("  " + cell(b.name, name_wide) + clock_mhz(b.hz) + " MHz" + (b.div != 1 ? "  (/" + number(b.div) + ")" : ""));
        }
    put("");
    if (!u.note.empty()) put(u.note, 4), put("");
    const std::string code = clock_code(w, w.setup->file);
    for (size_t i = 0; i < code.size();) {
        const size_t end = std::min(code.find('\n', i), code.size());
        put(code.substr(i, end - i));
        i = end + 1;
    }
    return out;
}

}  // namespace blit
