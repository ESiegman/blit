// "Step through RISC-V assembly on a model core" (docs/hdl.md, "A small
// processor, step by step"): a tab of the registers, the stack, the memory
// and the instructions of a program as a small processor runs it (rvcore.hpp),
// with the pipeline's stages each step was in (rvtiming.hpp) and the
// project's own instructions by their models (custominsn.hpp). The program is
// the assembly in front, assembled here (rvasm.hpp): no tool, board or probe
// has a part in it. In the tab, s and b take a step and take one back, c
// and t run on, e sets what the cursor is on, r starts again.
#include "apprvplay.hpp"

#include <algorithm>
#include <span>
#include <utility>
#include <vector>

#include "custominsn.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "rvinsn.hpp"
#include "rvtiming.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kTextMost = 1u << 20;  // a larger text is no program for 12 KB of instructions

bool is_assembly(std::string_view path) { return path.ends_with(".s") || path.ends_with(".S") || path.ends_with(".asm"); }

}  // namespace

void RvPlayFeature::open() {
    Doc* d = docs_.front_doc();
    if (tab_ && panels_.tab_in_front(tab_)) return;
    // (A tab never saved is a program too, if it assembles: one begun from the example.)
    bool program = d && d->has_own_text() && !d->hex && !d->loading && d->ed.buf.size() && d->ed.buf.size() <= kTextMost;
    if (program) program = is_assembly(d->ed.path) || (d->ed.path.empty() && !d->read_only && (d->id == source_ || rv_assemble(d->ed.buf.text(0, d->ed.buf.size())).faults.empty()));
    if (!program) {
        if (d && is_assembly(d->ed.path) && d->ed.buf.size()) return status_.notify(d->loading ? "The file is still loading" : "This file is too large for the model core", 1);
        layout_.text_new(kRvExample);
        d = docs_.front_doc();
        if (!d) return;
        status_.notify("No RISC-V assembly is in front: this is an example, to step through or to change");
    }
    source_ = d->id;
    path_ = docs_.front_file();
    view_.name = path_.empty() ? std::string("The untitled program") : std::string(path_base(path_));
    view_.memory = kRvData;
    Doc* page = panels_.view_open(&tab_, "RISC-V core");
    if (!page) return;
    page->no_numbers = true, page->no_minimap = true;
    page->style_bits[RvPage::kBad] = kInkDiagnostic << kCellInkShift;
    page->style_bits[RvPage::kChanged] = kInkChanged << kCellInkShift;
    put_in();
}

void RvPlayFeature::put_in() {
    if (Doc* d = docs_.find_doc(source_)) text_ = d->ed.buf.text(0, std::min(d->ed.buf.size(), kTextMost)), revision_ = d->ed.revision();
    const auto with = [this](std::shared_ptr<const InsnBook> book) {
        RvProgram p = rv_assemble(text_, book.get());
        good_ = p.faults.empty();
        if (good_) {
            core_.load(std::move(p), std::move(book));
            return fill(true);
        }
        page_ = rv_faults_page(p, view_.name);
        (void)panels_.view_fill(tab_, page_.text, page_.off, page_.style, page_.spots.empty() ? 0 : page_.spots.front().line, 0);
        status_.redraw();
    };
    const std::string root = workspace_.work_root();
    if (!is_remote(root)) return with(insn_book_of(root));
    tasks_.job([with, root](std::stop_token) -> std::function<void()> {
        return [with, book = insn_book_of(root)] { with(book); };
    });
}

void RvPlayFeature::fill(bool to_next) {
    Doc* const d = docs_.find_doc(tab_);
    if (!d || !good_) return;
    const u64 cursor = d->ed.cursor();
    u64 line = d->ed.buf.line_of(cursor), col = cursor - d->ed.buf.line_start(line);
    const Doc* const source = docs_.find_doc(source_);
    view_.note = source && source->ed.revision() != revision_ ? "Its text has changed since: r takes it, from the start" : "";
    Pane* const split = layout_.tab_split(tab_);
    view_.wide = !split || layout_.split_cols(split) >= kRvWide;
    page_ = rv_page(core_, rv_time(std::span(core_.steps()).first(core_.at()), view_.predict), view_);
    if (to_next)
        for (const RvPage::Spot& s : page_.spots)
            if (s.of == RvPage::Spot::kInsn && s.value == core_.pc()) {
                line = s.line, col = s.from;
                break;
            }
    (void)panels_.view_fill(tab_, page_.text, page_.off, page_.style, static_cast<i64>(line), col);
    status_.redraw();
}

void RvPlayFeature::step(const std::function<void()>& how) {
    if (!good_) return status_.notify("The program does not assemble yet: put it right, then r", 1);
    how();
    view_.memory = rv_memory_follow(core_, view_.memory);
    fill();
}

