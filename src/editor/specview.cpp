// A specification's report as it is shown (spec.hpp): the properties and a
// run of one, step by step, as a tab's text; what failed as problems; and
// the run as a diagram.
#include <algorithm>
#include <set>

#include "diagramsay.hpp"
#include "markdown.hpp"
#include "spec.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

constexpr size_t kMostDrawn = 120;  // the states a diagram has: a longer run's last ones

size_t cells(std::string_view s) { return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })); }
std::string cut(const std::string& s, size_t most) {
    if (cells(s) <= most) return s;
    size_t at = 0;
    for (size_t n = 0; n + 1 < most; ++n)
        for (++at; at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80;) ++at;
    return s.substr(0, at) + "\xE2\x80\xA6";
}

const char* kind_word(u8 kind) {
    switch (kind) {
        case SpecProperty::kInvariant: return "invariant";
        case SpecProperty::kTemporal: return "over time";
        case SpecProperty::kDeadlock: return "deadlock";
        case SpecProperty::kAssertion: return "assertion";
        case SpecProperty::kExample: return "example";
        case SpecProperty::kTest: return "test";
        case SpecProperty::kRun: return "recorded run";
        default: return "the run itself";
    }
}

const SpecTrace* trace_of(const SpecReport& r, const SpecProperty& p) { return p.trace >= 0 && static_cast<size_t>(p.trace) < r.traces.size() ? &r.traces[static_cast<size_t>(p.trace)] : nullptr; }

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// Of a recorded run: what does not fit, and what a state came of (null: nothing).
const SpecRecord* event_of(const SpecReport& r, int n) { return n >= 0 && static_cast<size_t>(n) < r.events.size() ? &r.events[static_cast<size_t>(n)] : nullptr; }
const SpecRecord* missed(const SpecReport& r, const SpecProperty& p) { return event_of(r, p.missed); }
std::string recorded(const SpecRecord& e) { return spec_record_place(e) + (e.kind == SpecRecord::kLine && !e.when.empty() ? ", " + e.when : ""); }

// How a property went, in words.
std::string went(const SpecReport& r, const SpecProperty& p) {
    const SpecTrace* t = trace_of(r, p);
    std::string s;
    if (p.kind == SpecProperty::kRun) {
        if (p.verdict != SpecProperty::kBroken) return "fits: " + p.said;
        const SpecRecord* e = missed(r, p);
        return "does not fit" + (e ? e->kind == SpecRecord::kLine ? " at line " + std::to_string(e->at) : " at " + e->when : "") + ", " + p.said;
    }
    switch (p.verdict) {
        case SpecProperty::kOpen: s = "not settled"; break;
        case SpecProperty::kHolds: s = p.kind == SpecProperty::kTest ? "passes" : "holds"; break;
        case SpecProperty::kBroken:
            s = p.kind == SpecProperty::kTest ? "fails" : p.kind == SpecProperty::kDeadlock ? "gets stuck" : p.kind == SpecProperty::kFault ? "failed" : "is broken";
            if (t) s += t->states.size() == 1 ? (p.kind == SpecProperty::kAssertion ? "" : " in the first state") : " by a run of " + count(t->states.size(), "state", "states");
            break;
        case SpecProperty::kShown: s = "found one"; break;
        default: s = "found none"; break;
    }
    return p.said.empty() ? s : s + ": " + p.said;
}

std::string change_text(const SpecChange& c) {
    if (c.was.empty()) return c.what + " " + c.now;
    return c.what + " " + c.was + (c.now == "gone" ? " is gone" : " \xE2\x86\x92 " + c.now);
}

std::string place_text(const SpecReport& r, const SpecPlace& at) {
    if (!at.line) return {};
    return std::string(path_base(at.file.empty() ? r.file : at.file)) + ":" + std::to_string(at.line);
}

std::string step_name(const SpecTrace& t, size_t i) {
    if (!t.states[i].action.empty()) return t.states[i].action;
    if (!i) return t.states.size() == 1 && t.states[0].event < 0 ? "what was found" : "it starts";
    return "a step";
}

std::string ending(const SpecTrace& t) {
    if (t.back >= 0) return "and from there it goes on from state " + std::to_string(t.back + 1) + " again, for ever";
    return t.stays ? "and there it stays, for ever" : "";
}

// ---- the diagrams

