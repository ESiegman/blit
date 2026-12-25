#include "statemachine.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>

#include "diagram.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 64;      // composites and forks followed into one another
constexpr size_t kMostSteps = 32;  // steps offered at once

std::string joined(const std::vector<std::string>& v, std::string_view with) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : std::string(with)) + s;
    return out;
}

std::string squeezed(std::string_view s) {
    std::string out;
    for (const char c : s)
        if (c != ' ' && c != '\t') out += c;
    return out;
}

// Cut at `sep`, but not inside brackets.
std::vector<std::string> cut_outside(std::string_view s, char sep) {
    std::vector<std::string> out;
    int deep = 0;
    size_t from = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i < s.size()) {
            if (s[i] == '(' || s[i] == '[' || s[i] == '{') ++deep;
            if ((s[i] == ')' || s[i] == ']' || s[i] == '}') && deep) --deep;
            if (s[i] != sep || deep) continue;
        }
        if (const std::string_view part = str_trim(s.substr(from, i - from)); !part.empty()) out.emplace_back(part);
        from = i + 1;
    }
    return out;
}

// A label that is a condition, not an event's name.
bool condition(std::string_view s) { return s.find_first_of("!=<>&|") != std::string_view::npos; }

// "event, other [guard] / action"
void label_read(std::string_view l, SmEdge* e) {
    l = str_trim(l);
    std::string_view head = l;
    size_t after = 0;
    if (const size_t open = l.find('['); open != std::string_view::npos) {  // (its own closing bracket: a guard may index)
        int deep = 0;
        size_t close = open;
        for (; close < l.size(); ++close) {
            if (l[close] == '[') ++deep;
            if (l[close] == ']' && --deep == 0) break;
        }
        const std::string_view rest = close < l.size() ? str_trim(l.substr(close + 1)) : std::string_view();
        if (close < l.size() && (rest.empty() || rest[0] == '/')) {
            e->guard = std::string(str_trim(l.substr(open + 1, close - open - 1)));
            head = str_trim(l.substr(0, open));
            after = close + 1;
        }
    }
    const size_t slash = after ? l.find('/', after) : l.starts_with("/") ? 0 : l.find(" /");
    if (slash != std::string_view::npos) {
        e->action = std::string(str_trim(l.substr(l.find('/', slash) + 1)));
        if (!after) head = str_trim(l.substr(0, slash));
    }
    if (head.empty()) return;
    if (e->guard.empty() && (condition(head) || str_lower(head) == "else")) e->guard = std::string(head);
    else e->events = cut_outside(head, ',');
}

std::string title_of(std::string_view s) { return joined(diagram_label(s), " "); }

bool is_else(const std::string& g) { return g.empty() || str_lower(g) == "else" || str_lower(g) == "otherwise"; }

// An event that is a time or a change, not one that comes from outside: it is not missed elsewhere.
bool own_clock(const std::string& e) {
    const std::string l = str_lower(e);
    for (const char* w : {"after ", "after(", "when ", "when(", "every ", "every("})
        if (l.starts_with(w)) return true;
    return false;
}

}  // namespace

std::string SmEdge::text() const {
    std::string s = joined(events, ", ");
    if (!guard.empty()) s += (s.empty() ? "[" : " [") + guard + "]";
    if (!action.empty()) s += (s.empty() ? "/ " : " / ") + action;
    return s;
}

int StateMachine::find(std::string_view id) const {
    for (size_t k = 0; k < states.size(); ++k)
        if (states[k].id == id) return static_cast<int>(k);
    for (size_t k = 0; k < states.size(); ++k)
        if (states[k].name == id) return static_cast<int>(k);
    return -1;
}

std::vector<std::string> StateMachine::events() const {
    std::vector<std::string> out;
    for (const SmEdge& e : edges)
        for (const std::string& v : e.events)
            if (e.from >= 0 && std::ranges::find(out, v) == out.end()) out.push_back(v);
    return out;
}

bool StateMachine::within(int state, int in) const {
    for (int s = state; s >= 0; s = states[static_cast<size_t>(s)].parent)
        if (s == in) return true;
    return in < 0;
}

bool StateMachine::ignores(int state, const std::string& event) const {
    for (const auto& [s, e] : ignored) {
        if (e != event && e != "*") continue;
        if (s == "*") return true;
        if (const int k = find(s); k >= 0 && within(state, k)) return true;
    }
    return false;
}

