// An FPGA's block RAM. "Put the program in the bitstream's block RAM" builds
// the program (the board's memory.build, else as a flash does), has the
// tool that knows the design put it into a copy of the finished bitstream
// (bram.hpp: .blit/bram/), and loads that as "Program the FPGA (SRAM)" or
// "Program the FPGA's flash" would (appflash.cpp: its cable borrowed from
// whoever has it). And a memory's text file as rows (memtext.hpp): a tab
// that follows the file's own, whose words are changed in that file's text,
// one undo step each; its instructions are the toolchain's objdump's
// (rawdisasm.hpp), for the processor the board's program says, else one chosen.
#include "appbram.hpp"

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include <optional>
#include <random>
#include <vector>

#include "amount.hpp"
#include "bram.hpp"
#include "build.hpp"
#include "calc.hpp"
#include "custominsn.hpp"
#include "doc.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "memtext.hpp"
#include "rawdisasm.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

struct BramFeature::View {
    u64 tab = 0, doc = 0;  // the rows' tab, and the file's
    std::string name, path;
    u64 rev = ~0ull;       // the file's text as last read
    MemText text;
    std::optional<MemForm> form;  // (chosen with f)
    std::optional<u64> base;      // (typed, else the program's)
    u64 base_found = 0;
    CodeKind kind;
    bool kind_chosen = false;     // (with a: not looked for in the board's program again)
    bool none = false;            // no instructions wanted
    std::string why;              // why there are none
    // The instructions, and the words they are of: a word changed since has none.
    std::map<u64, std::string> code;
    std::vector<MemWord> code_words;
    u64 code_base = 0;
    bool wants = false, reading = false;
    std::vector<i64> lines;       // each line's word
    i64 go = -1;                  // the word to put the cursor on
    bool wrong = false;           // the text could not be read
};

struct BramFeature::Ui {
    std::vector<std::unique_ptr<View>> views;
    int replacing = 0;
    View* view(u64 tab) {
        for (const auto& v : views)
            if (v->tab == tab) return v.get();
        return nullptr;
    }
};

BramFeature::BramFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, BoardAccess& board)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), board_(board), ui_(std::make_unique<Ui>()) {}
BramFeature::~BramFeature() = default;

bool BramFeature::busy() const {
    return ui_->replacing || std::ranges::any_of(ui_->views, [](const auto& v) { return v->reading; });
}

// ---------------------------------------------------------------- the program replaced

// The program a run configuration's board runs, from the folder: its elf,
// else what the configuration runs.
std::string BramFeature::program_of(const BuildTask& c) const {
    if (!c.board.memory.program.empty()) return c.board.memory.program;
    if (!c.board.elf.empty()) return c.board.elf;
    const std::string root = workspace_.build_root();
    return c.program.starts_with(root + "/") ? c.program.substr(root.size() + 1) : c.program;
}

void BramFeature::replace(Then then) {
    if (then != Then::kNothing && !status_.hardware_armed(then == Then::kLoad ? "load the FPGA" : "write the FPGA's flash")) return;
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open a folder first");
    if (ui_->replacing) return status_.notify("The program is being put in the block RAM already");
    if (!build_.built_for(root)) return build_.when_built([this, then] { replace(then); });
    const BuildTask* found = build_.board_config();
    if (!found) return status_.notify("No run configuration has a board: its \"board\" in .blit/run.json says which program and design (docs/fpga.md, \"A new program without place and route\")", 1);
    BuildTask c = *found;
    if (!c.board.memory.build.empty()) c.before = c.board.memory.build;
    build_.build_first("the block RAM's new contents", [this, c, then] { run(c, then); }, &c);
}