std::string state_label(const SpecTrace& t, size_t i) {
    std::string s = std::to_string(i + 1);
    std::vector<std::string> lines;
    if (!i) for (const SpecPart& v : t.states[0].vars) lines.push_back(v.name + " = " + spec_text(v.value));
    else for (const SpecChange& c : spec_changes(t.states[i - 1], t.states[i])) lines.push_back(change_text(c));
    if (lines.empty()) lines.push_back("nothing changed");
    constexpr size_t kMost = 8;
    for (size_t k = 0; k < lines.size() && k < kMost; ++k) s += "\n" + cut(lines[k], 44);
    if (lines.size() > kMost) s += "\nand " + std::to_string(lines.size() - kMost) + " more";
    return s;
}

// A state's things and how they are related; what is new since the state
// before it in the accent colour.
std::string atoms_source(const SpecState& s, const SpecState* before, const SpecColours& c) {
    std::string out = "flowchart LR\n", styles;
    std::map<std::string, std::string> id;
    for (const SpecState::Atom& a : s.atoms) {
        const std::string n = "a" + std::to_string(id.size());
        if (!id.emplace(a.name, n).second) continue;
        out += "    " + n + "[" + say_quoted(a.name + (a.also.empty() ? "" : " (" + a.also + ")") + (a.about.empty() ? "" : "\n" + a.about)) + "]\n";
        const auto same = [&](const SpecState::Atom& o) { return o.name == a.name && o.about == a.about && o.also == a.also; };
        if (before && std::ranges::none_of(before->atoms, same)) styles += "    style " + n + " stroke:" + c.accent + ",stroke-width:2.5px\n";
    }
    std::vector<SpecState::Link> links;  // (one arrow for all that goes from one thing to another)
    std::vector<bool> fresh;
    for (const SpecState::Link& l : s.links) {
        if (!id.contains(l.from) || !id.contains(l.to)) continue;
        const bool is_new = before && std::ranges::none_of(before->links, [&](const SpecState::Link& o) { return o.from == l.from && o.to == l.to && o.label == l.label; });
        const auto had = std::ranges::find_if(links, [&](const SpecState::Link& o) { return o.from == l.from && o.to == l.to; });
        if (had == links.end()) links.push_back(l), fresh.push_back(is_new);
        else had->label += ", " + l.label, fresh[static_cast<size_t>(had - links.begin())] = fresh[static_cast<size_t>(had - links.begin())] || is_new;
    }
    for (size_t k = 0; k < links.size(); ++k) {
        out += "    " + id[links[k].from] + " -->|" + say_quoted(links[k].label) + "| " + id[links[k].to] + "\n";
        if (fresh[k]) styles += "    linkStyle " + std::to_string(k) + " stroke:" + c.accent + ",stroke-width:2.5px\n";
    }
    return out + styles;
}

}  // namespace

std::string spec_record_place(const SpecRecord& r) {
    const std::string file(path_base(r.file));
    return r.kind == SpecRecord::kLine ? file + ":" + std::to_string(r.at) : file + " at " + r.when;
}

int spec_first(const SpecReport& r) {
    int first = -1;
    for (size_t i = 0; i < r.properties.size(); ++i) {
        const SpecProperty& p = r.properties[i];
        const int rank = (spec_failed(p) ? 2 : 0) + (trace_of(r, p) != nullptr);
        const int best = first < 0 ? 0 : (spec_failed(r.properties[static_cast<size_t>(first)]) ? 2 : 0) + (trace_of(r, r.properties[static_cast<size_t>(first)]) != nullptr);
        if (rank > best) first = static_cast<int>(i);
    }
    return first;
}

