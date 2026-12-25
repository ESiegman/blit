// A model of queues shown (queuemodel.hpp): a flowchart of its sources and
// stages with what each does, the stage that limits it in amber, a queue
// that is full or grows in red; the numbers as tables, each saying whether a
// formula or the simulation gave it; and those of a run beside them.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "diagramsay.hpp"
#include "queuemeasure.hpp"
#include "queuemodel.hpp"

namespace blit {

namespace {

constexpr double kFullToSay = 0.1;  // (a queue full more than this is marked)

std::string percent(double part) {
    const double p = part * 100;
    char b[32];
    if (p > 0 && p < 0.1) return "<0.1%";
    std::snprintf(b, sizeof b, p < 10 && p != std::floor(p) ? "%.1f%%" : "%.0f%%", p);
    return b;
}

// A table's cell.
std::string cell(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '\\' || c == '*' || c == '`' || c == '[') out += '\\';
        out += c == '\n' ? ' ' : c;
    }
    return out;
}

std::string shown_name(const QueueNode& q) { return q.label.empty() ? q.name : q.label; }

const char* source_kind(const QueueNode& q) { return q.cv == 0 ? "evenly" : q.cv == 1 ? "at random" : "varied"; }

// Its queue, in a few words.
std::string queue_words(const QueueNode& q, const QueueNumbers& v) {
    if (v.grows > 0) return "queue grows without end";
    if (q.source) return queue_number(v.waiting) + " held back";
    if (q.buffer == 0) return "no buffer" + (v.full > 0.0005 ? ", full " + percent(v.full) : std::string());
    std::string s = "queue " + queue_number(v.waiting);
    if (q.buffer > 0) s += " of " + std::to_string(q.buffer) + (v.full > 0.0005 ? ", full " + percent(v.full) : std::string());
    return s;
}

std::string serves(const QueueModel& m, const QueueNode& q) {
    auto time = [&](double t) { return m.cycle > 0 ? queue_number(t / m.cycle) + (t == m.cycle ? " cycle" : " cycles") : queue_time(t); };
    std::string s = (q.servers > 1 ? std::to_string(q.servers) + " \xC3\x97 " : std::string()) + time(q.time);
    if (q.delay > 0) s += " + " + time(q.delay);
    return s;
}

double off_by(double run, double model) { return model > 0 ? run / model - 1 : 0; }

std::string off_words(double off) {
    if (std::abs(off) < 0.005) return "the same";
    if (off >= 9.995) return queue_number(off + 1) + " times it";
    return (off > 0 ? "+" : "\xE2\x88\x92") + percent(std::abs(off));
}

struct Compared {
    std::string what, model, run;
    double off = 0;
    bool follows = false;  // (from the others: a rate times a time)
};

// What both say of a node.
std::vector<Compared> compared(const QueueModel& m, const QueueNode& q, const QueueNumbers& v, const QueueMeasuredNode& r) {
    std::vector<Compared> out;
    const bool grows = v.grows > 0;
    if (r.out >= 0) out.push_back({"goes on", queue_rate(v.out, m.cycle), queue_rate(r.out, m.cycle), off_by(r.out, v.out)});
    if (r.stay >= 0 && !q.source) out.push_back({"time in it", grows ? "longer and longer" : queue_time(v.stay), queue_time(r.stay), grows ? 0 : off_by(r.stay, v.stay)});
    if (r.inside >= 0 && !q.source) out.push_back({"in it", grows ? "more and more" : queue_number(v.inside), queue_number(r.inside), grows ? 0 : off_by(r.inside, v.inside), true});
    if (r.serve >= 0 && !q.source) out.push_back({"time served", queue_time(q.time), queue_time(r.serve), off_by(r.serve, q.time)});
    if (r.serving >= 0 && !q.source) out.push_back({"being served", queue_number(v.busy * q.servers), queue_number(r.serving), off_by(r.serving, v.busy * q.servers), true});
    if (r.full >= 0 && !q.source && !q.drops) out.push_back({"held at its door", percent(v.door), percent(r.full), 0});
    if (r.blocked >= 0 && !q.source) out.push_back({"held back", percent(v.blocked), percent(r.blocked), 0});
    return out;
}