const RvPage::Spot* RvPlayFeature::chosen() {
    const Doc* const d = docs_.find_doc(tab_);
    if (!d) return nullptr;
    const u64 cursor = d->ed.cursor(), line = d->ed.buf.line_of(cursor), col = cursor - d->ed.buf.line_start(line);
    if (const RvPage::Spot* s = page_.at(static_cast<u32>(line), static_cast<u32>(col))) return s;
    // (Between two of them: the one before it, else the line's first.)
    const RvPage::Spot* best = nullptr;
    for (const RvPage::Spot& s : page_.spots)
        if (s.line == line && (!best || s.from <= col)) best = &s;
    return best;
}

void RvPlayFeature::go() {
    const RvPage::Spot* const s = chosen();
    if (!s) return;
    switch (s->of) {
        case RvPage::Spot::kRegister:
        case RvPage::Spot::kWord: return set();
        case RvPage::Spot::kStep: return step([this, n = s->value] { core_.seek(n + 1); });
        case RvPage::Spot::kInsn: break;
    }
    u32 line = s->value;
    if (good_) {
        const size_t i = (s->value - kRvText) / 4;
        line = i < core_.program().lines.size() ? core_.program().lines[i] : 0;
    }
    if (!line) return status_.notify("No line of the program made this word");
    if (docs_.find_doc(source_)) return layout_.tab_go(source_), layout_.front_go(line - 1, 0);
    if (path_.empty()) return status_.notify("The program's tab is closed");
    docs_.open_at(path_, line - 1, 0);
}

void RvPlayFeature::set() {
    if (!good_) return;
    std::string typed;
    if (const RvPage::Spot* const s = chosen()) {
        if (s->of == RvPage::Spot::kRegister) typed = std::string(rv_register(s->value)) + " = " + hex_u64(core_.reg(s->value));
        if (s->of == RvPage::Spot::kWord || s->of == RvPage::Spot::kInsn) typed = hex_u64(s->value) + " = " + hex_u64(core_.word(s->value));
    }
    status_.ask("Set a register, a word of memory or pc (a0 = 5, 0x4000 = 7, pc = main)", typed, [this](const std::string& t) -> std::string {
        std::string why;
        if (!core_.set(t, &why)) return "Not set: " + why;
        step([] {});
        return {};
    });
}

void RvPlayFeature::run_to() {
    const RvPage::Spot* const s = chosen();
    if (!s || s->of != RvPage::Spot::kInsn) return status_.notify("Put the cursor on an instruction to run to");
    step([this, to = s->value] { core_.run(&to); });
}

void RvPlayFeature::memory_at() {
    if (!good_) return;
    status_.ask("Show the memory at (an address or a label)", hex_u64(view_.memory), [this](const std::string& t) -> std::string {
        std::string why;
        i64 at = 0;
        if (!rv_value(t, core_.program(), &at, &why)) return "No such place: " + why;
        if (at < 0 || at >= kRvMemory) return "The memory ends at " + hex_u64(kRvMemory);
        view_.memory = static_cast<u32>(at) & ~15u;
        fill();
        return {};
    });
}

void RvPlayFeature::predictor() {
    std::vector<std::string> items;
    for (const RvPredict p : kRvPredicts) {
        const RvTiming t = rv_time(std::span(core_.steps()).first(core_.at()), p);
        items.push_back(std::string(rv_predict_words(p)) + (t.cycles ? "  " + std::to_string(t.cycles) + " cycles so far" : ""));
    }
    status_.choose("Guess the branches", std::move(items), [this](int i) {
        if (i < 0) return;
        view_.predict = kRvPredicts[static_cast<size_t>(i)];
        fill();
    });
}

bool RvPlayFeature::key(const SDL_KeyboardEvent& k) {
    if (!tab_ || !panels_.tab_in_front(tab_)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    std::function<void()> does;
    switch (k.key) {
        case SDLK_S: does = [this] { step([this] { (void)core_.step(); }); }; break;
        case SDLK_B: does = [this] { step([this] { (void)core_.back(); }); }; break;
        case SDLK_C: does = [this] { step([this] { core_.run(); }); }; break;
        case SDLK_T: does = [this] { run_to(); }; break;
        case SDLK_E: does = [this] { set(); }; break;
        case SDLK_M: does = [this] { memory_at(); }; break;
        case SDLK_P: does = [this] { predictor(); }; break;
        case SDLK_R: does = [this] { put_in(); }; break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: does = [this] { go(); }; break;
        default: return false;
    }
    panels_.key_taken();
    does();
    return true;
}

}  // namespace blit
