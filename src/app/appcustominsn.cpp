// "Show the custom instructions" (docs/hdl.md, "Custom instructions"): what
// the project's .blit/instructions.json describes, each instruction with
// where the program built uses it and how many cycles it took in a
// simulation. The program and the dump are looked through on a worker
// (insnuse.hpp, coretrace.hpp); the description's faults go to Problems,
// and the header made from it (insn_header) is written again as the file
// is saved.
#include <SDL3/SDL.h>

#include <algorithm>
#include <shared_mutex>

#include "appinsnparts.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "coretrace.hpp"
#include "custominsn.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "insnuse.hpp"
#include "irqlatency.hpp"
#include "simrun.hpp"
#include "wavedump.hpp"
#include "waveflow.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr size_t kMostUses = 40;  // of one instruction, listed
constexpr size_t kMostBars = 11;

}  // namespace

InsnFeature::InsnFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools, WriteAccess& writes)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), writes_(writes), book_(std::make_unique<Book>()), irqs_(std::make_unique<Irqs>()) {}
InsnFeature::~InsnFeature() = default;

bool InsnFeature::busy() const { return book_->going > 0 || irqs_->going > 0 || !go_.empty(); }

std::string InsnFeature::dump(bool latency) const {
    const u64 doc = latency ? irqs_->doc : book_->doc;
    return doc && docs_.find_doc(doc) ? panels_.tab_text(doc) : "no tab";
}

// ---------------------------------------------------------------- what the two tabs share

std::string InsnFeature::project() {
    const std::string* root = workspace_.open_folder();
    if (!root) status_.notify("Open the project's folder first", 1);
    return root ? *root : std::string();
}

std::string InsnFeature::program() {
    if (!program_.empty()) return program_;
    const std::string root = project();
    const auto of = [&](const BuildTask& t) { return t.elf(root); };
    const BuildTask* c = build_.board_config();
    if (!c || of(*c).empty()) c = build_.run_config();
    if (c && !of(*c).empty()) return of(*c);
    for (const BuildTask& t : build_.build_tasks())
        if (t.config && !of(t).empty()) return of(t);
    return build_.build_program();
}

void InsnFeature::choose_program(std::function<void()> then) {
    std::vector<std::string> all = build_.build_programs(), items;
    const std::string root = project();
    for (const std::string& p : all) items.push_back(leaf(p) + "  " + (p.starts_with(root + "/") ? p.substr(root.size() + 1) : p));
    items.emplace_back("Another file\xE2\x80\xA6");
    status_.choose("The program to look in", items, [this, all, root, then = std::move(then)](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) < all.size()) return program_ = all[static_cast<size_t>(i)], then();
        status_.ask_file("A built program (ELF)", root + "/", [this, then](const std::string& p) {
            if (!p.empty()) program_ = full_path(p), then();
        });
    });
}

std::string InsnFeature::wave_open() {
    WaveView* v = hdl_tools_.wave_in_use(nullptr);
    return v ? WaveTabs::path(*v) : std::string();
}

void InsnFeature::go(const std::string& dump, u64 time) {
    go_ = dump, go_time_ = time, go_until_ = now_ns() + 30'000'000'000ull;
    panels_.show_waves(dump, true, false);
}

void InsnFeature::tick() {
    if (go_.empty()) return;
    if (now_ns() > go_until_) return go_.clear();
    for (WaveView* v : hdl_tools_.wave_views(false))
        if (WaveTabs::path(*v) == go_ && WaveTabs::shown(*v) && WaveTabs::set_cursor_time(*v, go_time_)) {
            go_.clear();
            return status_.redraw();
        }
}