// The flowchart. `lines`: the text's line each of its statements is from.
std::string chart(const QueueModel& m, const QueueAnswer& a, const QueueMeasured* run, const std::string& title, std::vector<u32>* lines) {
    std::string s;
    auto add = [&](const std::string& l, u32 line) { s += l + "\n", lines->push_back(line); };
    if (!title.empty()) s = "---\ntitle: " + title + "\n---\n";  // (not counted among a flowchart's lines)
    add("flowchart LR", 1);
    add("    classDef bad stroke:#e5484d,stroke-width:2px", 1);
    add("    classDef limit stroke:#d29922,stroke-width:2px", 1);
    for (size_t k = 0; k < m.nodes.size(); ++k) {
        const QueueNode& q = m.nodes[k];
        const QueueNumbers& v = a.nodes[k];
        std::string words = "**" + say_bare(shown_name(q)) + "**";
        auto more = [&](const std::string& l) { words += "<br>" + say_bare(l); };
        if (q.source) {
            more(q.max ? "always one more" : queue_rate(q.burst / q.time, m.cycle) + " " + source_kind(q) + (q.burst > 1 ? ", " + std::to_string(q.burst) + " at once" : ""));
            if (!q.max && (v.grows > 0 || v.waiting >= 0.05)) more(queue_words(q, v));
        } else {
            more(serves(m, q) + ", " + percent(v.busy) + " busy");
            if (v.blocked > 0.0005) more("held back " + percent(v.blocked));
            more(queue_words(q, v));
            if (v.lost > 0) more("loses " + percent(v.in > 0 ? v.lost / v.in : 0));
            if (v.grows <= 0) more(queue_time(v.stay) + " in it");
        }
        if (run && k < run->nodes.size()) {
            const QueueMeasuredNode& r = run->nodes[k];
            std::string l;
            if (r.found()) {
                if (r.out >= 0) l = queue_rate(r.out, m.cycle);
                if (!q.source && r.stay >= 0) l += (l.empty() ? "" : ", ") + queue_time(r.stay) + " in it";
                else if (!q.source && r.serve >= 0) l += (l.empty() ? "" : ", ") + queue_time(r.serve) + " served";
                more("run: " + l);
            }
        }
        const bool bad = v.grows > 0 || (static_cast<int>(k) == a.full && v.full >= kFullToSay);
        add("    n" + std::to_string(k) + (q.source ? "([\"`" : "[\"`") + words + (q.source ? "`\"])" : "`\"]") + (bad ? ":::bad" : static_cast<int>(k) == a.limit ? ":::limit" : ""), q.line);
    }
    bool out = false;
    auto leaves = [&](size_t k, double share, u32 line) {
        out = true;
        add("    n" + std::to_string(k) + " -->|\"" + say_bare(queue_rate(a.nodes[k].out * share, m.cycle)) + "\"| out", line);
    };
    for (size_t k = 0; k < m.nodes.size(); ++k) {
        double gone = 0;
        for (const QueueLink& l : m.links) {
            if (l.from != static_cast<int>(k)) continue;
            gone += l.share;
            if (l.to < 0) leaves(k, l.share, l.line);
            else add("    n" + std::to_string(k) + " -->|\"" + say_bare(queue_rate(a.nodes[k].out * l.share, m.cycle)) + "\"| n" + std::to_string(l.to), l.line);
        }
        if (gone < 1 - 1e-9) leaves(k, 1 - gone, m.nodes[k].line);
    }
    if (out) add("    out([\"`**out**<br>" + say_bare(queue_rate(a.through, m.cycle)) + "`\"])", 1);
    return s;
}

