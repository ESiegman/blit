// "Show the interrupt latency" (docs/hdl.md, "Interrupt latency"): for each
// interrupt that the project's .blit/interrupts.json names, the cycles from
// its request to its handler's first instruction, in one simulation or many
// (a folder of dumps, or those the last regression left), and how much of
// that was waiting for a bus. Each dump is read and measured on a worker
// of its own (irqlatency.hpp), a few at once, the page filled as they end.
#include <algorithm>
#include <shared_mutex>
#include <utility>

#include "appinsnparts.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "irqlatency.hpp"
#include "simrun.hpp"
#include "svregress.hpp"
#include "wavedump.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr size_t kAtOnce = 3;      // dumps, each held whole while it is measured
constexpr size_t kMostRuns = 5000;
constexpr size_t kFoundRuns = 200;  // (of a regression's, unasked: the newest is what matters)
constexpr size_t kLongest = 10;

// The dumps that the newest regression to have left any did.
std::vector<std::string> regression_dumps(const std::string& root, std::string* name) {
    std::vector<std::string> runs;
    for (const FsEntry& e : fs_list(root + "/.blit/regress"))
        if (!e.dir && e.name.ends_with(".json")) runs.push_back(root + "/.blit/regress/" + e.name);
    std::ranges::sort(runs, std::greater<>());
    for (const std::string& p : runs) {
        std::string text;
        RegressRun r;
        if (!fs_read(p, &text, 16u << 20) || !regress_run_read(text, &r)) continue;
        std::vector<std::string> found;
        for (const RegressJob& j : r.jobs)
            if (j.log.ends_with(".log"))
                for (std::string& f : files_under(j.log.substr(0, j.log.size() - 4), {".vcd", ".fst"}, 3, kMostRuns)) found.push_back(std::move(f));
        if (found.empty()) continue;
        *name = "the regression " + r.name + " of " + r.started;
        std::ranges::sort(found);
        found.erase(std::unique(found.begin(), found.end()), found.end());
        return found;
    }
    return {};
}

IrqProgram program_of(const std::shared_ptr<const Elf>& elf) {
    IrqProgram p;
    if (!elf) return p;
    p.address = [elf](const std::string& name, u64* addr) {
        for (const ElfSymbol& s : elf->symbols())
            if (s.name == name) return *addr = s.value, true;
        return false;
    };
    p.function = [elf](u64 addr) {
        u64 into = 0;
        const ElfSymbol* s = elf->function_at(addr, &into);
        return !s ? hex_u64(addr) : std::string(s->name) + (into ? "+" + hex_u64(into) : "");
    };
    return p;
}

}  // namespace

void InsnFeature::latency() {
    const std::string root = project();
    if (root.empty()) return;
    Irqs& u = *irqs_;
    if (u.root != root) u.root = root, u.on.clear();
    const std::string file = root + "/" + std::string(kIrqFile);
    if (fs_kind(file) != 1) {
        // (One to begin with, from the signals in the waves open and the program's functions.)
        std::vector<std::string> functions;
        std::string why;
        if (const std::string program = this->program(); !program.empty() && !is_remote(program))
            if (const std::shared_ptr<const Elf> elf = Elf::read_file(program, &why))
                for (const ElfSymbol& s : elf->symbols())
                    if (s.type == 2) functions.emplace_back(s.name);
        std::string text;
        if (WaveView* v = hdl_tools_.wave_in_use(nullptr)) {
            const std::shared_ptr<const Wave> w = WaveTabs::dump(*v);
            const std::shared_lock lock(w->mu);
            text = irq_spec_guess(w.get(), functions);
        } else text = irq_spec_guess(nullptr, functions);
        if (!fs_mkdirs(root + "/.blit", &why) || !fs_write(file, text, &why)) return status_.notify(why, 2);
        docs_.open_file(file);
        return status_.notify("Say which signals ask for the interrupts in " + std::string(kIrqFile) + ", then show their latency again");
    }
    Doc* d = panels_.view_open(&u.doc, "Interrupt latency");
    d->no_numbers = true;
    irq_load();
}