void BramFeature::run(const BuildTask& c, Then then) {
    if (ui_->replacing) return;
    ++ui_->replacing;
    const std::string root = workspace_.build_root(), doing = "Putting " + std::string(path_base(program_of(c))) + " in the block RAM\xE2\x80\xA6";
    status_.notify(doing);
    tasks_.job([this, c, then, root, doing, program = program_of(c)](std::stop_token stop) -> std::function<void()> {
        const auto from = std::chrono::steady_clock::now();
        BramDone d = bram_replace(root, c.board, program, stop);
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
        return [this, c, then, d = std::move(d), doing, took] {
            --ui_->replacing;
            status_.unnotify(doing);
            if (!d.choices.empty()) {  // (an .mmi of several memories: which, for this time)
                return status_.choose("Which memory has the program? (board.memory.instance keeps it)", d.choices, [this, c, then, all = d.choices](int i) {
                    if (i < 0) return;
                    BuildTask again = c;
                    again.board.memory.instance = all[static_cast<size_t>(i)];
                    run(again, then);
                });
            }
            if (!d.why.empty()) return status_.notify(d.why, 1, d.output.empty() ? std::string() : d.why + "\n" + d.output);
            status_.notify(d.said + ", in " + time_text(took * 1e9) + (then == Then::kNothing ? ": " + d.made : ""));
            if (then == Then::kNothing) return;
            BuildTask load = c;
            load.config = true;  // (its image is made: nothing is built first)
            load.board.bitstream = d.made;
            board_.fpga_load(load, then == Then::kFlash);
        };
    });
}

// Random words for a design's $readmemh, so that its memory can be found
// again in the placed design.
void BramFeature::placeholder() {
    const std::string root = workspace_.work_root();
    status_.ask("A memory file to place a design with: its name, a word's bits, how many words", "bram.mem 32 2048", [this, root](const std::string& typed) {
        std::vector<std::string> w;
        for (const std::string_view s : str_split(typed, ' '))
            if (!s.empty()) w.emplace_back(s);
        CalcValue bits, words;
        std::string why;
        const bool good = w.size() == 3 && calc_eval(w[1], &bits, &why) && calc_eval(w[2], &words, &why) && !bits.is_float && !words.is_float;
        if (!good) return status_.notify("Not written: a name, a word's bits and how many words (bram.mem 32 2048)", 1);
        if (bits.i < 1 || bits.i > 1024 || bits.i % 4) return status_.notify("Not written: a word has a multiple of 4 bits, 1024 at most", 1);
        if (words.i < 512 || words.i % 512 || static_cast<u64>(words.i) > kMemMostWords) return status_.notify("Not written: the tools find a memory by blocks of 512 words, so it has a multiple of 512", 1);
        const std::string path = w[0].starts_with('/') || root.empty() ? w[0] : root + "/" + w[0];
        if (fs_kind(path) != 0) return status_.notify(path + " is there already", 1);
        std::random_device random;
        const std::vector<std::string> all = mem_random(static_cast<u32>(bits.i), static_cast<size_t>(words.i), static_cast<u64>(random()) << 32 | random());
        if (!fs_write(path, mem_hex(all, static_cast<u32>(bits.i)), &why)) return status_.notify("Not written: " + why, 2);
        panels_.panel_refresh();
        docs_.open_file(path, true);
        status_.notify("Wrote " + w[0] + ": read it with $readmemh, place and route once, and leave it as it is. A program then goes in with \"Put the program in the bitstream's block RAM and load it\"");
    });
}

// ---------------------------------------------------------------- the rows

void BramFeature::rows() {
    const Doc* const d = docs_.front_doc();
    if (d && ui_->view(d->id)) return;
    if (!d || d->ed.path.empty()) return status_.notify("Open a memory's file first (.mem, .coe, or one $readmemh reads)", 1);
    for (const auto& v : ui_->views)
        if (v->doc == d->id && panels_.tab_open(v->tab)) return docs_.show_doc(v->tab);
    auto v = std::make_unique<View>();
    v->doc = d->id;
    v->path = d->ed.path;
    v->name = std::string(path_base(d->ed.path));
    // (Read first: another kind of file opens no tab.)
    std::string why;
    MemText m;
    const std::string text = d->ed.buf.text(0, d->ed.buf.size());
    if (!mem_read(text, mem_form(v->name, text), &m, &why)) return status_.notify(v->name + " is not a memory's words: " + why, 1);
    // (The cursor on the word it is on in the file.)
    const u64 at = d->ed.cursor();
    for (size_t i = 0; i < m.words.size() && m.words[i].at <= at; ++i) v->go = static_cast<i64>(i);
    v->go = std::max<i64>(v->go, 0);
    Doc* const t = docs_.new_doc();
    t->title = "Rows: " + v->name;
    t->read_only = true;
    t->no_numbers = true;
    v->tab = t->id;
    v->wants = true;
    ui_->views.push_back(std::move(v));
    docs_.show_doc(ui_->views.back()->tab);
    fill(*ui_->views.back());
}