std::string mistakes_of(const QueueModel& m) {
    std::string s;
    for (const QueueMistake& w : m.mistakes) s += (s.empty() ? "" : "\n") + ("line " + std::to_string(w.line)) + ": " + w.text;
    return s;
}

}  // namespace

std::string queue_number(double v) {
    char b[40];
    const double a = std::abs(v);
    if (a >= 1e6 || (a > 0 && a < 1e-3)) std::snprintf(b, sizeof b, "%.2g", v);
    else if (a >= 99.95) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, a >= 9.995 ? "%.1f" : a >= 0.0995 || a == 0 ? "%.2f" : "%.3f", v);
    std::string s = b;
    if (s.find('.') != std::string::npos && s.find('e') == std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s;
}

std::string queue_time(double t) {
    static constexpr struct {
        double from, unit;
        const char* name;
    } kUnits[] = {{60, 60, "min"}, {0.9995, 1, "s"}, {0.9995e-3, 1e-3, "ms"}, {0.9995e-6, 1e-6, "\xC2\xB5s"}, {0.9995e-9, 1e-9, "ns"}, {0, 1e-12, "ps"}};
    if (t <= 0) return "0";
    for (const auto& u : kUnits)
        if (t >= u.from) return queue_number(t / u.unit) + " " + u.name;
    return "0";
}

std::string queue_rate(double r, double cycle) {
    if (cycle > 0) return queue_number(r * cycle) + "/cycle";
    if (r > 0 && r < 0.5) return r * 60 < 0.5 ? queue_number(r * 3600) + "/h" : queue_number(r * 60) + "/min";
    if (r >= 0.9995e9) return queue_number(r / 1e9) + "G/s";
    if (r >= 0.9995e6) return queue_number(r / 1e6) + "M/s";
    if (r >= 0.9995e3) return queue_number(r / 1e3) + "k/s";
    return queue_number(r) + "/s";
}

std::string queue_said_in_words(const QueueModel& m, const QueueAnswer& a) {
    if (!a.why.empty()) return a.why;
    std::string s = queue_rate(a.through, m.cycle) + " gets through";
    if (a.lost > 0) s += " and " + percent(a.lost / (a.lost + a.through)) + " is lost";
    if (a.mean < 0) s += ", later and later.";
    else s += ", in " + queue_time(a.mean) + " on average" + (a.p99 > 0 ? " (99 of 100 within " + queue_time(a.p99) + ")." : ".");
    if (a.limit >= 0) {
        const QueueNode& q = m.nodes[static_cast<size_t>(a.limit)];
        s += " " + shown_name(q) + " limits it: " + queue_rate(a.most, m.cycle) + " at most.";
    }
    if (a.full >= 0) {
        const QueueNumbers& v = a.nodes[static_cast<size_t>(a.full)];
        const QueueNode& q = m.nodes[static_cast<size_t>(a.full)];
        const std::string who = (q.source ? "What " + shown_name(q) + " cannot send" : "The queue of " + shown_name(q));
        s += v.grows > 0 ? " " + who + " grows without end" + (v.grows > 1e-3 * a.offered ? ", by " + queue_rate(v.grows, m.cycle) : std::string()) + "." : " " + who + " is full " + percent(v.full) + " of the time.";
    }
    return s;
}

DiagramPage queue_page_wait(const std::string& name) {
    DiagramPage p;
    p.title = "Queues: " + (name.empty() ? std::string("untitled") : name);
    p.heading = name;
    p.diagrams.push_back({"", "", "Working it out\xE2\x80\xA6", ""});
    p.waiting = true;
    return p;
}

