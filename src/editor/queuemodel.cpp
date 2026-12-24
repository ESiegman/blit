// A system of queues read from its text (queuemodel.hpp), and what formulas
// say of it; what they do not, the simulation does (queuesim.cpp).
#include "queuemodel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <list>
#include <mutex>

#include "strutil.hpp"

namespace blit {

namespace {

struct Word {
    std::string text;
    bool quoted = false;
};

// A statement's words: apart by spaces, "quoted" ones whole, -> a word of
// its own, and nothing after a # that begins one.
std::vector<Word> words_of(std::string_view l) {
    std::vector<Word> out;
    for (size_t i = 0; i < l.size();) {
        const char c = l[i];
        if (c == ' ' || c == '\t' || c == '\r') {
            ++i;
            continue;
        }
        if (c == '#') break;
        if (c == '"') {
            const size_t end = std::min(l.find('"', i + 1), l.size());
            out.push_back({std::string(l.substr(i + 1, end - i - 1)), true});
            i = end + 1;
            continue;
        }
        if (l.substr(i, 2) == "->") {
            out.push_back({"->"});
            i += 2;
            continue;
        }
        size_t j = i;
        while (j < l.size() && l[j] != ' ' && l[j] != '\t' && l[j] != '\r' && l[j] != '"' && l.substr(j, 2) != "->") ++j;
        out.push_back({std::string(l.substr(i, j - i))});
        i = j;
    }
    return out;
}

// A number at the start of s, what is after it left in s.
bool number(std::string_view* s, double* v) {
    size_t n = 0;
    while (n < s->size() && ((*s)[n] >= '0' && (*s)[n] <= '9')) ++n;
    const size_t whole = n;
    if (n < s->size() && (*s)[n] == '.') {
        ++n;
        while (n < s->size() && ((*s)[n] >= '0' && (*s)[n] <= '9')) ++n;
    }
    if (n == 0 || (n == whole + 1 && whole == 0)) return false;
    // (1e6: an exponent, where digits follow)
    if (n < s->size() && ((*s)[n] == 'e' || (*s)[n] == 'E')) {
        size_t e = n + 1;
        if (e < s->size() && ((*s)[e] == '-' || (*s)[e] == '+')) ++e;
        if (e < s->size() && (*s)[e] >= '0' && (*s)[e] <= '9') {
            while (e < s->size() && (*s)[e] >= '0' && (*s)[e] <= '9') ++e;
            n = e;
        }
    }
    *v = std::strtod(std::string(s->substr(0, n)).c_str(), nullptr);
    s->remove_prefix(n);
    return std::isfinite(*v);
}

// A unit of time in seconds (0: it is none; cycles with no clock: -1).
double unit_of(std::string_view u, double cycle) {
    if (u == "ps") return 1e-12;
    if (u == "ns") return 1e-9;
    if (u == "us" || u == "\xC2\xB5s" || u == "\xCE\xBCs") return 1e-6;
    if (u == "ms") return 1e-3;
    if (u == "s" || u == "sec" || u == "second" || u == "seconds") return 1;
    if (u == "min" || u == "minute" || u == "minutes") return 60;
    if (u == "h" || u == "hour" || u == "hours") return 3600;
    if (u == "cycle" || u == "cycles" || u == "cy" || u == "clk") return cycle > 0 ? cycle : -1;
    return 0;
}

double thousands(char c) { return c == 'k' || c == 'K' ? 1e3 : c == 'M' ? 1e6 : c == 'G' ? 1e9 : 0; }

struct Reader {
    QueueModel m;
    u32 line = 0;
    std::vector<Word> w;
    size_t at = 0;
    struct Named {
        std::string from, to;
        double share;
        u32 line;
    };
    std::vector<Named> named;

    void wrong(std::string text) { m.mistakes.push_back({line, std::move(text)}); }
    const Word* next() const { return at < w.size() ? &w[at] : nullptr; }