// The same statements, in the same order, as the drawing's own reading of
// them (flowchart.cpp's parse_state): an end's id has its scope's number.
bool statemachine_read(std::string_view source, StateMachine* out, std::string* err, SmLabels labels) {
    *out = {};
    std::vector<DiagramLine> st;
    bool noted = false;
    for (const DiagramLine& l : diagram_lines(source)) {
        std::vector<std::string> parts;
        diagram_split(l.text, &noted, &parts);
        for (std::string& p : parts) st.push_back({l.no, std::move(p)});
    }
    if (st.empty() || !diagram_lower(st[0].text).starts_with("statediagram")) {
        *err = "not a state diagram (stateDiagram-v2)";
        return false;
    }
    // (what is ignored on purpose: comments, which the lines above are without)
    for (const std::string_view raw : str_split(source, '\n')) {
        const size_t c = raw.find("%%");
        if (c == std::string_view::npos) continue;
        const std::string_view t = str_trim(raw.substr(c + 2));
        if (!t.starts_with("ignore ")) continue;
        const std::vector<std::string> parts = cut_outside(t.substr(7), ':');
        if (parts.size() != 2) continue;
        for (const std::string& s : cut_outside(parts[0], ','))
            for (const std::string& e : cut_outside(parts[1], ',')) out->ignored.emplace_back(s, e);
    }
    auto block_name = [](std::string_view rest) {  // state NAME {, state "title" as NAME {
        std::string title;
        rest = diagram_trim(rest);
        if (rest.starts_with('"')) {
            const size_t q = rest.find('"', 1);
            if (q != std::string_view::npos) {
                title = title_of(rest.substr(0, q + 1));
                rest = diagram_trim(rest.substr(q + 1));
                if (diagram_lower(rest).starts_with("as ")) rest = diagram_trim(rest.substr(3));
            }
        }
        return std::pair{std::string(rest), title};
    };
    std::set<std::string> composites;
    for (size_t k = 1; k < st.size(); ++k) {
        const std::string_view s = st[k].text;
        if (diagram_lower(s).starts_with("state ") && s.ends_with('{'))
            if (const std::string n = block_name(s.substr(6, s.size() - 7)).first; !n.empty()) composites.insert(n);
    }
    struct Open {
        int state = -1, number = -1, region = 0;
    };
    std::vector<Open> open{{}};
    std::map<int, int> number;  // a composite's, as the drawing counts them
    auto add = [&](SmState s) {
        s.parent = open.back().state, s.region = open.back().region;
        if (s.name.empty()) s.name = s.id;
        out->states.push_back(std::move(s));
        return static_cast<int>(out->states.size()) - 1;
    };
    std::map<std::string, int> ids;
    auto state = [&](std::string_view name, bool as_source, u32 line) {
        name = diagram_trim(name);
        if (const size_t cls = name.find(":::"); cls != std::string_view::npos) name = diagram_trim(name.substr(0, cls));
        const bool star = name == "[*]";
        if (star && as_source) return -1;
        SmState s;
        s.id = star ? "[*]end" + std::to_string(open.back().number) : std::string(name);
        s.line = line;
        if (const auto it = ids.find(s.id); it != ids.end()) return it->second;
        if (star) s.kind = SmState::kEnd, s.name = "the end";
        const std::string id = s.id;
        const int k = add(std::move(s));
        if (composites.contains(id)) {
            out->states[static_cast<size_t>(k)].composite = true;
            const int n = static_cast<int>(number.size());
            number[k] = n;
        }
        return ids[id] = k;
    };
    bool in_note = false;
    for (size_t k = 1; k < st.size(); ++k) {
        const std::string_view s = st[k].text;
        const u32 no = static_cast<u32>(st[k].no);
        const std::string l = diagram_lower(s);
        if (in_note) {
            in_note = l != "end note";
            continue;
        }
        if (l.starts_with("note ")) {
            const size_t of = l.find(" of "), colon = s.find(':');
            in_note = colon == std::string_view::npos;
            if (of != std::string::npos) (void)state(s.substr(of + 4, in_note ? std::string_view::npos : colon - of - 4), false, no);
            continue;
        }
        if (l == "}") {
            if (open.size() > 1) open.pop_back();
            continue;
        }
        if (l == "--") {
            ++open.back().region;
            continue;
        }
        bool other = false;
        for (const char* w : {"acctitle", "accdescr", "hide empty", "scale ", "direction ", "classdef ", "class ", "style ", "linkstyle "}) other = other || l.starts_with(w);
        if (other) continue;
        auto enter = [&](int r) {
            if (open.size() > static_cast<size_t>(kDiagramDeepest)) return false;
            open.push_back({r, number[r], 0});
            return true;
        };
        const std::string deep = "line " + std::to_string(no) + ": states nested too deeply";
        if (l.starts_with("state ")) {
            const bool block = s.ends_with('{');
            auto [rest, title] = block_name(s.substr(6, s.size() - 6 - (block ? 1 : 0)));
            u8 kind = SmState::kState;
            if (const size_t lt = rest.find("<<"); lt != std::string::npos) {
                const std::string w = diagram_lower(std::string_view(rest).substr(lt));
                kind = w.find("choice") != std::string::npos ? SmState::kChoice : w.find("fork") != std::string::npos ? SmState::kFork : w.find("join") != std::string::npos ? SmState::kJoin : SmState::kState;
                rest = std::string(diagram_trim(std::string_view(rest).substr(0, lt)));
            }
            if (const size_t colon = rest.find(':'); colon != std::string::npos && !std::string_view(rest).substr(colon).starts_with(":::")) {
                title = title_of(std::string_view(rest).substr(colon + 1));
                rest = std::string(diagram_trim(std::string_view(rest).substr(0, colon)));
            }
            const int r = state(rest, false, no);
            SmState& at = out->states[static_cast<size_t>(r)];
            if (kind != SmState::kState) at.kind = kind;
            if (!title.empty()) at.name = title;
            if (block && at.composite && !enter(r)) return *err = deep, false;
            continue;
        }
        if (const size_t arrow = s.find("-->"); arrow != std::string_view::npos) {
            std::string_view rest = s.substr(arrow + 3);
            SmEdge e;
            if (const size_t colon = rest.find(':'); colon != std::string_view::npos && !rest.substr(colon).starts_with(":::")) {
                if (labels == SmLabels::kConditions) e.guard = title_of(rest.substr(colon + 1));
                else label_read(title_of(rest.substr(colon + 1)), &e);
                rest = rest.substr(0, colon);
            }
            e.parent = open.back().state, e.region = open.back().region, e.line = no;
            e.from = state(s.substr(0, arrow), true, no);
            e.to = state(rest, false, no);
            out->edges.push_back(std::move(e));
            continue;
        }
        if (const size_t colon = s.find(':'); colon != std::string_view::npos && !s.substr(colon).starts_with(":::")) {
            const int r = state(s.substr(0, colon), false, no);  // (its description: shown in its box; its name if it had none of its own)
            SmState& at = out->states[static_cast<size_t>(r)];
            if (at.name == at.id && at.id.size() <= 3) at.name = title_of(s.substr(colon + 1));  // (s1 : Waiting for a byte)
            continue;
        }
        const int r = state(s.ends_with('{') ? diagram_trim(s.substr(0, s.size() - 1)) : s, false, no);
        if (s.ends_with('{') && out->states[static_cast<size_t>(r)].composite && !enter(r)) return *err = deep, false;
    }
    if (out->states.empty()) {
        *err = "no states in it";
        return false;
    }
    // (a bar with one arrow in is a fork, whatever it is called; one with several and one out, a join)
    for (size_t k = 0; k < out->states.size(); ++k) {
        SmState& s = out->states[k];
        if (s.kind != SmState::kFork && s.kind != SmState::kJoin) continue;
        const auto in = std::ranges::count_if(out->edges, [&](const SmEdge& e) { return e.to == static_cast<int>(k); });
        if (in <= 1) s.kind = SmState::kFork;
    }
    return true;
}