void BramFeature::tick() {
    std::erase_if(ui_->views, [&](const auto& v) { return !v->reading && !panels_.tab_open(v->tab); });
    for (const auto& v : ui_->views) {
        const Doc* const d = docs_.find_doc(v->doc);
        if (d && d->ed.revision() != v->rev) fill(*v);
        if (v->wants && !v->reading) read_code(*v);
    }
}

void BramFeature::fill(View& v) {
    const Doc* const d = docs_.find_doc(v.doc);
    if (d) {
        v.rev = d->ed.revision();
        const std::string text = d->ed.buf.text(0, d->ed.buf.size());
        MemText m;
        std::string why;
        v.wrong = !mem_read(text, v.form ? *v.form : mem_form(v.name, text), &m, &why);
        if (v.wrong) {
            v.lines.clear();
            const std::string said = v.name + ": " + why + "\n";
            panels_.view_fill(v.tab, said, {0}, {4}, 0, 0);
            return;
        }
        const bool same = m.bits == v.text.bits && std::ranges::equal(m.words, v.text.words, [](const MemWord& a, const MemWord& b) { return a.address == b.address && a.value == b.value; });
        v.text = std::move(m);
        if (!same) v.wants = true;
    }
    const u64 base = v.base.value_or(v.base_found);
    // (A word changed since its instruction was read shows none.)
    std::map<u64, std::string> code;
    if (v.code_base == base && !v.none)
        for (size_t i = 0; i < v.text.words.size() && i < v.code_words.size(); ++i) {
            const MemWord &a = v.text.words[i], &b = v.code_words[i];
            if (a.address != b.address || a.value != b.value) continue;
            const u64 at = base + a.address * v.text.bytes();
            for (auto it = v.code.lower_bound(at); it != v.code.end() && it->first < at + v.text.bytes(); ++it) code.insert(*it);
        }
    MemRowsLook look;
    look.name = v.name;
    look.about = v.none ? "no processor" : v.kind.known() ? v.kind.name + (v.why.empty() ? "" : ": " + v.why) : v.why;
    if (d && d->ed.modified()) look.about += std::string(look.about.empty() ? "" : " \xC2\xB7 ") + "not saved";
    if (!d) look.about += std::string(look.about.empty() ? "" : " \xC2\xB7 ") + "its file's tab is closed: open it to change words";
    look.base = base;
    look.little = !v.kind.known() || v.kind.little;
    look.code = !v.none && v.kind.known() ? &code : nullptr;
    MemRows r = mem_rows(v.text, look);
    i64 line = -1;
    if (const i64 go = std::exchange(v.go, -1); go >= 0)
        if (const auto it = std::ranges::find(r.words, go); it != r.words.end()) line = it - r.words.begin();
    v.lines = std::move(r.words);
    panels_.view_fill(v.tab, std::move(r.text), std::move(r.off), std::move(r.style), line, 0);
}