    // "400ns", "400 ns", "40 cycles".
    bool time(const std::string& of, double* out) {
        const Word* x = next();
        std::string_view s = x ? std::string_view(x->text) : std::string_view();
        double v = 0;
        if (!x || x->quoted || !number(&s, &v)) return wrong(of + " needs a time: 400ns, 2ms, 3 cycles"), false;
        ++at;
        std::string unit(s);
        if (unit.empty() && next() && !next()->quoted && unit_of(next()->text, m.cycle) != 0) unit = w[at++].text;
        if (unit.empty() && v == 0) return *out = 0, true;
        const double u = unit_of(unit, m.cycle);
        if (u < 0) return wrong("cycles need a clock, said before them: clock 100MHz"), false;
        if (u == 0) return wrong(unit.empty() ? of + " needs a unit: " + x->text + "ns, " + x->text + "ms, " + x->text + " cycles" : "\"" + unit + "\" is no unit of time (ps ns us ms s min h, cycles)"), false;
        *out = v * u;
        return true;
    }

    // "1.2M/s", "500 /s", "0.5/cycle", "3/min": as the time between two.
    bool rate(double* out) {
        const Word* x = next();
        std::string s = x && !x->quoted ? x->text : std::string();
        double v = 0;
        std::string_view rest = s;
        if (!number(&rest, &v)) return wrong("rate needs one: 1.2M/s, 500/s, 0.5/cycle"), false;
        ++at;
        if (rest.find('/') == std::string_view::npos && next() && !next()->quoted && next()->text.find('/') != std::string::npos) s = std::string(rest) + w[at++].text, rest = s;
        double by = 1;
        if (!rest.empty() && thousands(rest[0]) > 0) by = thousands(rest[0]), rest.remove_prefix(1);
        if (rest.empty() || rest[0] != '/') return wrong("a rate is so many in a time: 1.2M/s, 500/s, 0.5/cycle"), false;
        rest.remove_prefix(1);
        const double u = unit_of(rest, m.cycle);
        if (u < 0) return wrong("cycles need a clock, said before them: clock 100MHz"), false;
        if (u == 0) return wrong("\"" + std::string(rest) + "\" is no unit of time (ps ns us ms s min h, cycle)"), false;
        if (!(v > 0)) return wrong("a rate is more than 0"), false;
        *out = u / (v * by);
        return true;
    }

    bool whole(const std::string& of, u64 least, u64 most, u64* out) {
        const Word* x = next();
        std::string_view s = x && !x->quoted ? std::string_view(x->text) : std::string_view();
        double v = 0;
        const bool is = number(&s, &v);
        if (is && s.size() == 1 && thousands(s[0]) > 0) v *= thousands(s[0]), s.remove_prefix(1);
        if (!is || !s.empty() || v != std::floor(v) || v < static_cast<double>(least) || v > static_cast<double>(most))
            return wrong(of + " needs a whole number, " + std::to_string(least) + " to " + std::to_string(most)), false;
        ++at;
        *out = static_cast<u64>(v);
        return true;
    }

    void clock() {
        const Word* x = next();
        std::string s = x ? x->text : std::string();
        std::string_view rest = s;
        double v = 0;
        if (!x || !number(&rest, &v) || !(v > 0)) return wrong("clock needs a rate or a period: clock 100MHz, clock 10ns");
        ++at;
        std::string unit(rest);
        if (unit.empty() && next()) unit = w[at++].text;
        const std::string low = str_lower(unit);
        if (low == "hz") m.cycle = 1 / v;
        else if (low == "khz") m.cycle = 1e-3 / v;
        else if (low == "mhz") m.cycle = 1e-6 / v;
        else if (low == "ghz") m.cycle = 1e-9 / v;
        else if (const double u = unit_of(unit, 0); u > 0) m.cycle = v * u;
        else return wrong("clock needs a rate or a period: clock 100MHz, clock 10ns");
        rest_of();
    }

    void rest_of() {
        if (const Word* x = next()) wrong("\"" + x->text + "\" is not understood here");
    }

    void node(bool source) {
        QueueNode n;
        n.source = source, n.line = line;
        const std::string kind = source ? "source" : "stage";
        const Word* x = next();
        if (!x || x->text == "->" || x->text.empty()) return wrong(kind + " needs a name: " + (source ? "source nic rate 1M/s" : "stage parse time 400ns"));
        n.name = x->text, ++at;
        if (n.name == "out") return wrong("out is where they leave: another name");
        if (m.find(n.name) >= 0) return wrong("there is a " + n.name + " already, at line " + std::to_string(m.nodes[static_cast<size_t>(m.find(n.name))].line));
        if (next() && next()->quoted) n.label = w[at++].text;
        // (One with a mistake is there all the same: the lines that name it are right.)
        rest(n, source, kind);
        m.nodes.push_back(std::move(n));
    }