// ---------------------------------------------------------------- running

namespace {

struct Runner {
    const StateMachine& m;
    SmPlace p;

    const SmState& at(int s) const { return m.states[static_cast<size_t>(s)]; }
    bool active(int in) const {
        return std::ranges::any_of(p.in, [&](int s) { return m.within(s, in); });
    }
    int regions(int scope) const {
        int n = 1;
        for (const SmState& s : m.states)
            if (s.parent == scope) n = std::max(n, s.region + 1);
        return n;
    }
    // A region begun: where its [*] goes.
    bool begin(int scope, int region, int deep) {
        for (size_t k = 0; k < m.edges.size(); ++k) {
            const SmEdge& e = m.edges[k];
            if (e.from >= 0 || e.parent != scope || e.region != region) continue;
            arrive({static_cast<int>(k)}, scope, deep + 1);
            return true;
        }
        return false;
    }
    // Each edge's target entered from `scope`: the composites on the way to
    // it, their other regions begun, and what is in it.
    void arrive(const std::vector<int>& by, int scope, int deep) {
        if (deep > kDeepest) return;
        std::set<std::pair<int, int>> covered;
        std::vector<int> outer;
        for (const int k : by) {
            int s = m.edges[static_cast<size_t>(k)].to;
            for (int up = at(s).parent; up >= 0 && up != scope; s = up, up = at(up).parent) {
                covered.insert({up, at(s).region});
                if (!active(up) && std::ranges::find(outer, up) == outer.end()) outer.push_back(up);
            }
        }
        for (const int c : outer)
            for (int r = 0; r < regions(c); ++r)
                if (!covered.contains({c, r})) (void)begin(c, r, deep);
        for (const int k : by) {
            const int s = m.edges[static_cast<size_t>(k)].to;
            const u8 kind = at(s).kind;
            if (kind == SmState::kJoin) {
                p.joined[s].insert(k);
                const auto in = std::ranges::count_if(m.edges, [&](const SmEdge& e) { return e.to == s; });
                p.in.insert(s);
                if (p.joined[s].size() < static_cast<size_t>(in)) continue;
                p.joined.erase(s);
            }
            if (kind == SmState::kJoin || kind == SmState::kFork) {
                std::vector<int> out;
                for (size_t n = 0; n < m.edges.size(); ++n)
                    if (m.edges[n].from == s) out.push_back(static_cast<int>(n));
                if (out.empty()) {
                    p.in.insert(s);
                    continue;
                }
                p.in.erase(s);
                arrive(out, at(s).parent, deep + 1);
                continue;
            }
            bool any = false;
            if (at(s).composite)
                for (int r = 0; r < regions(s); ++r) any = begin(s, r, deep) || any;
            if (!any) p.in.insert(s);
        }
    }
    void take(int k) {
        const SmEdge& e = m.edges[static_cast<size_t>(k)];
        if (e.from < 0 || !active(e.from)) return;
        // What is left: all of the largest state that does not hold the target too.
        int scope = at(e.from).parent, left = e.from;
        while (scope >= 0 && (e.to == scope || !m.within(e.to, scope))) left = scope, scope = at(scope).parent;
        if (at(e.to).kind == SmState::kJoin) left = e.from;  // (the other regions go on, until they come there too)
        std::erase_if(p.in, [&](int s) { return m.within(s, left); });
        std::erase_if(p.joined, [&](const auto& j) { return m.within(j.first, left); });
        arrive({k}, scope, 0);
    }
};

}  // namespace

SmPlace statemachine_start(const StateMachine& m) {
    Runner r{m, {}};
    bool any = false;
    for (int k = 0; k < r.regions(-1); ++k) any = r.begin(-1, k, 0) || any;
    if (!any)  // (no [*]: the first state named)
        for (size_t k = 0; k < m.states.size(); ++k)
            if (m.states[k].parent < 0 && m.states[k].kind == SmState::kState) {
                r.p.in.insert(static_cast<int>(k));
                if (m.states[k].composite) {
                    r.p.in.clear();
                    bool in = false;
                    for (int g = 0; g < r.regions(static_cast<int>(k)); ++g) in = r.begin(static_cast<int>(k), g, 0) || in;
                    if (!in) r.p.in.insert(static_cast<int>(k));
                }
                break;
            }
    return std::move(r.p);
}