void InsnFeature::irq_load() {
    Irqs& u = *irqs_;
    const u64 turn = ++u.turn;
    ++u.going;
    irq_fill();
    tasks_.job([this, turn, root = u.root, program = program(), on = u.on, open = wave_open()](std::stop_token stop) -> std::function<void()> {
        auto n = std::make_shared<IrqWork>();
        std::string text;
        if (!fs_read(root + "/" + std::string(kIrqFile), &text)) n->why = std::string(kIrqFile) + " could not be read";
        else (void)irq_spec_read(text, &n->spec, &n->why);
        if (n->why.empty()) {
            std::string why;  // (a program is needed only for a handler by name, and that is said there)
            if (!program.empty()) n->elf = insn_program(program, stop, &why);
            // Which runs: those chosen, those the file names, the last
            // regression's, else one dump.
            std::string from = !on.empty() ? on : n->spec.runs.empty() ? "" : source_path(root, n->spec.runs);
            if (!from.empty()) {
                n->from = from.starts_with(root + "/") ? from.substr(root.size() + 1) : from;
                if (fs_kind(from) == 2) n->runs = files_under(from, {".vcd", ".fst"}, 6, kMostRuns);
                else if (fs_kind(from) == 1) n->runs.push_back(from);
                std::ranges::sort(n->runs);
                if (n->runs.empty()) n->why = "no .vcd or .fst is at " + n->from + ": f chooses the runs";
            } else {
                if (!is_remote(root)) n->runs = regression_dumps(root, &n->from);
                if (n->runs.size() > kFoundRuns) n->runs.resize(kFoundRuns);
                if (n->runs.empty()) {
                    if (!open.empty()) n->runs.push_back(open);
                    else if (!is_remote(root))
                        if (const std::vector<SimDump> dumps = sim_find_here(root, 0); !dumps.empty()) n->runs.push_back(root + "/" + dumps.front().path);
                    if (!n->runs.empty()) n->from = leaf(n->runs.front());
                }
                if (n->runs.empty()) n->why = "no simulation's waves are in the project: f chooses some, or a folder of them";
            }
        }
        return [this, turn, n] {
            Irqs& v = *irqs_;
            --v.going;
            if (turn != v.turn) return;
            v.work = n, v.next = v.done = 0;
            v.runs.assign(n->runs.size(), {});
            irq_fill();
            for (size_t i = 0; i < kAtOnce; ++i) irq_next(turn);
            status_.redraw();
        };
    });
}

void InsnFeature::irq_next(u64 turn) {
    Irqs& u = *irqs_;
    if (turn != u.turn || u.next >= u.runs.size()) return;
    const size_t at = u.next++;
    ++u.going;
    std::shared_ptr<const Wave> held;
    const std::string path = u.work->runs[at];
    if (WaveView* v = hdl_tools_.wave_in_use(nullptr); v && path == WaveTabs::path(*v)) {
        held = WaveTabs::dump(*v);
        const std::shared_lock lock(held->mu);
        if (!held->done || !held->error.empty() || std::ranges::any_of(held->absent, [](u8 a) { return a != 0; })) held = nullptr;
    }
    tasks_.job([this, turn, at, path, work = u.work, w = std::move(held)](std::stop_token stop) mutable -> std::function<void()> {
        IrqRun run;
        if (!w) w = wave_dump_read(path, stop, &run.why);
        if (w) {
            const std::shared_lock lock(w->mu);
            run = irq_measure(*w, work->spec, program_of(work->elf), [&] { return stop.stop_requested(); });
        }
        run.path = path;
        for (IrqHit& h : run.hits) h.run = static_cast<u32>(at);
        return [this, turn, at, run = std::move(run)]() mutable {
            Irqs& v = *irqs_;
            --v.going;
            if (turn != v.turn) return;
            v.runs[at] = std::move(run), ++v.done;
            irq_next(turn);
            const Doc* d = docs_.find_doc(v.doc);
            irq_fill(d && docs_.front_id() == v.doc ? static_cast<i64>(docs_.front_cursor_line()) : -1);
            status_.redraw();
        };
    });
}