    void rest(QueueNode& n, bool source, const std::string& kind) {
        bool timed = false, dropped = false, by_rate = false;
        while (const Word* p = next()) {
            const std::string is = p->quoted ? "\"" + p->text + "\"" : p->text;
            ++at;
            u64 v = 0;
            if (is == "rate" && source && next() && next()->text == "max") {
                n.max = timed = true, n.cv = 0, ++at;
            } else if (is == "rate") {
                if (!rate(&n.time)) return;
                timed = by_rate = true;
            } else if (is == (source ? "every" : "time")) {
                if (!time(is, &n.time)) return;
                if (!(n.time > 0)) return wrong(is + " is more than 0");
                timed = true, by_rate = false;
            } else if (is == "exp" || is == "exponential" || is == "poisson" || is == "random") {
                n.cv = 1;
            } else if (is == "fixed" || is == "constant") {
                n.cv = 0;
            } else if (is == "cv") {
                std::string_view s = next() ? std::string_view(next()->text) : std::string_view();
                if (!number(&s, &n.cv) || !s.empty() || n.cv > 20) return wrong("cv needs a number, 0 to 20: the deviation over the mean");
                ++at;
            } else if (is == "burst" && source) {
                if (!whole(is, 1, 100000, &v)) return;
                n.burst = static_cast<u32>(v);
            } else if (is == "servers" && !source) {
                if (!whole(is, 1, 10000, &v)) return;
                n.servers = static_cast<u32>(v);
            } else if (is == "buffer" && !source) {
                if (next() && next()->text == "unlimited") {
                    n.buffer = -1, ++at;
                } else {
                    if (!whole(is, 0, 1000000, &v)) return;
                    n.buffer = static_cast<i64>(v);
                }
            } else if (is == "full" && !source) {
                const std::string how = next() ? next()->text : std::string();
                if (how != "wait" && how != "drop") return wrong("full wait (what sends to it is held back) or full drop (what comes is lost)");
                n.drops = how == "drop", dropped = n.drops, ++at;
            } else if (is == "delay" && !source) {
                if (!time(is, &n.delay)) return;
            } else if (is == "measured") {
                if (!next()) return wrong("measured needs what the run calls it");
                n.in = w[at++].text;
                if (next() && (next()->quoted || next()->text.find('.') != std::string::npos)) n.out = w[at++].text;
            } else {
                return wrong("\"" + is + "\" is not something a " + kind + " has (" + (source ? "rate every fixed cv burst measured" : "time rate fixed cv servers buffer full delay measured") + ")");
            }
        }
        if (!timed) return wrong(n.name + " needs " + (source ? "a rate: rate 1M/s, every 800ns, rate max" : "a time: time 400ns, or rate 2M/s"));
        if (n.max && n.burst > 1) return wrong("rate max is always one more: no burst");
        if (dropped && n.buffer < 0) return wrong(n.name + " is never full: give it a buffer");
        if (by_rate) n.time *= n.burst;  // (so many a second, whatever they come in)
    }

    void links() {
        // NAME [N%] -> NAME [N%] -> ...
        std::string from;
        for (at = 0; at < w.size();) {
            const std::string name = w[at].text;
            if (name == "->") return wrong("an arrow is between two names: parse -> route");
            ++at;
            double share = -1;
            if (next() && !next()->quoted && next()->text != "->") {
                std::string_view s = next()->text;
                if (!number(&s, &share) || s != "%" || share > 100) return wrong("\"" + next()->text + "\" is not understood here: parse -> route 80%");
                share /= 100;
                ++at;
            }
            if (from.empty() && share >= 0) return wrong("the share goes after the arrow: parse -> route 80%");
            if (!from.empty()) named.push_back({from, name, share, line});
            from = name;
            if (at == w.size()) break;
            if (w[at].text != "->") return wrong("\"" + w[at].text + "\" is not understood here");
            if (++at == w.size()) return wrong("an arrow goes to a name, or to out");
        }
        if (named.empty() || named.back().line != line) wrong("\"" + w[0].text + "\" is no statement (queues clock source stage, or parse -> route)");
    }