void InsnFeature::choose_dump(const std::string& prompt, std::vector<std::string> first, std::function<void(size_t)> special, std::function<void(const std::string&)> picked) {
    const std::string root = project();
    if (root.empty()) return;
    tasks_.job([this, prompt, first = std::move(first), special = std::move(special), picked = std::move(picked), root, open = wave_open()](std::stop_token) -> std::function<void()> {
        std::vector<SimDump> dumps;
        if (std::string out; !is_remote(root)) dumps = sim_find_here(root, 0);
        else if (fs_run(root, sim_find_command(-1), &out, 20'000)) dumps = sim_find_read(out, -1);
        std::vector<std::string> paths, items = first;
        if (!open.empty()) paths.push_back(open), items.push_back(leaf(open) + "  open in a tab");
        for (const SimDump& d : dumps)
            if (root + "/" + d.path != open) paths.push_back(root + "/" + d.path), items.push_back(leaf(d.path) + "  " + d.path);
        items.emplace_back("Another file\xE2\x80\xA6");
        return [this, prompt, root, special, picked, n = first.size(), paths = std::move(paths), items = std::move(items)]() mutable {
            status_.choose(prompt, std::move(items), [this, root, special, picked, n, paths](int i) {
                if (i < 0) return;
                const size_t at = static_cast<size_t>(i);
                if (at < n) return special(at);
                if (at - n < paths.size()) return picked(paths[at - n]);
                status_.ask_file("A simulation's waves", root + "/", [picked](const std::string& p) {
                    if (!p.empty()) picked(full_path(p));
                });
            });
        };
    });
}

void InsnFeature::put(u64 doc, const Page& page, i64 line) {
    Doc* d = docs_.find_doc(doc);
    if (!d) return;
    d->style_bits[Page::kBad] = kInkDiagnostic << kCellInkShift;
    panels_.view_fill(doc, page.text, page.off, page.style, line, 0);
}

bool InsnFeature::key(const SDL_KeyboardEvent& k) {
    if ((k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) || !panels_.view_keys()) return false;
    return insn_key(k) || irq_key(k);
}

// ---------------------------------------------------------------- the custom instructions

void InsnFeature::show() {
    const std::string root = project();
    if (root.empty()) return;
    Book& u = *book_;
    if (u.root != root) {
        const u64 doc = u.doc, problems = u.problems, turn = u.turn;
        const int going = u.going;
        u = Book{};
        u.doc = doc, u.root = root, u.problems = problems, u.turn = turn, u.going = going;
    }
    const std::string file = root + "/" + std::string(kInsnFile);
    if (fs_kind(file) != 1) {
        // (One to begin with, in the instruction set of the program there is.)
        std::string why;
        const std::string program = this->program();
        const std::shared_ptr<const Elf> elf = program.empty() || is_remote(program) ? nullptr : Elf::read_file(program, &why);
        if (!fs_mkdirs(root + "/.blit", &why) || !fs_write(file, insn_first_text(elf ? elf->machine() : 0), &why)) return status_.notify(why, 2);
        docs_.open_file(file);
        return status_.notify("Describe the custom instructions in " + std::string(kInsnFile) + ", then show them again");
    }
    Doc* d = panels_.view_open(&u.doc, "Custom instructions");
    d->no_numbers = true;
    load();
}

void InsnFeature::load() {
    Book& u = *book_;
    const u64 turn = ++u.turn;
    ++u.going;
    fill();
    // (The waves open and read are asked as they are.)
    std::shared_ptr<const Wave> held;
    std::string on = u.on;
    if (WaveView* v = hdl_tools_.wave_in_use(nullptr); v && (on.empty() || on == WaveTabs::path(*v))) {
        on = WaveTabs::path(*v), held = WaveTabs::dump(*v);
        const std::shared_lock lock(held->mu);
        if (!held->done || !held->error.empty() || std::ranges::any_of(held->absent, [](u8 a) { return a != 0; })) held = nullptr;
    }
    tasks_.job([this, turn, root = u.root, program = program(), on, held](std::stop_token stop) mutable -> std::function<void()> {
        Book n;
        n.book = insn_book_of(root);
        if (!n.book) n.book = std::make_shared<const InsnBook>();
        n.program = program;
        std::shared_ptr<const Elf> elf;
        if (program.empty()) n.program_why = "no program is built: p chooses one";
        else if (elf = insn_program(program, stop, &n.program_why); elf) {
            const AddrSource source(elf);
            n.machine = elf->machine();
            n.uses = insn_uses(*n.book, *elf, &source), n.program_why = n.uses.why;
        }
        if (on.empty() && !is_remote(root))
            if (const std::vector<SimDump> dumps = sim_find_here(root, 0); !dumps.empty()) on = root + "/" + dumps.front().path;
        n.dump = on;
        std::shared_ptr<const Wave> w = held;
        if (on.empty()) n.dump_why = "no simulation's waves are in the project: t chooses some";
        else if (!w) w = wave_dump_read(on, stop, &n.dump_why);
        if (w) {
            const std::shared_lock lock(w->mu);
            const CodeAt code = elf ? CodeAt([&](u64 at) { return insn_code_at(*elf, at); }) : CodeAt();
            const bool little = !elf || elf->little();
            std::vector<CoreWatch> watches;
            (void)core_watches(*w, n.book->watches(), &watches, &n.watch_why);
            for (CoreWatch& c : watches) n.timings.push_back(insn_timing(*w, *n.book, c, n.machine, little, code, w->start, w->end, [&] { return stop.stop_requested(); }));
            // A pipeline's stages, where the project names them ("Show the pipeline diagram from the waves").
            if (std::string spec; fs_read(parent_of(on) + "/.blit/pipeline.txt", &spec) || fs_read(root + "/.blit/pipeline.txt", &spec)) {
                WavePipeSpec p;
                std::string why;
                if (wave_pipe_spec(*w, spec, &p, &why)) n.timings.push_back(insn_timing(*n.book, wave_pipe(*w, p, w->start, w->end), n.machine, little, code));
                else if (n.watch_why.empty()) n.watch_why = ".blit/pipeline.txt: " + why;
            }
            for (const InsnTiming& t : n.timings) {
                std::vector<std::string>& said = n.longest.emplace_back(n.book->insns().size());
                for (const auto& [i, times] : t.insns) said[i] = w->time_text(times.most_at);
            }
        }
        return [this, turn, n = std::move(n)]() mutable {
            Book& v = *book_;
            --v.going;
            if (turn != v.turn) return;
            v.book = n.book, v.program = n.program, v.program_why = n.program_why, v.machine = n.machine, v.uses = std::move(n.uses);
            v.dump = n.dump, v.dump_why = n.dump_why, v.watch_why = n.watch_why, v.timings = std::move(n.timings), v.longest = std::move(n.longest);
            faults();
            fill();
            status_.redraw();
        };
    });
}

// What is wrong in the description, in Problems.
void InsnFeature::faults() {
    Book& u = *book_;
    std::vector<BuildProblem> found;
    if (u.book)
        for (const InsnFault& f : u.book->faults()) {
            BuildProblem p;
            p.path = u.root + "/" + std::string(kInsnFile), p.line = f.line, p.severity = f.error ? 1 : 2, p.message = f.says, p.code = "instructions";
            found.push_back(std::move(p));
        }
    if (!found.empty() || u.problems) panels_.problems(&u.problems, "Custom instructions", std::move(found));
}

void InsnFeature::saved(const std::string& path) {
    const std::string* root = workspace_.open_folder();
    if (!root) return;
    if (path == *root + "/" + std::string(kIrqFile)) return irqs_->doc && panels_.tab_open(irqs_->doc) ? irq_load() : void();
    if (path != *root + "/" + std::string(kInsnFile)) return;
    Book& u = *book_;
    if (u.root != *root) u.root = *root, u.on.clear();
    u.book = insn_book_of(*root);
    faults();
    if (u.book && !u.book->header().empty()) (void)write_header(false);
    if (u.doc && panels_.tab_open(u.doc)) load();
}

bool InsnFeature::write_header(bool asked) {
    Book& u = *book_;
    if (!u.book) return false;
    if (std::ranges::any_of(u.book->faults(), &InsnFault::error)) return status_.notify("Not written while " + std::string(kInsnFile) + " has faults: they are in Problems", 1), false;
    if (u.book->insns().empty()) return asked ? status_.notify("No instruction is described yet", 1) : void(), false;
    const std::string path = u.root + "/" + u.book->header();
    const std::string text = insn_header(*u.book);
    // (Written again by itself as the description is saved: one that is not as
    // blit wrote it is then left, and said, never a question in the way of a save.)
    if (std::string was; !asked && fs_kind(path) == 1 && (!fs_read(path, &was) || (file_seal_origin(was) != FileOrigin::kOurs && file_unsealed(was) != text)))
        return status_.notify(u.book->header() + " is not as blit wrote it, so it was left: \"Show the custom instructions\", w asks and writes it", 1), false;
    std::string why;
    switch (writes_.write_files("the custom instructions' header", {FileWrite::generated(path, text)}, &why)) {
        case WriteAccess::kLeft: return false;
        case WriteAccess::kFailed: return status_.notify("Not written: " + why, 2), false;
        case WriteAccess::kSame: return asked ? status_.notify(u.book->header() + " is as the instructions are") : void(), true;
        case WriteAccess::kWrote: break;
    }
    status_.notify("Written: " + u.book->header());
    if (asked) docs_.open_file(path);
    return true;
}

void InsnFeature::fill(i64 line) {
    Book& u = *book_;
    if (!u.doc || !docs_.find_doc(u.doc)) return;
    Page p;
    using Line = Page::Line;
    const std::string file = u.root + "/" + std::string(kInsnFile);
    p.add("Custom instructions", Page::kAccent);
    p.line_of(" \xC2\xB7 " + std::string(kInsnFile), Page::kMuted, Page::place(file, 1));
    p.line_of("Enter goes to what a line names, e edits the description, w writes its C header", Page::kMuted);
    p.line_of("p chooses the program, t the waves, r reads both again", Page::kMuted);
    p.end();
    if (!u.book) {
        p.line_of(u.going ? "Reading\xE2\x80\xA6" : "Nothing is read yet", Page::kMuted);
        u.lines = p.lines;
        return put(u.doc, p, line);
    }
    // What was looked at.
    const std::string program = leaf(u.program), dump = leaf(u.dump);
    p.add(column("Program", 10));
    if (!u.program_why.empty()) p.line_of((program.empty() ? "" : program + ": ") + u.program_why, Page::kMuted);
    else p.add(program, Page::kAccent), p.line_of(" \xC2\xB7 " + many(u.uses.count, "instruction", "instructions") + ", " + std::to_string(u.uses.uses.size()) + " of them custom", Page::kMuted);
    p.add(column("Waves", 10));
    if (!u.dump_why.empty()) p.line_of((dump.empty() ? "" : dump + ": ") + u.dump_why, Page::kMuted);
    else if (u.timings.empty()) p.add(dump, Page::kAccent), p.line_of(u.watch_why.empty() ? std::string(" \xC2\xB7 no signals in it that blit knows an instruction by: \"watch\" names them") : std::string(), Page::kMuted);
    else {
        p.add(dump, Page::kAccent);
        for (size_t i = 0; i < u.timings.size(); ++i) p.add((i ? "; " : " \xC2\xB7 ") + u.timings[i].name + (u.timings[i].scope.empty() ? "" : " in " + u.timings[i].scope) + ", " + many(u.timings[i].cycles, "cycle", "cycles"), Page::kMuted);
        p.end();
    }
    if (!u.watch_why.empty()) p.line_of(column("", 10) + u.watch_why, Page::kBad);
    if (u.going) p.line_of(column("", 10) + "looking through them again\xE2\x80\xA6", Page::kMuted);
    for (const InsnFault& f : u.book->faults()) p.line_of(column("", 10) + "line " + std::to_string(f.line) + ": " + f.says, f.error ? Page::kBad : Page::kMuted, Page::place(file, f.line));
    for (u32 n = 0; n < u.book->insns().size(); ++n) {
        const CustomInsn& c = u.book->insns()[n];
        const Line here = Page::place(file, c.line);
        p.end();
        p.add(c.syntax, Page::kAccent), p.line_of(" \xC2\xB7 " + c.set->title + (c.says.empty() ? "" : " \xC2\xB7 " + c.says), Page::kMuted, here);
        p.line_of("  " + c.encoding, Page::kPlain, here);
        std::vector<const InsnUse*> uses;
        for (const InsnUse& x : u.uses.uses)
            if (x.insn == n) uses.push_back(&x);
        if (u.program_why.empty() && u.machine && c.set->machine != u.machine) {
            p.line_of("  for another processor than " + program + "'s", Page::kMuted);
            continue;
        }
        // Its cycles.
        const bool ran = std::ranges::any_of(u.timings, [&](const InsnTiming& t) { return t.insns.contains(n); });
        if (!u.timings.empty() && !ran) p.line_of("  it did not run in " + dump, Page::kMuted);
        for (size_t t = 0; t < u.timings.size(); ++t) {
            const InsnTiming& timing = u.timings[t];
            const auto of = timing.insns.find(n);
            if (of == timing.insns.end()) continue;
            const InsnTimes& x = of->second;
            const Page::Line longest = Page::moment(u.dump, x.most_at);
            p.add("  " + timing.name + ": ran " + many(x.count, "time", "times") + ", ");
            const std::string range = x.least == x.most ? many(x.least, "cycle", "cycles") : std::to_string(x.least) + " to " + std::to_string(x.most) + " cycles, " + std::to_string(x.median()) + " at the median";
            p.add(range, Page::kAccent);
            p.line_of(timing.spans ? "" : ", from the end of the one before it", Page::kMuted, longest);
            if (x.took.size() > 1) {
                std::vector<std::pair<u64, u64>> bars(x.took.begin(), x.took.end());
                const u64 most = std::ranges::max(bars, {}, &std::pair<u64, u64>::second).second;
                // (Many lengths: the commonest, and the longest.)
                const std::pair<u64, u64> last = bars.back();
                bars.pop_back();
                std::ranges::stable_sort(bars, std::greater<>(), &std::pair<u64, u64>::second);
                const size_t left = bars.size() > kMostBars ? bars.size() - kMostBars : 0;
                bars.resize(bars.size() - left);
                bars.push_back(last);
                std::ranges::sort(bars);
                for (const auto& [cycles, k] : bars) p.add("    " + number_column(cycles, 5) + bar(k, most, 30), Page::kPlain), p.line_of(" " + std::to_string(k), Page::kMuted, longest);
                if (left) p.line_of("           and " + many(left, "other length", "other lengths"), Page::kMuted);
                p.line_of("    the longest began at " + u.longest[t][n], Page::kMuted, longest);
            }
        }
        // Its uses.
        if (u.program_why.empty()) p.line_of(uses.empty() ? "  " + program + " does not use it" : "  " + many(uses.size(), "use", "uses") + " in " + program, uses.empty() ? Page::kMuted : Page::kPlain);
        size_t functions = 0, places = 0;
        const auto function = [](const InsnUse& x) { return x.function + (x.into ? "+" + hex_u64(x.into) : ""); };
        const auto place = [](const InsnUse& x) { return x.path.empty() ? std::string() : leaf(x.path) + ":" + std::to_string(x.line); };
        for (size_t i = 0; i < std::min(uses.size(), kMostUses); ++i) functions = std::max(functions, function(*uses[i]).size()), places = std::max(places, place(*uses[i]).size());
        for (size_t i = 0; i < std::min(uses.size(), kMostUses); ++i) {
            const InsnUse& x = *uses[i];
            const Line at = Page::place(source_path(u.root, x.path), x.line);
            p.add("    " + hex_u64(x.addr, 8).substr(2) + "  ", Page::kMuted);
            p.add(column(function(x), functions));
            p.add(column(place(x), places), Page::kMuted);
            p.add(c.text(x.word, x.addr));
            // (Where the waves say the address: that use's own cycles.)
            for (const InsnTiming& t : u.timings)
                if (const auto own = t.at.find({n, x.addr}); own != t.at.end()) {
                    p.add("  " + many(own->second.count, "time", "times") + ", " + (own->second.least == own->second.most ? std::to_string(own->second.most) : std::to_string(own->second.least) + " to " + std::to_string(own->second.most)) + " cycles", Page::kMuted);
                    break;
                }
            p.end(at);
        }
        if (uses.size() > kMostUses) p.line_of("    and " + std::to_string(uses.size() - kMostUses) + " more", Page::kMuted);
    }
    u.lines = p.lines;
    put(u.doc, p, line);
}

bool InsnFeature::insn_key(const SDL_KeyboardEvent& k) {
    Book& u = *book_;
    if (!u.doc || docs_.front_id() != u.doc) return false;
    const u64 at = docs_.front_cursor_line();
    const auto took = [&] { panels_.key_taken(); };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            if (at >= u.lines.size()) return false;
            const Page::Line l = u.lines[at];
            took();
            if (!l.dump.empty()) return go(l.dump, l.time), true;
            if (!l.path.empty()) return void(docs_.open_place(l.path, l.at, 0)), true;
            return true;
        }
        case SDLK_E: return took(), void(docs_.open_file(u.root + "/" + std::string(kInsnFile))), true;
        case SDLK_R: return took(), load(), true;
        case SDLK_P: return took(), choose_program([this] { load(); }), true;
        case SDLK_T:
            took();
            choose_dump("The waves its cycles are read from", {}, {}, [this](const std::string& p) { book_->on = p, load(); });
            return true;
        case SDLK_W:
            took();
            if (u.book && u.book->header().empty()) return status_.notify("Say where, in " + std::string(kInsnFile) + ": \"header\": \"src/custom_insns.h\"", 1), true;
            (void)write_header(true);
            return true;
        default: return false;
    }
}

}  // namespace blit