// The processor (the board's program's, unless one was chosen) and the
// words' instructions, by a worker.
void BramFeature::read_code(View& v) {
    v.wants = false;
    if (v.none || v.wrong) return;
    std::string root = workspace_.build_root(), elf;
    if (!v.kind_chosen && !root.empty() && build_.built_for(root))
        if (const BuildTask* c = build_.board_config(); c && !program_of(*c).empty()) {
            elf = !c->board.elf.empty() ? c->board.elf : program_of(*c);
            if (!elf.starts_with('/') && !is_remote(elf)) elf = root + "/" + elf;
            if (!v.base && !c->board.memory.base.empty())
                if (CalcValue n; calc_eval(c->board.memory.base, &n, &v.why) && !n.is_float) v.base = static_cast<u64>(n.i);
        }
    if (elf.empty() && !v.kind.known()) {
        v.why = "a names the processor, for its instructions";
        return fill(v);
    }
    if (root.empty()) root = std::string(path_dir(v.path));
    v.reading = true;
    tasks_.job([this, tab = v.tab, root, elf, kind = v.kind, text = v.text, chosen = v.base](std::stop_token stop) mutable -> std::function<void()> {
        std::string why, bytes;
        u64 base = chosen.value_or(0);
        if (!elf.empty() && fs_read_whole(elf, &bytes, &why, Elf::kMaxFile, stop) && is_elf(bytes))
            if (const std::shared_ptr<const Elf> e = Elf::read(std::move(bytes), &why)) {
                kind = code_kind_of(*e);
                if (!chosen) {  // (where the program has this memory)
                    u64 last = 0;
                    for (const MemWord& w : text.words) last = std::max(last, w.address + 1);
                    base = mem_base(*e, last * text.bytes()).value_or(0);
                }
            }
        std::map<u64, std::string> code;
        why.clear();
        if (!kind.known()) {
            why = "a names the processor, for its instructions";
        } else if (text.bits % 8) {
            why = std::format("no instructions in words of {} bits", text.bits);
        } else if (!text.words.empty()) {
            const std::string dir = project_state(root, "bram"), file = dir + "/rows-" + std::to_string(::getpid()) + "-" + std::to_string(tab) + ".elf";
            std::string host, there, out;
            if (!split_remote(file, &host, &there)) there = file;
            if (!fs_mkdirs(dir, &why) || !fs_write(file, code_elf(kind, mem_runs(text, base, kind.little)), &why)) {
                why = "cannot write " + there + ": " + why;
            } else {
                const bool well = fs_run(root, "(" + code_command(kind, there) + "); s=$?; rm -f " + sh_word(there) + "; exit $s", &out, 60'000, stop);
                // (The folder's custom instructions, which no objdump knows, by its description of them.)
                if (const std::shared_ptr<const InsnBook> book = insn_book_of(root)) {
                    const std::vector<std::pair<u64, std::string>> all = mem_runs(text, base, kind.little);
                    const std::map<u64, std::string> runs(all.begin(), all.end());
                    out = insn_disassembly(*book, kind.machine, kind.little, out, [&](u64 at) {
                        const auto next = runs.upper_bound(at);
                        if (next == runs.begin()) return std::string_view();
                        const auto& [from, held] = *std::prev(next);
                        return at - from < held.size() ? std::string_view(held).substr(static_cast<size_t>(at - from), 8) : std::string_view();
                    });
                }
                code = code_lines(out);
                if (!well || code.empty()) why = "no objdump here for it (" + objdumps_for(kind.machine).front() + " or llvm-objdump)";
            }
        }
        return [this, tab, kind, base, why, code = std::move(code), words = std::move(text.words)] mutable {
            View* const now = ui_->view(tab);
            if (!now) return;
            now->reading = false;
            if (now->kind_chosen && now->kind.name != kind.name) return void(now->wants = true);  // (another chosen meanwhile)
            now->kind = std::move(kind);
            now->base_found = now->code_base = base;
            now->why = std::move(why);
            now->code = std::move(code);
            now->code_words = std::move(words);
            if (now->base && *now->base != base) now->wants = true;
            fill(*now);
            status_.redraw();
        };
    });
}

void BramFeature::edit(View& v, size_t word) {
    if (!docs_.find_doc(v.doc)) return status_.notify(v.name + "'s own tab is closed: open the file, and its rows from there", 1);
    const bool more = word >= v.text.words.size();
    const std::string was = more ? std::string() : mem_digits(v.text, v.text.words[word].value);
    status_.ask(more ? "Words to add at the end" : std::format("Word {:x}", v.text.words[word].address), was, [this, tab = v.tab, word, was](const std::string& typed) {
        View* const now = ui_->view(tab);
        Doc* const d = now ? docs_.find_doc(now->doc) : nullptr;
        if (!d || typed.empty() || typed == was) return;
        if (d->read_only) return status_.notify(now->name + " is read-only here", 1);
        if (now->rev != d->ed.revision()) fill(*now);
        const std::string text = d->ed.buf.text(0, d->ed.buf.size());
        std::vector<TextChange> changes;
        std::string why;
        if (now->wrong || !mem_change(now->text, text, word, typed, &changes, &why)) return status_.notify("Not changed: " + why, 1);
        d->ed.begin_group();
        for (auto c = changes.rbegin(); c != changes.rend(); ++c) d->ed.replace(c->at, c->to, c->with);
        d->ed.end_group();
        now->go = static_cast<i64>(word);
        fill(*now);
        status_.redraw();
    }, AskKeep::kNever);
    status_.find_ask_footer(std::format("{} bits, in {}{}; several words, one after another, change those after it too", v.text.bits, v.text.radix == 16 ? "hex" : v.text.radix == 2 ? "binary" : "decimal", v.text.radix == 16 ? "" : " (or 0x and hex)"));
}

void BramFeature::ask_base(View& v) {
    status_.ask("The address of the memory's first word", "0x" + hex_u64(v.base.value_or(v.base_found)), [this, tab = v.tab](const std::string& typed) {
        View* const now = ui_->view(tab);
        if (!now || typed.empty()) return;
        CalcValue n;
        std::string why;
        if (!calc_eval(typed, &n, &why) || n.is_float || n.i < 0) return status_.notify("Not an address: " + typed, 1);
        now->base = static_cast<u64>(n.i);
        now->wants = true;
        fill(*now);
        status_.redraw();
    });
}

void BramFeature::ask_processor(View& v) {
    std::vector<std::string> names{"The board's program's", "None"};
    for (const CodeKind& k : code_kinds()) names.push_back(k.name);
    status_.choose("The words are instructions of", names, [this, tab = v.tab](int i) {
        View* const now = ui_->view(tab);
        if (!now || i < 0) return;
        now->none = i == 1;
        now->kind_chosen = i > 0;
        now->kind = i > 1 ? code_kinds()[static_cast<size_t>(i - 2)] : CodeKind();
        now->code.clear();
        now->why.clear();
        now->wants = true;
        fill(*now);
        status_.redraw();
    });
}

void BramFeature::save(View& v) {
    const Doc* const d = docs_.find_doc(v.doc);
    if (!d) return status_.notify(v.name + "'s own tab is closed", 1);
    const u64 tab = v.tab;
    docs_.show_doc(v.doc);
    (void)docs_.front_save();
    docs_.show_doc(tab);
    if (View* const now = ui_->view(tab)) fill(*now);
}

bool BramFeature::key(const SDL_KeyboardEvent& k) {
    const Doc* const front = docs_.front_doc();
    View* const v = front ? ui_->view(front->id) : nullptr;
    if (!v || !panels_.view_keys()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    const i64 line = panels_.tab_cursor_line(v->tab);
    const i64 word = line >= 0 && static_cast<size_t>(line) < v->lines.size() ? v->lines[static_cast<size_t>(line)] : -1;
    switch (k.key) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        if (word < 0) return false;
        panels_.key_taken();
        edit(*v, static_cast<size_t>(word));
        return true;
    case SDLK_U: {
        panels_.key_taken();
        Doc* const d = docs_.find_doc(v->doc);
        if (!d || !d->ed.undo()) return status_.notify("Nothing to undo in " + v->name), true;
        fill(*v);
        break;
    }
    case SDLK_S:
        panels_.key_taken();
        save(*v);
        break;
    case SDLK_B:
        panels_.key_taken();
        ask_base(*v);
        return true;
    case SDLK_A:
        panels_.key_taken();
        ask_processor(*v);
        return true;
    case SDLK_F: {
        panels_.key_taken();
        if (v->text.form == MemForm::kCoe) return status_.notify("A .coe says its own radix"), true;
        const MemForm was = v->text.form;
        v->form = was == MemForm::kBinary ? MemForm::kHex : MemForm::kBinary;
        fill(*v);
        if (v->wrong) {
            v->form = was;
            fill(*v);
            status_.notify(v->name + " has digits that are not binary", 1);
        }
        break;
    }
    default: return false;
    }
    status_.redraw();
    return true;
}

std::string BramFeature::dump() {
    const Doc* const front = docs_.front_doc();
    const View* v = front ? ui_->view(front->id) : nullptr;
    if (!v && !ui_->views.empty()) v = ui_->views.back().get();
    if (!v) return "no rows";
    std::string s = panels_.tab_text(v->tab);
    std::ranges::replace(s, '\n', '|');
    return (v->reading || v->wants ? "(reading) " : "") + s;
}

}  // namespace blit