    void done() {
        for (const Named& n : named) {
            line = n.line;
            QueueLink l;
            l.line = n.line, l.share = n.share, l.said = n.share >= 0;
            l.from = m.find(n.from), l.to = n.to == "out" ? -1 : m.find(n.to);
            if (l.from < 0) {
                wrong(n.from == "out" ? "nothing comes from out" : "there is no " + n.from);
                continue;
            }
            if (l.to < 0 && n.to != "out") {
                wrong("there is no " + n.to);
                continue;
            }
            if (l.to >= 0 && m.nodes[static_cast<size_t>(l.to)].source) {
                wrong(n.to + " is a source: nothing goes to it");
                continue;
            }
            if (std::ranges::any_of(m.links, [&](const QueueLink& o) { return o.from == l.from && o.to == l.to; })) {
                wrong(n.from + " -> " + n.to + " is there twice");
                continue;
            }
            m.links.push_back(l);
        }
        // What each way out of a node takes: as said, the rest shared by those
        // not said, or leaving.
        for (size_t k = 0; k < m.nodes.size(); ++k) {
            double said = 0;
            size_t open = 0;
            u32 at_line = m.nodes[k].line;
            for (const QueueLink& l : m.links)
                if (l.from == static_cast<int>(k)) {
                    if (l.said) said += l.share;
                    else ++open;
                    at_line = l.line;
                }
            line = at_line;
            if (said > 1 + 1e-9) wrong("more than 100% goes on from " + m.nodes[k].name);
            const double rest = std::max(0.0, 1 - said);
            for (QueueLink& l : m.links)
                if (l.from == static_cast<int>(k) && !l.said) l.share = rest / static_cast<double>(open);
            if (m.nodes[k].source && open == 0 && said < 1 - 1e-9) {
                if (said == 0) wrong(m.nodes[k].name + " goes nowhere: " + m.nodes[k].name + " -> a stage");
                else wrong("only part of " + m.nodes[k].name + " goes anywhere");
            }
        }
        // What comes to a stage must be able to leave.
        std::vector<double> stays(m.nodes.size());
        for (const QueueLink& l : m.links)
            if (l.to >= 0) stays[static_cast<size_t>(l.from)] += l.share;
        std::vector<u8> leaves(m.nodes.size());
        for (size_t k = 0; k < m.nodes.size(); ++k) leaves[k] = stays[k] < 1 - 1e-9;
        for (bool again = true; again;) {
            again = false;
            for (const QueueLink& l : m.links)
                if (l.to >= 0 && l.share > 0 && leaves[static_cast<size_t>(l.to)] && !leaves[static_cast<size_t>(l.from)]) leaves[static_cast<size_t>(l.from)] = 1, again = true;
        }
        for (size_t k = 0; k < m.nodes.size(); ++k)
            if (!leaves[k] && !m.nodes[k].source) line = m.nodes[k].line, wrong("what comes to " + m.nodes[k].name + " never leaves: " + m.nodes[k].name + " -> out 10%");
        for (const QueueLink& l : m.links) {
            line = l.line;
            const QueueNode& a = m.nodes[static_cast<size_t>(l.from)];
            if (!a.max || l.to < 0) continue;
            const QueueNode& b = m.nodes[static_cast<size_t>(l.to)];
            if (b.buffer < 0 || b.drops) wrong(a.name + " always has one more: " + b.name + " needs a buffer that holds it back (buffer 4 full wait)");
        }
        for (const QueueNode& n : m.nodes)
            if (n.source && n.max && std::ranges::any_of(m.links, [&](const QueueLink& l) { return l.from == m.find(n.name) && l.to < 0; })) line = n.line, wrong(n.name + " always has one more: it cannot go straight out");
        if (m.nodes.empty()) line = 1, wrong("no stages: source in rate 1M/s, stage work time 800ns, in -> work");
        else if (std::ranges::none_of(m.nodes, [](const QueueNode& n) { return n.source; })) line = m.nodes[0].line, wrong("nothing comes in: source in rate 1M/s");
        std::ranges::stable_sort(m.mistakes, {}, &QueueMistake::line);
    }
};

}  // namespace

int QueueModel::find(std::string_view name) const {
    for (size_t k = 0; k < nodes.size(); ++k)
        if (nodes[k].name == name) return static_cast<int>(k);
    return -1;
}

bool queue_file(std::string_view path) { return str_lower(path).ends_with(".queues"); }

QueueModel queue_read(std::string_view text) {
    Reader r;
    for (const std::string_view l : str_split(text, '\n')) {
        ++r.line;
        r.w = words_of(l), r.at = 0;
        if (r.w.empty()) continue;
        // (a stage may be called "source": what has an arrow after it is a name)
        const std::string first = r.w.size() > 1 && r.w[1].text == "->" ? std::string() : r.w[0].text;
        if (first == "queues" && !r.w[0].quoted) {
            if (r.w.size() > 1) r.m.title = r.w[1].text;
        } else if (first == "clock") {
            r.at = 1, r.clock();
        } else if (first == "source" || first == "stage") {
            r.at = 1, r.node(first == "source");
        } else {
            r.links();
        }
    }
    r.done();
    return std::move(r.m);
}

// ---------------------------------------------------------------- formulas

QueueSteady queue_mmck(double rate, double serves, u32 servers, i64 room) {
    QueueSteady out;
    const double a = rate / serves, c = servers;
    if (room < 0) {
        const double rho = a / c;
        if (rho >= 1) return out.steady = false, out;
        // Erlang's B by its recurrence, and C from it.
        double b = 1;
        for (u32 n = 1; n <= servers; ++n) b = a * b / (n + a * b);
        out.waits = b / (1 - rho * (1 - b));
        out.waiting = out.waits * rho / (1 - rho);
        return out;
    }
    // The chance of each number in it, one from the one before, against the
    // first (scaled down as they grow: only their proportions matter).
    double p = 1, sum = 1, queued = 0, waits = servers == 0 ? 1 : 0;
    const i64 k = std::max<i64>(room, servers);
    for (i64 n = 1; n <= k; ++n) {
        p *= a / static_cast<double>(std::min<i64>(n, servers));
        sum += p;
        if (n > servers) queued += p * static_cast<double>(n - servers);
        if (n >= servers && n < k) waits += p;
        if (sum > 1e250) p /= sum, queued /= sum, waits /= sum, sum = 1;
    }
    out.waiting = queued / sum;
    out.refused = p / sum;
    out.waits = waits / sum;
    return out;
}

double queue_mg1(double rate, double time, double cv) {
    const double rho = rate * time;
    return rho * rho * (1 + cv * cv) / (2 * (1 - rho));
}

QueueLoad queue_load(const QueueModel& m) {
    const size_t n = m.nodes.size();
    // How much of each source comes to each node: once a round through
    // every link, until what is still going round is nothing (a loop's
    // share is less than all, or it never ends: then it is let be).
    auto spread = [&](bool of_max) {
        std::vector<double> total(n), now(n);
        for (size_t k = 0; k < n; ++k)
            if (m.nodes[k].source && m.nodes[k].max == of_max) now[k] = of_max ? 1 : m.nodes[k].burst / m.nodes[k].time;
        double first = 0;
        for (const double v : now) first += v;
        for (int round = 0; round < 20000; ++round) {
            std::vector<double> then(n);
            double left = 0;
            for (size_t k = 0; k < n; ++k) total[k] += now[k];
            for (const QueueLink& l : m.links)
                if (l.to >= 0) then[static_cast<size_t>(l.to)] += now[static_cast<size_t>(l.from)] * l.share;
            for (const double v : then) left += v;
            now = std::move(then);
            if (left <= first * 1e-13) break;
        }
        return total;
    };
    const std::vector<double> known = spread(false), more = spread(true);
    auto able = [&](size_t k) { return m.nodes[k].source ? 0 : m.nodes[k].time / m.nodes[k].servers; };
    // The sources that always have one more: each as much as the first stage to be full leaves them.
    double r = 0;
    bool any = false;
    for (size_t k = 0; k < n; ++k)
        if (more[k] > 0 && able(k) > 0) {
            const double room = std::max(0.0, 1 - known[k] * able(k)) / (more[k] * able(k));
            r = any ? std::min(r, room) : room, any = true;
        }
    QueueLoad out;
    for (size_t k = 0; k < n; ++k) {
        out.rate.push_back(known[k] + more[k] * r);
        out.load.push_back(out.rate[k] * able(k));
    }
    return out;
}

QueueAnswer queue_answer(const QueueModel& m, std::stop_token stop) {
    QueueAnswer a;
    if (!m.mistakes.empty()) return a.why = "line " + std::to_string(m.mistakes[0].line) + ": " + m.mistakes[0].text, a;
    const size_t n = m.nodes.size();
    const QueueLoad load = queue_load(m);
    a = queue_simulate(m, 200'000, stop);
    if (!a.why.empty()) return a;

    // What limits it: the stage with the most to do for each that comes.
    for (size_t k = 0; k < n; ++k)
        if (!m.nodes[k].source && load.load[k] > 0 && (a.limit < 0 || load.load[k] > load.load[static_cast<size_t>(a.limit)] * (1 + 1e-9))) a.limit = static_cast<int>(k);
    for (size_t k = 0; k < n; ++k)
        if (m.nodes[k].source) a.offered += load.rate[k];
    if (a.limit >= 0) a.most = a.offered / load.load[static_cast<size_t>(a.limit)];

    // A queue with no end of room that is offered more than its stage can do
    // grows, whatever the simulation had time to see. (Each passes on no
    // more than it can.)
    std::vector<double> comes = load.rate;
    for (int round = 0; round < 10000; ++round) {
        std::vector<double> then(n);
        for (size_t k = 0; k < n; ++k)
            if (m.nodes[k].source) then[k] = load.rate[k];
        for (const QueueLink& l : m.links) {
            const size_t f = static_cast<size_t>(l.from);
            const QueueNode& q = m.nodes[f];
            if (l.to >= 0) then[static_cast<size_t>(l.to)] += l.share * (q.source ? comes[f] : std::min(comes[f], q.servers / q.time));
        }
        double off = 0;
        for (size_t k = 0; k < n; ++k) off += std::abs(then[k] - comes[k]) / (comes[k] + then[k] + 1e-300);
        comes = std::move(then);
        if (off < 1e-12) break;
    }
    const bool random = std::ranges::any_of(m.nodes, [](const QueueNode& q) { return q.cv > 0; });
    // (Where a stage holds back what is sent to it, less may come: then it is as the simulation saw it.)
    const bool holds = std::ranges::any_of(m.nodes, [](const QueueNode& q) { return q.buffer >= 0 && !q.drops; });
    for (size_t k = 0; k < n && !holds; ++k) {
        const QueueNode& q = m.nodes[k];
        const double can = q.servers / q.time;
        if (q.source || q.buffer >= 0) continue;
        a.nodes[k].grows = comes[k] < can * (random ? 1 - 1e-9 : 1 + 1e-9) ? 0 : std::max({comes[k] - can, a.nodes[k].waiting * can * 1e-6, 1e-12 * can});
    }
    a.mean = std::ranges::any_of(a.nodes, [](const QueueNumbers& v) { return v.grows > 0; }) ? -1 : a.seen;
    if (a.mean < 0) a.p50 = a.p95 = a.p99 = a.error = 0;

    // What comes goes through, where nothing is lost or left behind: known
    // better than the simulation counted it.
    if (a.mean >= 0 && a.lost <= 0 && std::ranges::none_of(m.nodes, [](const QueueNode& q) { return q.max; })) {
        for (size_t k = 0; k < n; ++k) a.nodes[k].in = a.nodes[k].out = load.rate[k];
        a.through = a.offered;
    }

    // Where what comes is Poisson: from Poisson sources, and from queues
    // that make it so again (exponential, with no end of room, not
    // overloaded: Burke; and round loops of such, whose means are the same:
    // Jackson). The most nodes for which that holds together.
    std::vector<u8> poisson(n, 1), open(n, 1);
    for (size_t k = 0; k < n; ++k)
        for (const QueueLink& l : m.links)
            if (l.from == static_cast<int>(k) && l.to >= 0 && m.nodes[static_cast<size_t>(l.to)].buffer >= 0 && !m.nodes[static_cast<size_t>(l.to)].drops) open[k] = 0;  // (it can be held back)
    auto passes = [&](size_t k) {
        const QueueNode& q = m.nodes[k];
        if (q.source) return !q.max && q.cv == 1 && q.burst == 1 && open[k] != 0;
        return poisson[k] && open[k] && q.cv == 1 && q.buffer < 0 && load.load[k] < 1;
    };
    for (bool again = true; again;) {
        again = false;
        for (const QueueLink& l : m.links)
            if (l.to >= 0 && poisson[static_cast<size_t>(l.to)] && !passes(static_cast<size_t>(l.from))) poisson[static_cast<size_t>(l.to)] = 0, again = true;
    }
    bool all = true;
    double inside = 0;
    for (size_t k = 0; k < n; ++k) {
        const QueueNode& q = m.nodes[k];
        QueueNumbers& v = a.nodes[k];
        const double rate = load.rate[k];
        if (q.source) {
            if (!passes(k)) {
                all = all && !q.max && open[k];  // (what a source cannot send is a queue too)
                continue;
            }
            v.in = v.out = rate;
            continue;
        }
        const bool plain = q.cv == 1, unlimited = q.buffer < 0;
        if (!poisson[k] || !open[k] || rate <= 0 || (unlimited && load.load[k] >= 1) || (!unlimited && !q.drops)) {
            all = all && rate <= 0;
            continue;
        }
        double waiting = 0, refused = 0, full = 0;
        if (plain) {
            const QueueSteady s = queue_mmck(rate, 1 / q.time, q.servers, unlimited ? -1 : q.servers + q.buffer);
            waiting = s.waiting, refused = full = s.refused;
            v.by = unlimited ? (q.servers == 1 ? "M/M/1" : "M/M/c") : q.buffer == 0 ? "M/M/c/c" : "M/M/c/K";
        } else if (q.servers == 1 && unlimited) {
            waiting = queue_mg1(rate, q.time, q.cv);
            v.by = q.cv == 0 ? "M/D/1" : "M/G/1";
        } else if (q.buffer == 0) {  // (Erlang's B is the same however service times vary)
            refused = full = queue_mmck(rate, 1 / q.time, q.servers, q.servers).refused;
            v.by = "M/G/c/c";
        } else {
            all = false;
            continue;
        }
        v.in = rate, v.lost = rate * refused, v.out = rate - v.lost;
        v.busy = v.out * q.time / q.servers, v.blocked = 0;
        v.waiting = waiting, v.wait = waiting / v.out;
        v.stay = v.wait + q.time + q.delay, v.inside = v.stay * v.out;
        v.full = full, v.grows = 0;
        inside += v.inside;
    }
    if (all) {
        // (Everything known: the whole by Little's law.)
        a.exact = true, a.error = 0, a.inside = inside;
        a.lost = 0;
        for (const QueueNumbers& v : a.nodes) a.lost += v.lost;
        // (What is lost early does not come later: only a loss at the end is
        // known, and only that gets here, the ones after it being simulated.)
        a.through = a.offered - a.lost;
        a.mean = a.through > 0 ? inside / a.through : 0;
    }
    // The queue to look at: one that grows, else the one full most by its own
    // doing (not as it is held up by the next).
    double most = 0;
    for (size_t k = 0; k < n; ++k)
        if (const double g = a.nodes[k].grows; g > most) most = g, a.full = static_cast<int>(k);
    if (a.full < 0)
        for (size_t k = 0; k < n; ++k)
            if (const double f = a.nodes[k].full * (1 - a.nodes[k].blocked); f > std::max(most, 0.001)) most = f, a.full = static_cast<int>(k);
    return a;
}

QueueAnswer queue_answer_kept(std::string_view text, std::stop_token stop) {
    struct Kept {
        std::string text;
        QueueAnswer answer;
    };
    static std::mutex mu;
    static std::list<Kept> kept;  // (the newest first)
    {
        std::lock_guard l(mu);
        for (auto it = kept.begin(); it != kept.end(); ++it)
            if (it->text == text) {
                kept.splice(kept.begin(), kept, it);
                return it->answer;
            }
    }
    QueueAnswer a = queue_answer(queue_read(text), stop);
    if (stop.stop_requested()) return a;
    std::lock_guard l(mu);
    kept.push_front({std::string(text), a});
    if (kept.size() > 32) kept.pop_back();
    return a;
}

}  // namespace blit