std::vector<SmStep> statemachine_steps(const StateMachine& m, const SmPlace& at) {
    std::vector<SmStep> out;
    std::set<int> alone;  // edges taken without an event
    // Each event's ways: for each of the states it is in, the nearest that takes it.
    struct Way {
        int from = -1;
        std::vector<int> edges;
        bool operator==(const Way&) const = default;
    };
    std::map<std::string, std::vector<Way>> ways;
    for (const int s : at.in) {
        const u8 kind = m.states[static_cast<size_t>(s)].kind;
        if (kind == SmState::kJoin && at.joined.contains(s)) continue;
        std::set<std::string> had;
        for (int up = s; up >= 0; up = m.states[static_cast<size_t>(up)].parent) {
            std::map<std::string, Way> here;
            for (size_t k = 0; k < m.edges.size(); ++k) {
                const SmEdge& e = m.edges[k];
                if (e.from != up) continue;
                const int n = static_cast<int>(k);
                if (e.events.empty()) {
                    // (a composite's own, without an event: once every region of it is at its end, if they have ends)
                    bool ends = false, over = true;
                    for (size_t j = 0; up != s && j < m.states.size(); ++j) ends = ends || (m.states[j].kind == SmState::kEnd && m.states[j].parent == up);
                    for (const int t : at.in) over = over && (!m.within(t, up) || m.states[static_cast<size_t>(t)].kind == SmState::kEnd);
                    if (!ends || over || !e.guard.empty()) alone.insert(n);
                    continue;
                }
                for (const std::string& v : e.events)
                    if (!had.contains(v)) here[v].from = up, here[v].edges.push_back(n);
            }
            for (auto& [v, w] : here) {
                had.insert(v);
                std::vector<Way>& to = ways[v];
                if (std::ranges::find(to, w) == to.end()) to.push_back(std::move(w));
            }
        }
    }
    for (const int k : alone) {
        const SmEdge& e = m.edges[static_cast<size_t>(k)];
        out.push_back({e.guard.empty() ? std::string("no event") : "[" + e.guard + "]", {}, {k}});
    }
    for (auto& [v, list] : ways) {
        // (a state inside another that takes the event too: the inner one's)
        std::vector<Way> kept;
        for (const Way& w : list)
            if (std::ranges::none_of(list, [&](const Way& o) { return o.from != w.from && m.within(o.from, w.from); })) kept.push_back(w);
        std::vector<SmStep> made{{v, v, {}}};
        for (const Way& w : kept) {
            std::vector<SmStep> next;
            for (const SmStep& s : made)
                for (const int k : w.edges) {
                    if (next.size() >= kMostSteps) break;
                    SmStep n = s;
                    if (const std::string& g = m.edges[static_cast<size_t>(k)].guard; !g.empty()) n.label += " [" + g + "]";
                    n.edges.push_back(k);
                    next.push_back(std::move(n));
                }
            made = std::move(next);
        }
        for (SmStep& s : made) out.push_back(std::move(s));
    }
    std::ranges::stable_sort(out, [](const SmStep& a, const SmStep& b) { return a.edges < b.edges; });
    if (out.size() > kMostSteps) out.resize(kMostSteps);
    return out;
}

SmPlace statemachine_take(const StateMachine& m, const SmPlace& at, const SmStep& step) {
    Runner r{m, at};
    for (const int k : step.edges) r.take(k);
    return std::move(r.p);
}

std::string statemachine_where(const StateMachine& m, const SmPlace& at) {
    std::string out;
    for (const int s : at.in) {
        const SmState& st = m.states[static_cast<size_t>(s)];
        std::string name = st.kind == SmState::kState || st.kind == SmState::kEnd ? st.name : st.kind == SmState::kChoice ? "the choice " + st.name : st.name + " (waiting for the others)";
        for (int up = st.parent; up >= 0; up = m.states[static_cast<size_t>(up)].parent) name = m.states[static_cast<size_t>(up)].name + "." + name;
        out += (out.empty() ? "" : " + ") + name;
    }
    return out.empty() ? "nowhere" : out;
}

SmRun statemachine_run(const StateMachine& m) { return {{statemachine_start(m)}, {}}; }

namespace {

void take(const StateMachine& m, SmRun* run, const SmStep& s) {
    SmPlace next = statemachine_take(m, run->places.back(), s);
    run->places.push_back(std::move(next));
    run->taken.push_back(s);
}

}  // namespace

SmRun statemachine_again(const StateMachine& m, const std::vector<SmStep>& taken, size_t* lost) {
    SmRun run = statemachine_run(m);
    for (const SmStep& s : taken) {
        const std::vector<SmStep> now = statemachine_steps(m, run.places.back());
        const SmStep* to = nullptr;
        for (const SmStep& n : now)
            if (n.label == s.label && (!to || n.edges == s.edges)) to = &n;  // (of two of the same label: the same arrow)
        if (!to) break;
        take(m, &run, *to);
    }
    if (lost) *lost = taken.size() - run.taken.size();
    return run;
}

