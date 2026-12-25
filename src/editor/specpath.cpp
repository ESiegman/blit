// How far a recorded run fits a specification (specrun.hpp): the question
// asked of a checker again and again until the first thing that does not
// fit is found, and what came of it as a report. How each checker is asked
// is its adapter's (specquint.cpp, spectla.cpp, specalloy.cpp).
#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "specrun.hpp"
#include "strutil.hpp"

namespace blit {

SpecPathCut spec_path_cut(const SpecPath& p, size_t parts) {
    SpecPathCut c;
    c.after.resize(1), c.seen.resize(1);
    for (size_t i = 0; i < std::min(parts, p.parts.size()); ++i) {
        const int n = static_cast<int>(i);
        switch (p.parts[i].kind) {
            case SpecPathPart::kStep: c.steps.push_back(n), c.after.emplace_back(), c.seen.emplace_back(); break;
            case SpecPathPart::kAfter: c.after.back().push_back(n); break;
            default: c.seen.back().push_back(n); break;
        }
    }
    return c;
}

void SpecCode::put(std::string_view lines, int part, std::string_view indent) {
    for (const std::string_view l : str_split(lines, '\n')) {
        text.append(indent).append(l).push_back('\n');
        part_of.push_back(part);
    }
}

std::string spec_path_choice(SpecCode* c, std::vector<std::string> names, const SpecChoice& how, const std::string& as) {
    size_t wide = 1;
    for (int level = 1; names.size() > 1; ++level, wide *= 8) {
        std::vector<std::string> more;
        for (size_t g = 0; g < names.size(); g += 8) {
            const size_t e = std::min(names.size(), g + 8);
            more.push_back("blit_" + as + "_" + std::to_string(level) + "_" + std::to_string(g / 8));
            std::string line = how.lead + more.back() + how.is;
            for (size_t k = g; k + 1 < e; ++k) line += how.when + ("blit_at < " + std::to_string((k + 1) * wide)) + how.then + names[k] + how.other;
            c->put(line + names[e - 1]);
        }
        names = std::move(more);
    }
    return names[0];
}

void spec_path_states(const SpecPathCut& cut, SpecTrace* t) {
    for (SpecState& s : t->states) {
        size_t at = 0;
        int did = 0;
        for (const SpecPart& v : s.vars) {
            if (v.name == "blit_at") at = std::strtoul(v.value.text.c_str(), nullptr, 10);
            if (v.name == "blit_did") did = std::atoi(v.value.text.c_str());
        }
        std::erase_if(s.vars, [](const SpecPart& v) { return v.name.starts_with("blit_"); });
        s.action.clear(), s.at = {};
        s.part = did > 0 ? -1 - did : at >= 1 && at <= cut.steps.size() ? cut.steps[at - 1] : -1;
    }
}

void spec_path_faults(std::vector<BuildProblem>* faults, std::string_view copy, const std::string& file, const SpecQuestion& q) {
    for (BuildProblem& p : *faults) {
        if (path_base(p.path) != copy) continue;
        if (p.line <= q.own) {
            p.path = file;
            continue;
        }
        // (What a parser did not expect may be the line after the one that is wrong.)
        int part = -1;
        for (size_t l = p.line; part < 0 && l > q.own && l + 3 > p.line; --l)
            if (l <= q.part_of.size()) part = q.part_of[l - 1];
        p.path.clear(), p.line = part >= 0 ? static_cast<u32>(part) + 1 : 0;
    }
}

// ---- the search

SpecFollower::SpecFollower(const SpecPathWay& way, SpecAsk ask, SpecPath path) : way_(way), ask_(std::move(ask)), path_(std::move(path)), high_(static_cast<int>(path_.parts.size()) + 1) {}

bool SpecFollower::next(SpecQuestion* q) {
    if (done_ || (low_ >= 0 && traced_ && low_ + 1 >= high_)) return false;
    if (!asked_) goal_ = path_.parts.size();
    else if (low_ + 1 >= high_) goal_ = static_cast<size_t>(low_);  // (how far is known: the run that gets there)
    else goal_ = static_cast<size_t>(low_ + high_) / 2;
    ++asked_;
    q_ = way_.ask(ask_, path_, goal_);
    *q = q_;
    return true;
}

void SpecFollower::heard(std::string_view out) {
    SpecAnswer a = way_.read(ask_, path_, goal_, q_, out);
    output += a.output;
    const int goal = static_cast<int>(goal_);
    if (!a.ran) {
        faults = std::move(a.faults), why = std::move(a.why), low_ = -1, done_ = true;
        return;
    }
    if (a.reached) {
        low_ = goal, high_ = std::max(high_, goal + 1);
        trace = std::move(a.trace), traced_ = true;
        return;
    }
    if (low_ >= goal) {  // (it was found before, and is not now: a search by chance. What was found stands.)
        traced_ = traced_ || !trace.states.empty();
        done_ = true;
        return;
    }
    const int none = std::min(a.none >= 0 ? a.none : goal, goal);
    if (none < high_) high_ = none, why = a.why;
    if (a.at_least > low_) {
        low_ = a.at_least, high_ = std::max(high_, low_ + 1);
        traced_ = !a.trace.states.empty();
        if (traced_) trace = std::move(a.trace);
    }
    if (high_ <= 0) {
        low_ = -1, done_ = true;
        if (why.empty()) why = "it has no first state";
    }
}

// ---- the report

SpecReport spec_run_report(const SpecChecker& c, const SpecSteps& s, const std::string& spec, const std::string& steps_file, const std::string& spec_text, const SpecRecorded& r, std::vector<SpecRunResult> runs, size_t runs_before) {
    // Where the specification defines a step, by the first word of it.
    const auto place = [&](std::string_view step) {
        size_t e = 0;
        while (e < step.size() && (std::isalnum(static_cast<unsigned char>(step[e])) || step[e] == '_')) ++e;
        return SpecPlace{{}, e ? spec_defined_at(spec_text, c.path->before, step.substr(0, e)) : 0, 0};
    };
    SpecReport out;
    out.checker = c.name, out.way = c.path->searched, out.file = spec;
    size_t steps = 0;
    const std::string log(path_base(r.file));
    for (size_t n = 0; n < runs.size(); ++n) {
        SpecRunResult& run = runs[n];
        SpecFollower& f = *run.followed;
        const int base = static_cast<int>(out.events.size());
        for (SpecEvent& e : run.events) {
            e.is.file = r.file;
            steps += !e.is.does.empty();
            out.events.push_back(e.is);
        }
        for (BuildProblem p : f.faults) {
            // (One in the run's part of the copy: at the rule that wrote it.)
            if (p.path.empty()) {
                const int part = p.line && p.line <= f.path().parts.size() ? static_cast<int>(p.line) - 1 : -1;
                p.path = steps_file, p.line = part >= 0 ? f.path().parts[static_cast<size_t>(part)].rule : 1, p.col = 0;
                if (part >= 0) p.message = f.path().parts[static_cast<size_t>(part)].text + ": " + p.message;
            }
            if (std::ranges::none_of(out.faults, [&](const BuildProblem& o) { return o.path == p.path && o.line == p.line && o.message == p.message; })) out.faults.push_back(std::move(p));
        }
        if (!out.output.contains(f.output)) out.output += f.output;
        if (!f.checked()) continue;
        SpecProperty p;
        p.kind = SpecProperty::kRun;
        p.name = runs.size() + runs_before > 1 ? log + ", run " + std::to_string(runs_before + n + 1) : log;
        const std::vector<SpecPathPart>& parts = f.path().parts;
        size_t done = 0, held = 0;
        for (size_t i = 0; i < f.fits(); ++i) ++(parts[i].kind == SpecPathPart::kStep ? done : held);
        const auto faulty = std::ranges::find_if(run.events, [](const SpecEvent& e) { return !e.fault.empty(); });
        if (f.fits() < parts.size()) {
            const SpecPathPart& miss = parts[f.fits()];
            p.missed = base + static_cast<int>(miss.event);
            if (miss.kind == SpecPathPart::kStep) p.missing = "the specification cannot do " + miss.text + " here";
            else p.missing = miss.text + (miss.kind == SpecPathPart::kSeen ? " does not hold here" : run.events[miss.event].start ? " does not hold in the first state" : " does not hold after it");
            if (!f.why.empty()) p.missing += ": " + f.why;
        } else if (faulty != run.events.end()) {
            p.missed = base + static_cast<int>(faulty - run.events.begin());
            p.missing = faulty->fault;
        }
        // (Where the step was done, and what is to hold after it does not, that one does not fit.)
        if (f.fits() < parts.size() && parts[f.fits()].kind == SpecPathPart::kAfter && !run.events[parts[f.fits()].event].is.does.empty() && done) --done;
        const std::string counted = std::to_string(done) + (done == 1 ? " step" : " steps");
        p.verdict = p.missed < 0 ? SpecProperty::kHolds : SpecProperty::kBroken;
        if (p.missed < 0) p.said = (done == 1 ? "its one step" : "all " + counted) + (run.left_out ? " looked at; " + std::to_string(run.left_out) + " more were not" : "");
        else p.said = done ? "after " + counted + " that " + (done == 1 ? "does" : "do") : "before any step";
        // Its place in a file of text: the line of a log, else the rule that took it.
        if (const size_t first = static_cast<size_t>(p.missed >= 0 ? p.missed : base); first < out.events.size()) {
            if (out.events[first].kind == SpecRecord::kLine) p.at = {r.file, static_cast<u32>(out.events[first].at), 1};
            else if (p.missed >= 0) p.at = {steps_file, run.events[first - static_cast<size_t>(base)].rule, 1};
        }
        if (p.missed >= 0) out.note = c.path->doubt;
        for (SpecState& st : f.trace.states) {
            if (st.part >= 0) {
                const SpecPathPart& of = parts[static_cast<size_t>(st.part)];
                st.event = base + static_cast<int>(of.event), st.action = of.text;
            } else if (st.part == -1 && !run.events.empty() && run.events[0].start) {
                st.event = base;  // (the first: what the run begins with)
            } else if (st.part < -1 && static_cast<size_t>(-2 - st.part) < f.path().hidden.size()) {
                st.action = f.path().hidden[static_cast<size_t>(-2 - st.part)].text;
            }
            st.at = place(st.action);
        }
        if (!f.trace.states.empty()) p.trace = static_cast<int>(out.traces.size()), out.traces.push_back(std::move(f.trace));
        out.properties.push_back(std::move(p));
    }
    out.counted = std::to_string(r.looked) + " " + r.what + ", " + std::to_string(steps) + " of them " + (steps == 1 ? "a step" : "steps");
    // A rule that nothing recorded was of may be one that is written wrong.
    if (!runs.empty() && runs_before == 0)
        for (const SpecRule& rule : s.rules) {
            const auto of = [&](const SpecRunResult& x) { return std::ranges::any_of(x.events, [&](const SpecEvent& e) { return e.rule == rule.line; }); };
            if (std::ranges::any_of(runs, of)) continue;
            BuildProblem p;
            p.path = steps_file, p.line = std::max(1u, rule.line), p.severity = 2;
            p.message = "nothing in " + log + " is " + (rule.start ? "this start" : rule.does.text.empty() ? "of this rule" : rule.does.text);
            out.faults.push_back(std::move(p));
        }
    return out;
}

}  // namespace blit