void InsnFeature::irq_fill(i64 line) {
    Irqs& u = *irqs_;
    if (!u.doc || !docs_.find_doc(u.doc)) return;
    Page p;
    const std::string file = u.root + "/" + std::string(kIrqFile);
    p.add("Interrupt latency", Page::kAccent), p.line_of(" \xC2\xB7 " + std::string(kIrqFile), Page::kMuted, Page::place(file, 1));
    p.line_of("Enter shows an interrupt in its run's waves, e edits which are measured", Page::kMuted);
    p.line_of("f chooses the runs, p the program its handlers are in, r measures them again", Page::kMuted);
    p.end();
    const auto finish = [&] { u.lines = p.lines, put(u.doc, p, line); };
    if (!u.work) return p.line_of("Reading\xE2\x80\xA6", Page::kMuted), finish();
    const IrqWork& work = *u.work;
    std::vector<BuildProblem> found;
    const auto problem = [&](u32 at, u8 severity, std::string says) {
        BuildProblem b;
        b.path = file, b.line = std::max(at, 1u), b.severity = severity, b.message = std::move(says), b.code = "interrupts";
        found.push_back(std::move(b));
    };
    const bool measured = u.done == u.runs.size();
    const auto problems = [&] {
        if ((measured || !work.why.empty()) && (!found.empty() || u.problems)) panels_.problems(&u.problems, "Interrupt latency", std::move(found));
    };
    if (!work.why.empty()) {
        p.line_of(work.why, Page::kBad, Page::place(file, 1));
        if (work.why.starts_with("line ")) problem(static_cast<u32>(std::strtoul(work.why.c_str() + 5, nullptr, 10)), 1, work.why);
        problems();
        return finish();
    }
    // The runs.
    std::vector<size_t> failed;
    const IrqRun* first = nullptr;
    u64 cycles = 0;
    for (size_t i = 0; i < u.runs.size(); ++i) {
        const IrqRun& r = u.runs[i];
        if (r.path.empty()) continue;
        cycles += r.cycles;
        if (!r.why.empty()) failed.push_back(i);
        else if (!first) first = &r;
    }
    p.add(column("Runs", 10)), p.add(many(u.runs.size(), "simulation", "simulations"), Page::kAccent);
    p.add(" from " + work.from, Page::kMuted);
    if (!measured) p.add(", " + std::to_string(u.done) + " measured so far\xE2\x80\xA6", Page::kAccent);
    p.line_of(cycles ? ", " + many(cycles, "cycle", "cycles") : "", Page::kMuted);
    if (first) {
        p.add(column("Core", 10)), p.add(first->core), p.line_of(" \xC2\xB7 cycles of " + first->clock, Page::kMuted);
        p.add(column("Buses", 10));
        std::string names;
        for (const std::string& b : first->buses) names += (names.empty() ? "" : ", ") + b;
        p.line_of(names.empty() ? "none found by its signals: \"buses\" names them" : names, names.empty() ? Page::kMuted : Page::kPlain);
    }
    for (size_t i = 0; i < std::min<size_t>(failed.size(), 5); ++i) p.line_of(column("", 10) + leaf(u.runs[failed[i]].path) + ": " + u.runs[failed[i]].why, Page::kBad, Page::moment(u.runs[failed[i]].path, 0));
    if (failed.size() > 5) p.line_of(column("", 10) + "and " + std::to_string(failed.size() - 5) + " more that could not be measured", Page::kBad);
    if (measured && !u.runs.empty() && failed.size() == u.runs.size()) problem(1, 1, u.runs[failed.front()].why);

    for (u32 n = 0; n < work.spec.interrupts.size() && first; ++n) {
        const IrqSpec::Interrupt& is = work.spec.interrupts[n];
        const IrqTotal t = irq_total(u.runs, n, is.most, kLongest);
        p.end();
        p.add(is.name, Page::kAccent);
        p.line_of(" \xC2\xB7 " + is.request + " to " + (is.handler.empty() ? "the first instruction of any handler" : is.handler) + (is.most ? ", within " + many(is.most, "cycle", "cycles") : ""), Page::kMuted, Page::place(file, is.line));
        p.add("  requested " + many(t.requests, "time", "times") + " in " + many(t.runs, "run", "runs") + ", measured " + many(t.all.count, "time", "times"));
        // (Asked for again before it was handled: served together.)
        if (const u64 together = t.requests - t.unserved - t.all.count; t.requests >= t.unserved + t.all.count && together) p.add(", " + std::to_string(together) + " served with the one before");
        p.end();
        if (t.unserved) {
            const std::string says = many(t.unserved, "run ended", "runs ended") + " before its handler began";
            p.line_of("  " + says, Page::kBad, Page::place(file, is.line));
            problem(is.line, 2, is.name + ": " + says);
        }
        if (!t.all.count) continue;
        if (t.all.over) {
            const std::string says = many(t.all.over, "of them took", "of them took") + " more than " + many(is.most, "cycle", "cycles");
            p.line_of("  " + says, Page::kBad, Page::moment(u.runs[t.longest.front()->run].path, t.longest.front()->at));
            problem(is.line, 1, is.name + ": " + std::to_string(t.all.over) + " of " + std::to_string(t.all.count) + " took more than " + many(is.most, "cycle", "cycles") + ", the longest " + std::to_string(t.all.most) + " (" + leaf(u.runs[t.longest.front()->run].path) + ")");
        }
        p.end();
        // How they are spread, and by what they waited for.
        p.line_of("  " + column("cycles", 34) + column(" count", 6) + column(" least", 6) + column("median", 6) + column("   99%", 6) + "  most", Page::kMuted);
        const auto row = [&](const char* name, const IrqSpread& s, u8 style) {
            if (!s.count) return;
            p.add("  " + column(name, 34), style);
            p.add(number_column(s.count, 6), Page::kMuted), p.add(number_column(s.least, 6)), p.add(number_column(s.median, 6)), p.add(number_column(s.p99, 6));
            std::string most = number_column(s.most, 6);
            most.resize(most.size() - 2);
            p.line_of(most, Page::kAccent);
        };
        row("all of them", t.all, Page::kPlain);
        row("waited for no bus", t.quiet, Page::kMuted);
        row("waited for a bus", t.waited, Page::kMuted);
        row("waited while another bus asked too", t.contended, Page::kMuted);
        if (t.bars.size() > 1) {
            p.end();
            u64 most = 0;
            for (const auto& [_, k] : t.bars) most = std::max(most, k);
            std::vector<std::string> names;
            size_t wide = 0;
            for (const auto& [range, _] : t.bars) names.push_back(range.first == range.second ? std::to_string(range.first) : std::to_string(range.first) + " to " + std::to_string(range.second)), wide = std::max(wide, names.back().size());
            for (size_t i = 0; i < t.bars.size(); ++i) {
                p.add("  " + std::string(wide - names[i].size(), ' ') + names[i] + "  ", Page::kMuted);
                p.add(bar(t.bars[i].second, most, 40), is.most && t.bars[i].first.first > is.most ? Page::kBad : Page::kPlain);
                p.line_of(t.bars[i].second ? " " + std::to_string(t.bars[i].second) : "", Page::kMuted);
            }
        }
        if (!t.buses.empty()) {
            p.end();
            u32 wide = 3;
            for (const IrqBus& b : t.buses) wide = std::max(wide, width_of(b.name));
            for (const IrqBus& b : t.buses) {
                p.add("  " + column(b.name, wide));
                p.add("waited for by " + many(b.waited, "interrupt", "interrupts") + ", " + many(b.cycles, "cycle", "cycles") + " in all, at most " + std::to_string(b.worst) + " in one");
                if (b.others) {
                    // (By whom, the most first.)
                    std::vector<std::pair<std::string, u64>> by(b.beside.begin(), b.beside.end());
                    std::ranges::stable_sort(by, std::greater<>(), &std::pair<std::string, u64>::second);
                    p.end();
                    p.add("  " + column("", wide) + std::to_string(b.others) + " of them while " + by.front().first + " asked too", Page::kAccent);
                }
                p.end();
            }
        }
        p.end();
        p.line_of("  The longest", Page::kMuted);
        u32 runs = 3, during = 6;
        for (const IrqHit* h : t.longest) runs = std::max(runs, width_of(leaf(u.runs[h->run].path))), during = std::max(during, width_of(h->during));
        for (const IrqHit* h : t.longest) {
            const IrqRun& r = u.runs[h->run];
            p.add("  " + number_column(h->cycles, 6), is.most && h->cycles > is.most ? Page::kBad : Page::kAccent);
            p.add(column(leaf(r.path), runs)), p.add(column(h->during, during), Page::kMuted);
            std::string says;
            if (h->taken) says = "entered a handler after " + std::to_string(h->taken);
            for (size_t b = 0; b < h->waits.size(); ++b)
                if (h->waits[b].cycles) says += (says.empty() ? "" : ", ") + std::to_string(h->waits[b].cycles) + " waiting for " + r.buses[b];
            p.line_of(says, Page::kMuted, Page::moment(r.path, h->at));
        }
    }
    problems();
    finish();
}