bool statemachine_send(const StateMachine& m, SmRun* run, std::string_view typed, std::string* err) {
    size_t sent = 0;
    for (std::string word : cut_outside(typed, ',')) {
        long times = 1;
        if (const size_t star = word.rfind('*'); star != std::string::npos && star + 1 < word.size()) {
            const std::string_view n = str_trim(std::string_view(word).substr(star + 1));
            if (!n.empty() && std::ranges::all_of(n, [](char c) { return c >= '0' && c <= '9'; })) {
                times = std::clamp(std::atol(std::string(n).c_str()), 0L, 10'000L);
                word = std::string(str_trim(std::string_view(word).substr(0, star)));
            }
        }
        for (long k = 0; k < times; ++k, ++sent) {
            const SmPlace& at = run->places.back();
            const std::vector<SmStep> steps = statemachine_steps(m, at);
            std::vector<const SmStep*> fit;
            for (const SmStep& s : steps)
                if (squeezed(s.label) == squeezed(word) || (s.event.empty() && squeezed(s.label) == "[" + squeezed(word) + "]")) fit.push_back(&s);
            if (fit.empty())
                for (const SmStep& s : steps)
                    if (s.event == word) fit.push_back(&s);
            if (fit.empty() && word.size() <= 2 && std::ranges::all_of(word, [](char c) { return c >= '0' && c <= '9'; }))
                if (const size_t n = static_cast<size_t>(std::atoi(word.c_str())); n >= 1 && n <= steps.size()) fit.push_back(&steps[n - 1]);
            const std::string after = sent ? " (after " + std::to_string(sent) + (sent == 1 ? " event)" : " events)") : std::string();
            if (fit.size() > 1) {
                std::vector<std::string> names;
                for (const SmStep* s : fit) names.push_back(s->label);
                *err = statemachine_where(m, at) + " takes " + word + " " + std::to_string(fit.size()) + " ways: " + joined(names, ", ") + after;
                return false;
            }
            if (fit.size() == 1) {
                take(m, run, *fit[0]);
                continue;
            }
            if (std::ranges::all_of(at.in, [&](int s) { return m.ignores(s, word); })) continue;
            *err = statemachine_where(m, at) + " has no transition on " + word + after;
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------- checking

namespace {

// A guard as one comparison: "bits < 8", "!ok" (ok, "==", "0").
struct Test {
    std::string left, op, right;
    bool number = false;
    double value = 0;
    u8 mask = 0;  // which of less (1), equal (2), more (4) it holds for
};

std::optional<Test> test_of(std::string_view g) {
    g = str_trim(g);
    Test t;
    if (g.find("&&") != std::string_view::npos || g.find("||") != std::string_view::npos || str_lower(g).find(" and ") != std::string::npos || str_lower(g).find(" or ") != std::string::npos) {
        return std::nullopt;
    }
    for (const std::string_view op : {std::string_view("=="), std::string_view("!="), std::string_view("<="), std::string_view(">="), std::string_view("<"), std::string_view(">"), std::string_view("=")}) {
        const size_t k = g.find(op);
        if (k == std::string_view::npos) continue;
        t.left = squeezed(g.substr(0, k)), t.right = squeezed(g.substr(k + op.size()));
        t.op = op;
        t.mask = op == "!=" ? 5 : op == "<=" ? 3 : op == ">=" ? 6 : op == "<" ? 1 : op == ">" ? 4 : 2;
        if (t.left.empty() || t.right.empty()) return std::nullopt;
        char* end = nullptr;
        t.value = std::strtod(t.right.c_str(), &end);
        t.number = end && !*end;
        return t;
    }
    return std::nullopt;
}

std::string number_text(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

}  // namespace

std::string statemachine_guards_left(const std::vector<std::string>& guards) {
    if (guards.empty() || std::ranges::any_of(guards, is_else)) return {};
    // A thing and its opposite: ok, !ok, not ok.
    auto bare = [](std::string_view g, bool* yes) {
        g = str_trim(g);
        *yes = true;
        for (;;) {
            if (g.starts_with('!') && !g.starts_with("!=")) g = str_trim(g.substr(1));
            else if (str_lower(g).starts_with("not ")) g = str_trim(g.substr(4));
            else break;
            *yes = !*yes;
        }
        while (g.size() > 2 && g.front() == '(' && g.back() == ')' && g.find('(', 1) == std::string_view::npos) g = str_trim(g.substr(1, g.size() - 2));
        return squeezed(g);
    };
    std::map<std::string, std::array<bool, 2>> seen;
    std::string only;
    for (const std::string& g : guards) {
        bool yes = true;
        const std::string b = bare(g, &yes);
        seen[b][yes] = true;
        only = b;
    }
    for (const auto& [b, both] : seen)
        if (both[0] && both[1]) return {};
    const std::string none = guards.size() == 1 ? "it does not hold" : "none of them holds";
    // Comparisons of the same thing.
    std::map<std::string, std::vector<Test>> by;
    size_t tests = 0;
    for (const std::string& g : guards)
        if (std::optional<Test> t = test_of(g)) by[t->left].push_back(*t), ++tests;
    std::string left;
    for (const auto& [what, ts] : by) {
        const bool numbers = std::ranges::all_of(ts, [](const Test& t) { return t.number; });
        const bool one = std::ranges::all_of(ts, [&](const Test& t) { return t.right == ts[0].right; });
        std::string here;
        if (one) {
            u8 mask = 0;
            for (const Test& t : ts) mask |= t.mask;
            static const char* const kLeft[8] = {"", " >= ", " != ", " > ", " <= ", " == ", " < ", ""};
            if (mask == 7) return {};
            here = what + kLeft[mask] + ts[0].right;
        } else if (numbers) {
            std::vector<double> at;
            bool whole = true, equal = true;
            for (const Test& t : ts) at.push_back(t.value), whole = whole && t.value == static_cast<double>(static_cast<i64>(t.value)), equal = equal && t.mask == 2;
            std::ranges::sort(at);
            at.erase(std::ranges::unique(at).begin(), at.end());
            if (equal && at == std::vector<double>{0, 1}) return {};  // (a bit)
            std::vector<double> tries{at.front() - 1};
            for (size_t k = 0; k < at.size(); ++k) {
                tries.push_back(at[k]);
                if (k + 1 < at.size() && (!whole || at[k + 1] - at[k] > 1)) tries.push_back(whole ? at[k] + 1 : (at[k] + at[k + 1]) / 2);
            }
            tries.push_back(at.back() + 1);
            for (const double v : tries) {
                const bool held = std::ranges::any_of(ts, [&](const Test& t) { return t.mask & (v < t.value ? 1 : v > t.value ? 4 : 2); });
                if (held) continue;
                here = what + (v < at.front() ? " < " + number_text(at.front()) : v > at.back() ? " > " + number_text(at.back()) : (std::ranges::find(at, v) != at.end() || whole) ? " == " + number_text(v) : " is " + number_text(v));
                break;
            }
            if (here.empty()) return {};
        } else {
            here = none;
        }
        left = here;
    }
    if (by.size() == 1 && tests == guards.size()) return left;
    if (guards.size() == 1) {  // (one thing: its opposite)
        bool yes = true;
        (void)bare(guards[0], &yes);
        if (!test_of(guards[0])) return yes ? "not " + std::string(str_trim(guards[0])) : only;
    }
    return none;
}

std::vector<SmFinding> statemachine_check(const StateMachine& m) {
    std::vector<SmFinding> out;
    const int n = static_cast<int>(m.states.size());
    auto at = [&](int s) -> const SmState& { return m.states[static_cast<size_t>(s)]; };
    // What the start reaches, each guard taken to hold some time.
    std::set<int> reached;
    std::vector<int> todo;
    auto reach = [&](int s) {
        for (; s >= 0; s = at(s).parent)
            if (reached.insert(s).second) todo.push_back(s);
    };
    bool begun = false;
    for (const SmEdge& e : m.edges) begun = begun || (e.from < 0 && e.parent < 0);
    if (begun) {
        for (const SmEdge& e : m.edges)
            if (e.from < 0 && e.parent < 0) reach(e.to);
    } else {
        const SmPlace start = statemachine_start(m);
        for (const int s : start.in) reach(s);
        out.push_back({SmFinding::kNoStart, -1, {}, "Nothing says where it starts ([*] --> a state): taken to be " + statemachine_where(m, start), m.states.front().line});
    }
    while (!todo.empty()) {
        const int s = todo.back();
        todo.pop_back();
        for (const SmEdge& e : m.edges)
            if (e.from == s || (e.from < 0 && e.parent == s)) reach(e.to);
    }
    for (int s = 0; s < n; ++s) {
        const SmState& st = at(s);
        if (reached.contains(s) || st.kind == SmState::kEnd || (st.parent >= 0 && !reached.contains(st.parent))) continue;
        out.push_back({SmFinding::kUnreachable, s, {}, st.name + " is never reached", st.line});
    }
    for (int s = 0; s < n; ++s) {
        const SmState& st = at(s);
        if (!reached.contains(s) || st.kind == SmState::kEnd) continue;
        std::map<std::string, std::vector<const SmEdge*>> own;  // (by event; "": without one)
        for (const SmEdge& e : m.edges) {
            if (e.from != s) continue;
            if (e.events.empty()) own[""].push_back(&e);
            for (const std::string& v : e.events) own[v].push_back(&e);
        }
        // Two transitions the same event takes at once.
        for (const auto& [v, es] : own) {
            if (st.kind == SmState::kFork || st.kind == SmState::kJoin) break;
            for (size_t a = 0; a < es.size(); ++a)
                for (size_t b = 0; b < a; ++b)
                    if (squeezed(es[a]->guard) == squeezed(es[b]->guard) && es[a]->to != es[b]->to)
                        out.push_back({SmFinding::kTwoWays, s, v.empty() ? std::vector<std::string>{} : std::vector{v},
                                       st.name + " goes both to " + at(es[b]->to).name + " and to " + at(es[a]->to).name + (v.empty() && es[a]->guard.empty() ? " without an event" : " on " + v + (v.empty() || es[a]->guard.empty() ? "" : " ") + (es[a]->guard.empty() ? "" : "[" + es[a]->guard + "]")), es[a]->line});
            }
        auto outer_takes = [&](const std::string& v, int from) {  // (a composite it is in, or another region beside it)
            for (int up = from, below = s; up >= 0; below = up, up = at(up).parent)
                for (const SmEdge& e : m.edges) {
                    if (std::ranges::find(e.events, v) == e.events.end() || e.from < 0) continue;
                    if (e.from == up) return true;
                    if (!m.within(e.from, up)) continue;
                    int in = e.from;  // (which region of `up` it is in)
                    while (at(in).parent != up) in = at(in).parent;
                    if (at(in).region != at(below).region) return true;
                }
            return false;
        };
        // Guards that leave a case out.
        for (const auto& [v, es] : own) {
            if (v.empty() && st.kind != SmState::kChoice) continue;
            std::vector<std::string> guards;
            for (const SmEdge* e : es) guards.push_back(e->guard);
            const std::string left = statemachine_guards_left(guards);
            if (left.empty() || (!v.empty() && (m.ignores(s, v) || outer_takes(v, st.parent)))) continue;
            out.push_back({SmFinding::kGuardGap, s, v.empty() ? std::vector<std::string>{} : std::vector{v},
                           st.name + " has no transition " + (v.empty() ? "" : "on " + v + " ") + "when " + (left.find("hold") != std::string::npos ? (guards.size() == 1 ? "[" + guards[0] + "] does not hold" : "none of [" + joined(guards, "], [") + "] holds") : left), es.front()->line});
        }
        if (st.kind != SmState::kState || st.composite) continue;
        bool way_out = false;
        for (const SmEdge& e : m.edges) way_out = way_out || (e.from >= 0 && m.within(s, e.from));
        if (!way_out) {
            out.push_back({SmFinding::kStuck, s, {}, st.name + " has no way out, and is not marked as an end (" + st.id + " --> [*])", st.line});
            continue;
        }
        if (own.contains("")) continue;  // (it goes on without an event)
        // The events its own level's states take, and the levels' round it.
        std::vector<std::string> missing;
        for (const SmEdge& e : m.edges) {
            if (e.from < 0) continue;
            bool level = false;
            for (int in = s; in >= 0; in = at(in).parent) level = level || (at(in).parent == e.parent && at(in).region == e.region);
            if (!level) continue;
            for (const std::string& v : e.events)
                if (!own.contains(v) && !own_clock(v) && !m.ignores(s, v) && std::ranges::find(missing, v) == missing.end() && !outer_takes(v, st.parent)) missing.push_back(v);
        }
        if (!missing.empty()) out.push_back({SmFinding::kMissing, s, missing, st.name + " has no transition on " + joined(missing, ", "), st.line});
    }
    return out;
}

// ---------------------------------------------------------------- its page

namespace {

std::string md_esc(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '*' || c == '_' || c == '[' || c == ']' || c == '<' || c == '`' || c == '\\') out += '\\';
        out += c;
    }
    return out;
}

// The steps taken, the same one after another counted, the last of them if they are many.
std::string trail(const std::vector<SmStep>& taken) {
    std::vector<std::string> words;
    for (size_t k = 0; k < taken.size();) {
        size_t e = k + 1;
        while (e < taken.size() && taken[e].label == taken[k].label) ++e;
        words.push_back(taken[k].label + (e - k > 1 ? " \xC3\x97" + std::to_string(e - k) : ""));
        k = e;
    }
    std::string out;
    size_t from = words.size();
    for (size_t len = 0; from > 0 && len + words[from - 1].size() < 90; --from) len += words[from - 1].size() + 2;
    if (from == words.size() && from) --from;
    if (from) out = "\xE2\x80\xA6, ";
    for (size_t k = from; k < words.size(); ++k) out += (k > from ? ", " : "") + words[k];
    return out;
}

}  // namespace

DiagramPage statemachine_page(const std::string& name, std::string_view source, const StateMachine& m, const SmRun& run, const SmColours& c, const std::string& file, u32 first_line) {
    DiagramPage page;
    page.title = "Run: " + name;
    page.heading = name;
    const SmPlace& at = run.places.back();
    const std::vector<SmStep> steps = statemachine_steps(m, at);
    const std::vector<SmFinding> found = statemachine_check(m);
    auto state = [&](int s) -> const SmState& { return m.states[static_cast<size_t>(s)]; };

    // The diagram: its own source, and what is lit as style lines after it.
    DiagramPart part;
    part.source = std::string(source);
    if (!part.source.ends_with('\n')) part.source += '\n';
    std::map<int, std::string> styles;
    size_t missing = 0, unreachable = 0;
    for (const SmFinding& f : found) {
        if (f.state < 0) continue;
        if (f.kind == SmFinding::kUnreachable) ++unreachable, styles[f.state] = "stroke:" + c.unreachable + ",stroke-dasharray:4 3,stroke-width:2px";
        else ++missing, styles[f.state] = "stroke:" + c.missing + ",stroke-width:2px";
    }
    std::set<int> on;
    for (const int s : at.in) {
        on.insert(s);
        for (int up = state(s).parent; up >= 0; up = state(up).parent) styles[up] = "stroke:" + c.on_stroke + ",stroke-width:2px";
    }
    for (const int s : on) styles[s] = "fill:" + c.on_fill + ",stroke:" + c.on_stroke + ",stroke-width:3px";
    for (const auto& [s, css] : styles) part.source += "    style " + state(s).id + " " + css + "\n";
    if (!run.taken.empty()) {
        std::string list;
        for (const int k : run.taken.back().edges) list += (list.empty() ? "" : ",") + std::to_string(k);
        part.source += "    linkStyle " + list + " stroke:" + c.taken + ",stroke-width:2.5px\n";
    }
    part.about = "At " + statemachine_where(m, at) + "\n" + (run.taken.empty() ? std::string("Nothing taken yet") : "Taken: " + trail(run.taken));
    std::string wrong;
    auto count = [&](size_t k, const std::string& one, const std::string& many) {
        if (k) wrong += (wrong.empty() ? "" : " \xC2\xB7 ") + (k == 1 ? "1 " + one : std::to_string(k) + " " + many);
    };
    count(unreachable, "state is never reached (dashed)", "states are never reached (dashed)");
    count(missing, "gap in its transitions (outlined)", "gaps in its transitions (outlined)");
    part.about += "\n" + (wrong.empty() ? std::string("Every state is reached, and none misses an event") : wrong + ": t lists them");
    page.diagrams.push_back(std::move(part));

    // The steps, numbered on their arrows.
    for (size_t k = 0; k < steps.size() && k < 9; ++k) {
        std::string to;
        for (const int n : steps[k].edges) {
            const SmEdge& e = m.edges[static_cast<size_t>(n)];
            size_t nth = 0;  // (of the arrows between the same two)
            for (int j = 0; j < n; ++j) nth += m.edges[static_cast<size_t>(j)].from == e.from && m.edges[static_cast<size_t>(j)].to == e.to;
            page.badges.push_back({0, state(e.from).id, state(e.to).id, nth, std::to_string(k + 1)});
            to += (to.empty() ? "" : " + ") + state(e.to).name;
        }
        page.keys.push_back({std::to_string(k + 1), steps[k].label + " \xE2\x86\x92 " + to});
    }
    if (!run.taken.empty()) page.keys.push_back({"u", "back a step"}), page.keys.push_back({"r", "restart"});
    page.keys.push_back({"e", "send events"});
    page.said = "At " + statemachine_where(m, at) + (steps.empty() ? ": nothing goes on from here" : "");

    for (size_t s = 0; s < m.states.size(); ++s) {
        const SmState& st = m.states[s];
        if (st.kind == SmState::kEnd) continue;
        DiagramNode node;
        node.id = st.id;
        std::vector<std::string> goes;
        for (const SmEdge& e : m.edges)
            if (e.from == static_cast<int>(s)) goes.push_back((e.text().empty() ? std::string("no event") : e.text()) + " \xE2\x86\x92 " + state(e.to).name);
        node.about = st.name + (goes.empty() ? "" : ": " + joined(goes, ", "));
        for (const SmFinding& f : found)
            if (f.state == static_cast<int>(s)) node.about += " \xC2\xB7 " + f.text;
        if (first_line) node.file = file, node.line = st.line + first_line - 1;
        page.nodes.push_back(std::move(node));
    }

    // Its tables: what is wrong, each state against each event, each transition.
    std::string& md = page.details;
    const std::string leaf = file.substr(file.find_last_of('/') + 1);
    auto place = [&](u32 line) {
        if (!first_line) return std::string();
        const std::string no = std::to_string(line + first_line - 1);
        return file.empty() ? "line " + no : "[" + md_esc(leaf) + ":" + no + "](" + file + "#L" + no + ")";
    };
    md = "# " + md_esc(name) + "\n\n## What is wrong\n\n";
    if (found.empty()) md += "Nothing: every state is reached, and none misses an event.\n";
    for (const SmFinding& f : found) md += "- " + md_esc(f.text) + " " + place(f.line) + "\n";
    const std::vector<std::string> events = m.events();
    if (!events.empty()) {
        md += "\n## States and events\n\n| State |";
        std::string rule = "|---|";
        for (const std::string& v : events) md += " " + md_esc(v) + " |", rule += "---|";
        md += "\n" + rule + "\n";
        for (size_t s = 0; s < m.states.size(); ++s) {
            const SmState& st = m.states[s];
            if (st.kind != SmState::kState) continue;
            md += "| " + md_esc(st.name) + " |";
            for (const std::string& v : events) {
                std::vector<std::string> to;
                for (const SmEdge& e : m.edges)
                    if (e.from == static_cast<int>(s) && std::ranges::find(e.events, v) != e.events.end()) to.push_back(state(e.to).name + (e.guard.empty() ? "" : " [" + e.guard + "]"));
                const bool gone = std::ranges::any_of(found, [&](const SmFinding& f) { return f.kind == SmFinding::kMissing && f.state == static_cast<int>(s) && std::ranges::find(f.events, v) != f.events.end(); });
                md += " " + (!to.empty() ? md_esc(joined(to, ", ")) : std::string(gone ? "missing" : m.ignores(static_cast<int>(s), v) ? "ignored" : "-")) + " |";
            }
            md += "\n";
        }
    }
    md += "\n## Transitions\n\n| From | On | To | Where |\n|---|---|---|---|\n";
    for (const SmEdge& e : m.edges)
        md += "| " + (e.from < 0 ? std::string("the start") : md_esc(state(e.from).name)) + " | " + md_esc(e.text()) + " | " + md_esc(state(e.to).name) + " | " + place(e.line) + " |\n";
    return page;
}

std::vector<DiagramFence> diagram_fences(std::string_view text) {
    std::vector<DiagramFence> out;
    auto kind = [](DiagramFence& f) {
        const std::vector<DiagramLine> l = diagram_lines(f.source);
        f.timing = wavedrom_source(f.source);
        f.state = !f.timing && !l.empty() && diagram_lower(diagram_trim(l[0].text)).starts_with("statediagram");
    };
    const std::vector<std::string_view> lines = str_split(text, '\n');
    std::string fence, heading;  // (the fence open: its marks)
    bool ours = false;
    DiagramFence at;
    for (size_t k = 0; k <= lines.size(); ++k) {
        const std::string_view raw = k < lines.size() ? lines[k] : std::string_view(), l = str_trim(raw);
        if (fence.empty()) {
            if (k == lines.size()) break;
            if (l.starts_with('#') && l.find_first_not_of('#') != std::string_view::npos) heading = std::string(str_trim(l.substr(l.find_first_not_of('#'))));
            if (!l.starts_with("```") && !l.starts_with("~~~")) continue;
            const size_t n = std::min(l.find_first_not_of(l[0]), l.size());
            fence = std::string(l.substr(0, n));
            const std::string lang = str_lower(str_trim(l.substr(n)));
            ours = lang.starts_with("mermaid") || lang.starts_with("wavedrom");
            at = {};
            at.first = static_cast<u32>(k) + 2, at.heading = heading;
            continue;
        }
        if (k < lines.size() && !(l.starts_with(fence) && l.find_first_not_of(fence[0]) == std::string_view::npos)) {
            at.source += std::string(raw) + "\n";
            continue;
        }
        fence.clear();
        at.last = std::max(at.first, static_cast<u32>(k));
        if (!ours) continue;
        kind(at);
        out.push_back(std::move(at));
        at = {};
    }
    if (!out.empty()) return out;
    at = {};
    at.source = std::string(text), at.last = static_cast<u32>(lines.size());
    kind(at);
    if (at.state || at.timing) out.push_back(std::move(at));
    return out;
}

}  // namespace blit