std::string spec_headline(const SpecReport& r) {
    const std::string file(path_base(r.file));
    if (r.properties.empty()) {
        const auto errors = std::ranges::count(r.faults, 1, &BuildProblem::severity);
        const auto first = std::ranges::find(r.faults, 1, &BuildProblem::severity);
        // (Those of a steps file keep a run from being checked, not the specification's.)
        return errors ? file + " was not checked: " + count(static_cast<size_t>(errors), "error", "errors") + (std::string_view(first->path).ends_with(".steps.toml") ? " in " + std::string(path_base(first->path)) : " in its text") : file + ": nothing was checked";
    }
    size_t bad = 0, open = 0;
    const SpecProperty* one = nullptr;
    for (const SpecProperty& p : r.properties) {
        if (spec_failed(p)) ++bad, one = one ? one : &p;
        else open += p.verdict == SpecProperty::kOpen;
    }
    if (bad == 1) return file + ": " + one->name + " " + went(r, *one) + (one->missing.empty() ? "" : ": " + one->missing);
    if (bad) return file + ": " + std::to_string(bad) + " of " + std::to_string(r.properties.size()) + " do not come out as they should";
    if (open) return file + ": " + count(open, "property", "properties") + " not settled";
    return file + ": " + (r.properties.size() == 1 ? r.properties[0].name + " " + went(r, r.properties[0]) : "all " + std::to_string(r.properties.size()) + " come out as they should");
}

void spec_view(ViewText* t, std::vector<SpecRow>* rows, const SpecReport& r, int chosen, bool all) {
    const auto end = [&](SpecRow row = {}) { t->end(), rows->push_back(row); };
    t->put(spec_headline(r), std::ranges::any_of(r.properties, spec_failed) || r.properties.empty() ? 5 : 1), end();
    t->put(r.checker + (r.way.empty() ? "" : ", " + r.way) + (r.counted.empty() ? "" : " \xC2\xB7 " + r.counted), 4), end();
    end();
    for (const BuildProblem& p : r.faults) {
        t->put("  " + std::string(path_base(p.path)) + ":" + std::to_string(p.line) + "  ", 4), t->put(p.message, p.severity == 1 ? 5 : 0), end();
    }
    if (!r.faults.empty()) end();
    if (r.properties.empty()) return;

    size_t wide = 0, kinds = 0;
    for (const SpecProperty& p : r.properties) wide = std::max(wide, std::min<size_t>(cells(p.name), 48)), kinds = std::max(kinds, cells(kind_word(p.kind)));
    for (size_t i = 0; i < r.properties.size(); ++i) {
        const SpecProperty& p = r.properties[i];
        const bool bad = spec_failed(p), on = static_cast<int>(i) == chosen;
        t->put(on ? "\xE2\x96\xB8 " : "  ", 3);
        t->put(bad ? "\xE2\x9C\x97 " : p.verdict == SpecProperty::kOpen ? "? " : "\xE2\x9C\x93 ", bad ? 5 : p.verdict == SpecProperty::kOpen ? 4 : 1);
        t->left(cut(p.name, 48), wide + 2);
        t->left(kind_word(p.kind), kinds + 2, 4);
        t->put(went(r, p), bad ? 5 : 0);
        if (const std::string at = place_text(r, p.at); !at.empty()) t->put("  " + at, 4);
        end({static_cast<int>(i), -1});
    }
    end();
    if (chosen < 0 || static_cast<size_t>(chosen) >= r.properties.size()) return;
    const SpecProperty& p = r.properties[static_cast<size_t>(chosen)];
    const SpecTrace* run = trace_of(r, p);
    if (!run) return;
    t->put(p.name, 3), t->put(p.verdict == SpecProperty::kShown ? ": the one found" : p.kind == SpecProperty::kAssertion ? ": a case against it" : p.kind != SpecProperty::kRun ? ": a run that breaks it" : p.missed < 0 ? ": the run of the specification that does the same" : ": as far as the specification can do the same");
    t->put(run->states.size() > 1 ? (all ? "   (every variable; a: only what changed)" : "   (what changed; a: every variable)") : "", 4), end({chosen, -1});
    for (size_t i = 0; i < run->states.size(); ++i) {
        const SpecState& s = run->states[i];
        const SpecRow row{chosen, static_cast<int>(i), s.event};
        const bool last = i + 1 == run->states.size() && p.verdict == SpecProperty::kBroken && run->back < 0 && (p.kind != SpecProperty::kRun || s.event == p.missed);
        end(row);
        t->right(std::to_string(i + 1), 4, last ? 5 : 3), t->put("  " + step_name(*run, i), last ? 5 : 0);
        if (const SpecRecord* e = event_of(r, s.event)) t->put("  " + recorded(*e), 4);
        else if (p.kind == SpecProperty::kRun && i) t->put("  not recorded", 4);
        if (const std::string at = place_text(r, s.at); !at.empty()) t->put("  " + at, 4);
        end(row);
        if (!i || all) {
            size_t w = 0;
            for (const SpecPart& v : s.vars) w = std::max(w, cells(v.name));
            const std::vector<SpecChange> now = i ? spec_changes(run->states[i - 1], s) : std::vector<SpecChange>();
            for (const SpecPart& v : s.vars) {
                const bool moved = std::ranges::any_of(now, [&](const SpecChange& c) { return c.what == v.name || c.what.starts_with(v.name + "[") || c.what.starts_with(v.name + "."); });
                t->put("      "), t->left(v.name, w + 2, 4), t->put(spec_text(v.value), moved ? 3 : 0), end(row);
            }
            continue;
        }
        const std::vector<SpecChange> now = spec_changes(run->states[i - 1], s);
        if (now.empty()) t->put("      nothing changed", 4), end(row);
        size_t w = 0;
        for (const SpecChange& c : now) w = std::max(w, cells(c.what));
        for (const SpecChange& c : now) {
            t->put("      "), t->left(c.what, w + 2, 4);
            if (!c.was.empty()) t->put(c.was + " \xE2\x86\x92 ", 4);
            t->put(c.now, 3), end(row);
        }
    }
    if (const std::string e = ending(*run); !e.empty()) end(), t->put("      " + e, 5), end();
    if (const SpecRecord* e = missed(r, p)) {
        const SpecRow row{chosen, -1, p.missed};
        end(row);
        // (A step that was done, and what is to hold after it does not: that is its state, above.)
        if (run->states.empty() || run->states.back().event != p.missed) {
            t->put("   \xE2\x9C\x97  " + (e->does.empty() ? "what is seen" : e->does), 5), t->put("  " + recorded(*e), 4), end(row);
        }
        t->put("      " + p.missing, 5), end(row);
        if (!e->said.empty()) t->put("      recorded: ", 4), t->put(cut(e->said, 160)), end(row);
        if (!r.note.empty()) t->put("      " + r.note, 4), end(row);
    }
}