void InsnFeature::irq_choose() {
    choose_dump("The runs to measure", {"What the project says, or the last regression left", "A folder of dumps\xE2\x80\xA6"},
                [this](size_t i) {
                    if (i == 0) return irqs_->on.clear(), irq_load();
                    status_.ask_folder("A folder with a dump of each run", irqs_->root + "/", [this](const std::string& p) {
                        if (!p.empty()) irqs_->on = full_path(p), irq_load();
                    });
                },
                [this](const std::string& p) { irqs_->on = p, irq_load(); });
}

bool InsnFeature::irq_key(const SDL_KeyboardEvent& k) {
    Irqs& u = *irqs_;
    if (!u.doc || docs_.front_id() != u.doc) return false;
    const auto took = [&] { panels_.key_taken(); };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            const u64 at = docs_.front_cursor_line();
            if (at >= u.lines.size()) return false;
            const Page::Line l = u.lines[at];
            took();
            if (!l.dump.empty()) return go(l.dump, l.time), true;
            if (!l.path.empty()) return void(docs_.open_place(l.path, l.at, 0)), true;
            return true;
        }
        case SDLK_E: return took(), void(docs_.open_file(u.root + "/" + std::string(kIrqFile))), true;
        case SDLK_P: return took(), choose_program([this] { irq_load(); }), true;
        case SDLK_F: return took(), irq_choose(), true;
        case SDLK_R: return took(), irq_load(), true;
        default: return false;
    }
}

}  // namespace blit