DiagramPage queue_page(const std::string& name, const QueueModel& m, const QueueAnswer& a, const std::string& path, const QueueMeasured* run) {
    DiagramPage p = queue_page_wait(name);
    if (!m.title.empty()) p.heading = m.title;
    p.waiting = false;
    p.keys = {{"m", "a measured run"}};
    DiagramPart& part = p.diagrams[0];
    if (!m.mistakes.empty() || !a.why.empty()) {
        part.why = m.mistakes.empty() ? a.why : mistakes_of(m);
        return p;
    }
    part.source = chart(m, a, run, "", &part.lines);
    part.about = queue_said_in_words(m, a);

    auto link = [&](const QueueNode& q) { return path.empty() ? cell(q.name) : "[" + cell(q.name) + "](" + path + "#L" + std::to_string(q.line) + ")"; };
    std::string& d = p.details;
    d = "## The whole\n\n| All of it | |\n|---|---|\n";
    d += "| Gets through | " + queue_rate(a.through, m.cycle) + " |\n";
    if (m.cycle > 0) d += "| Which is | " + queue_rate(a.through) + " |\n";
    if (a.lost > 0) d += "| Lost | " + queue_rate(a.lost, m.cycle) + " (" + percent(a.lost / (a.lost + a.through)) + ") |\n";
    if (a.limit >= 0) d += "| At most | " + queue_rate(a.most, m.cycle) + ", by " + link(m.nodes[static_cast<size_t>(a.limit)]) + " |\n";
    if (a.mean < 0) {
        d += "| Takes | longer and longer |\n";
    } else {
        d += "| Takes, on average | " + queue_time(a.mean) + (a.error > 0 ? " \xC2\xB1 " + queue_time(a.error) : "") + " |\n";
        if (a.p99 > 0) d += "| Half within | " + queue_time(a.p50) + " |\n| 95 of 100 within | " + queue_time(a.p95) + " |\n| 99 of 100 within | " + queue_time(a.p99) + " |\n";
        d += "| In the system | " + queue_number(a.inside) + " |\n";
    }
    d += std::string("| Worked out by | ") + (a.exact ? "formulas (how many are within a time: simulated)" : "simulation, and formulas where the last column names one") + " |\n";

    d += "\n## Each stage\n\n| Stage | Comes | Goes on | Busy | Held back | Waiting | 99% under | Buffer | Full | Lost | Waits | Time in it | By |\n|---|---|---|---|---|---|---|---|---|---|---|---|---|\n";
    for (size_t k = 0; k < m.nodes.size(); ++k) {
        const QueueNode& q = m.nodes[k];
        const QueueNumbers& v = a.nodes[k];
        DiagramNode n;
        n.id = "n" + std::to_string(k), n.file = path, n.line = q.line;
        n.about = q.name + (q.label.empty() ? "" : " \"" + q.label + "\"");
        const bool grows = v.grows > 0;
        if (q.source) {
            n.about += " \xC2\xB7 sends " + queue_rate(v.out, m.cycle) + (q.max ? "" : " \xC2\xB7 " + queue_words(q, v));
        } else {
            n.about += " \xC2\xB7 " + serves(m, q) + " \xC2\xB7 " + queue_rate(v.out, m.cycle) + " \xC2\xB7 " + percent(v.busy) + " busy \xC2\xB7 " + queue_words(q, v) + (grows ? "" : " \xC2\xB7 waits " + queue_time(v.wait)) + " \xC2\xB7 " + (*v.by ? v.by : "simulated");
        }
        if (run && k < run->nodes.size()) {
            const QueueMeasuredNode& r = run->nodes[k];
            std::string said = r.why;
            if (r.found())
                for (const Compared& c : compared(m, q, v, r)) said += (said.empty() ? "" : ", ") + c.what + " " + c.run;
            n.about += " \xC2\xB7 run: " + said;
        }
        p.nodes.push_back(std::move(n));
        const std::string wait = grows ? "longer and longer" : queue_time(v.wait), waiting = grows ? "grows" : q.max ? "" : queue_number(v.waiting);
        d += "| " + link(q) + " | " + (q.source ? "" : queue_rate(v.in, m.cycle)) + " | " + queue_rate(v.out, m.cycle) + " | " + (q.source ? "" : percent(v.busy)) + " | " + (q.source ? "" : percent(v.blocked)) + " | " +
             waiting + " | " + (grows || q.max ? "" : v.most < 0 ? "many" : queue_number(v.most + 1)) + " | " + (q.source ? "" : q.buffer < 0 ? "no end" : std::to_string(q.buffer)) + " | " +
             (q.source || q.buffer < 0 ? "" : percent(v.full)) + " | " + (v.lost > 0 ? percent(v.lost / v.in) : "") + " | " + (q.max ? "" : wait) + " | " + (q.source ? "" : grows ? "longer and longer" : queue_time(v.stay)) + " | " +
             (q.source ? "" : *v.by ? v.by : "simulated") + " |\n";
    }

    if (run) {
        part.about += "\n";
        d += "\n## Beside " + cell(run->name) + "\n\n";
        if (!run->why.empty()) {
            part.about += "Not beside " + run->name + ": " + run->why;
            d += run->why + "\n";
            return p;
        }
        d += "| Stage | | Model | Run | The run is | In the run as |\n|---|---|---|---|---|---|\n";
        double furthest = 0;
        std::string most, missing;
        for (size_t k = 0; k < m.nodes.size() && k < run->nodes.size(); ++k) {
            const QueueNode& q = m.nodes[k];
            const QueueMeasuredNode& r = run->nodes[k];
            if (!r.found()) {
                if (!q.source || !q.in.empty()) missing += (missing.empty() ? "" : "; ") + q.name + ": " + r.why;
                if (!q.source || !q.in.empty()) d += "| " + link(q) + " | " + cell(r.why) + " | | | | |\n";
                continue;
            }
            for (const Compared& c : compared(m, q, a.nodes[k], r)) {
                d += "| " + link(q) + " | " + c.what + " | " + c.model + " | " + c.run + " | " + (c.off != 0 || c.model == c.run ? off_words(c.off) : "") + " | " + cell(r.what) + " |\n";
                if (const double far = std::abs(std::log(std::max(1 + c.off, 1e-6))); far > furthest && !c.follows)
                    furthest = far, most = shown_name(q) + ", " + c.what + ": " + c.run + " in the run, " + c.model + " in the model.";
            }
            if (r.p99 >= 0) d += "| " + link(q) + " | half within, 99 of 100 within | | " + queue_time(r.p50) + ", " + queue_time(r.p99) + " | | " + cell(r.what) + " |\n";
        }
        part.about += "Beside " + run->name + (most.empty() ? ": nothing in it to compare" : furthest < std::log(1.1) ? ": rates and times all within 10% of it" : ": furthest apart is " + most);
        if (!missing.empty()) part.about += "\nNot found in it: " + missing;
    }
    return p;
}

std::vector<DiagramSaid> queue_said(std::string_view source) {
    DiagramSaid d;
    const QueueModel m = queue_read(source);
    if (!m.mistakes.empty()) return d.why = mistakes_of(m), std::vector{std::move(d)};
    const QueueAnswer a = queue_answer_kept(source);
    if (!a.why.empty()) return d.why = a.why, std::vector{std::move(d)};
    d.mermaid = chart(m, a, nullptr, m.title, &d.lines);
    d.left_out.push_back(queue_said_in_words(m, a));
    for (size_t k = 0; k < m.nodes.size(); ++k) d.nodes.push_back({"n" + std::to_string(k), m.nodes[k].name, m.nodes[k].line});
    return {std::move(d)};
}

std::string queue_starter(const std::string& title) {
    return "queues \"" + title + "\"\n"
           "\n"
           "# What comes in, how often (poisson: at random; fixed: evenly).\n"
           "source requests rate 900/s\n"
           "\n"
           "# What each stage does: the time one takes, how many at once, how many can wait.\n"
           "stage parse time 400us\n"
           "stage work time 3ms servers 4 buffer 16 full wait\n"
           "stage reply time 200us fixed\n"
           "\n"
           "requests -> parse -> work -> reply\n";
}

}  // namespace blit