std::vector<BuildProblem> spec_problems(const SpecReport& r) {
    std::vector<BuildProblem> out = r.faults;
    for (const SpecProperty& p : r.properties) {
        if (!spec_failed(p)) continue;
        BuildProblem b;
        b.path = p.at.file.empty() ? r.file : p.at.file, b.line = std::max(p.at.line, 1u), b.col = std::max(p.at.col, 1u), b.severity = 1;
        b.message = p.name + " " + went(r, p) + (p.missing.empty() ? "" : ": " + p.missing);
        out.push_back(std::move(b));
    }
    return out;
}

DiagramPage spec_page(const SpecReport& r, int property, const SpecColours& c) {
    DiagramPage page;
    if (property < 0 || static_cast<size_t>(property) >= r.properties.size()) return page;
    const SpecProperty& p = r.properties[static_cast<size_t>(property)];
    const SpecTrace* t = trace_of(r, p);
    if (!t) return page;
    const std::string file = r.file;
    page.title = "Run: " + p.name, page.heading = p.name + " " + went(r, p);
    const size_t n = t->states.size(), first = n > kMostDrawn ? n - kMostDrawn : 0;
    const bool things = std::ranges::any_of(t->states, [](const SpecState& s) { return !s.atoms.empty(); });

    const auto place = [&](DiagramNode* node, const SpecPlace& at) {
        if (at.line) node->file = at.file.empty() ? file : at.file, node->line = at.line;
    };
    if (n > 1 || !things) {
        DiagramPart part;
        part.name = "The run", part.source = "flowchart TD\n";
        for (size_t i = first; i < n; ++i) {
            const std::string id = "s" + std::to_string(i + 1);
            part.source += "    " + id + "[" + say_quoted(state_label(*t, i)) + "]\n";
            DiagramNode node;
            node.id = id, node.about = "State " + std::to_string(i + 1) + ", " + step_name(*t, i) + ":";
            for (const SpecPart& v : t->states[i].vars) node.about += " " + v.name + " = " + spec_text(v.value) + (&v == &t->states[i].vars.back() ? "" : ",");
            if (const SpecRecord* e = event_of(r, t->states[i].event); e && e->kind == SpecRecord::kLine) node.file = e->file, node.line = static_cast<u32>(e->at);
            else place(&node, t->states[i].at);
            if (things) node.into = static_cast<int>(1 + i - first);
            page.nodes.push_back(std::move(node));
        }
        const auto arrow = [&](size_t a, size_t b, const std::string& label) { part.source += "    s" + std::to_string(a + 1) + " -->" + (label.empty() ? "" : "|" + say_quoted(cut(label, 60)) + "|") + " s" + std::to_string(b + 1) + "\n"; };
        for (size_t i = first + 1; i < n; ++i) arrow(i - 1, i, t->states[i].action);
        if (t->back >= 0 || t->stays) {
            const size_t to = t->back >= 0 ? std::max(static_cast<size_t>(t->back), first) : n - 1;
            arrow(n - 1, to, t->stays ? "stays, for ever" : "again, for ever");
            part.source += "    linkStyle " + std::to_string(n - 1 - first) + " stroke:" + c.broken + ",stroke-width:2.5px\n";
        }
        std::string bad = "s" + std::to_string(n);
        if (const SpecRecord* e = missed(r, p)) {
            // (What was recorded, and has no state of its own.)
            bad = "missed";
            part.source += "    missed[" + say_quoted(cut(recorded(*e), 60) + "\n" + cut(p.missing, 60)) + "]\n    s" + std::to_string(n) + " -->|" + say_quoted("recorded, and does not fit") + "| missed\n";
            DiagramNode node;
            node.id = bad, node.about = p.missing + (e->said.empty() ? "" : "; recorded: " + e->said);
            if (e->kind == SpecRecord::kLine) node.file = e->file, node.line = static_cast<u32>(e->at);
            page.nodes.push_back(std::move(node));
        }
        if (p.verdict == SpecProperty::kBroken) part.source += "    style " + bad + " fill:" + c.broken_fill + ",stroke:" + c.broken + ",stroke-width:2.5px\n";
        part.about = r.checker + (r.way.empty() ? "" : ", " + r.way);
        if (first) part.about += "\nThe last " + std::to_string(kMostDrawn) + " of its " + std::to_string(n) + " states: t lists them all";
        page.diagrams.push_back(std::move(part));
    }
    if (things)
        for (size_t i = first; i < n; ++i) {
            const bool alone = page.diagrams.empty();
            page.diagrams.push_back({n > 1 ? "State " + std::to_string(i + 1) : p.name, atoms_source(t->states[i], i ? &t->states[i - 1] : nullptr, c), {},
                                     i ? "What is new since the state before is outlined" : "", alone ? -1 : 0});
        }

    // Every state, each variable of it, as a table.
    std::string& md = page.details;
    std::vector<std::string> vars;
    for (const SpecState& s : t->states)
        for (const SpecPart& v : s.vars)
            if (std::ranges::find(vars, v.name) == vars.end()) vars.push_back(v.name);
    md = "# " + md_escape(p.name) + "\n\n" + md_escape(went(r, p)) + "\n\n| State | Step |";
    std::string rule = "|---:|---|";
    if (p.kind == SpecProperty::kRun) md += " Recorded |", rule += "---|";
    for (const std::string& v : vars) md += " " + md_escape(v) + " |", rule += "---|";
    md += "\n" + rule + "\n";
    for (size_t i = 0; i < n; ++i) {
        md += "| " + std::to_string(i + 1) + " | " + md_escape(step_name(*t, i)) + " |";
        if (p.kind == SpecProperty::kRun) {
            const SpecRecord* e = event_of(r, t->states[i].event);
            md += " " + (e ? md_escape(recorded(*e)) : std::string()) + " |";
        }
        for (const std::string& v : vars) {
            const auto it = std::ranges::find(t->states[i].vars, v, &SpecPart::name);
            const bool moved = i && it != t->states[i].vars.end() && std::ranges::any_of(t->states[i - 1].vars, [&](const SpecPart& o) { return o.name == v && !(o.value == it->value); });
            const std::string text = it == t->states[i].vars.end() ? std::string() : md_escape(spec_text(it->value));
            md += " " + (moved && !text.empty() ? "**" + text + "**" : text) + " |";
        }
        md += "\n";
    }
    if (const std::string e = ending(*t); !e.empty()) md += "\nAfter the last state, " + e.substr(4) + ".\n";
    if (const SpecRecord* e = missed(r, p)) md += "\n" + md_escape(recorded(*e) + ": " + p.missing) + ".\n";
    return page;
}

}  // namespace blit
