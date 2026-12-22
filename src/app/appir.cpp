// A compiler's IR, in a file of its own (a .ll) or the tab beside a source
// file (appasm.cpp): F12 or Cmd+click on a name goes to where it is defined
// (a value, a block, a function, a type, a metadata node), Shift+F12 lists
// its uses and F4 goes through them, and both are lit while the cursor is on
// it. All out of what the IR's adapter read of the text (ir.hpp), kept by
// its Syntax as its colours and folds are, so nothing here knows which IR.
#include "appir.hpp"

#include <algorithm>
#include <utility>

#include "doc.hpp"
#include "frame.hpp"
#include "ir.hpp"
#include "render.hpp"
#include "syntax.hpp"

namespace blit {

// What was read of the IR in front (null: it is none, or, waited for that
// long, not read yet).
std::shared_ptr<const IrText> IrFeature::text(int wait_ms) {
    Doc& d = *docs_.front_doc();
    if (!d.syntax.active() || !ir_adapter(d.syntax.language())) return nullptr;
    return std::static_pointer_cast<const IrText>(d.syntax.facts(d.ed.buf, wait_ms));
}

void IrFeature::go(u64 at) {
    input_.jump_record();  // (Ctrl+- comes back here)
    docs_.front_doc()->ed.move_to(at, false);
    layout_.cursor_shown_jump();
}

bool IrFeature::definition(u64 off, bool clicked) {
    const Doc& d = *docs_.front_doc();
    if (!ir_adapter(d.syntax.language())) return false;
    const auto t = text(1000);
    if (!t) return status_.notify("Still being read: ask again in a moment"), true;
    const IrName* n = t->name_at(off);
    if (!n) {
        if (!clicked) status_.notify("No name here to go to the definition of");
        return !clicked;
    }
    const IrThing& th = t->things[n->of];
    if (th.def == ~0u) status_.notify(th.name + " is not defined in this file");
    else if (n->def && !clicked) status_.notify(th.name + " is defined here (" + std::to_string(th.uses) + (th.uses == 1 ? " use)" : " uses)"));
    else go(th.def);
    return true;
}

bool IrFeature::uses(u64 off) {
    const Doc& d = *docs_.front_doc();
    if (!ir_adapter(d.syntax.language())) return false;
    const auto t = text(1000);
    if (!t) return status_.notify("Still being read: ask again in a moment"), true;
    const IrName* n = t->name_at(off);
    if (!n) return status_.notify("No name here to find the uses of"), true;
    listed_doc_ = d.id;
    listed_rev_ = d.ed.revision();
    listed_name_ = t->things[n->of].name;
    listed_.clear();
    listed_at_ = -1;
    std::vector<std::string> items;
    const Buffer& b = d.ed.buf;
    for (const IrName& u : t->names) {
        if (u.of != n->of || u.def) continue;
        listed_.push_back(u.at);
        const u64 line = b.line_of(u.at), start = b.line_start(line);
        std::string l = b.text(start, std::min<u64>(d.ed.line_end(line) - start, 400));
        l.erase(0, std::min(l.find_first_not_of(" \t"), l.size()));
        items.push_back(std::to_string(line + 1) + "  " + l);
    }
    if (listed_.empty()) return status_.notify("No uses of " + listed_name_), true;
    status_.choose("Uses of " + listed_name_ + " (" + std::to_string(listed_.size()) + ")", std::move(items), [this](int i) {
        if (i < 0) return;
        listed_at_ = i - 1;
        step(1);
    });
    picking_ = true;
    return true;
}

bool IrFeature::step(int by) {
    if (picking_ && !status_.find_open()) picking_ = false;
    if (status_.find_open() && !picking_) listed_.clear();
    const Doc* d = docs_.find_doc(listed_doc_);
    if (listed_.empty() || !d || d->ed.revision() != listed_rev_) return listed_.clear(), false;
    if (docs_.front_doc() != d) layout_.tab_focus(listed_doc_);
    if (docs_.front_doc() != d) return false;
    const int n = static_cast<int>(listed_.size());
    listed_at_ = listed_at_ < 0 && by < 0 ? n - 1 : ((listed_at_ + by) % n + n) % n;
    go(listed_[static_cast<size_t>(listed_at_)]);
    status_.notify(listed_name_ + ": use " + std::to_string(listed_at_ + 1) + " of " + std::to_string(n));
    return true;
}

// The definition and the uses on show of the name the cursor is on.
void IrFeature::marks(FrameDesc& fd) {
    if (picking_ && !status_.find_open()) picking_ = false;
    if (status_.find_open() && !picking_) listed_.clear();  // (another list in the box: F4 is its)
    lit_ = 0;
    if (frame_.focus_view() >= fd.view_count) return;
    const auto t = text(0);
    if (!t) return;
    const Editor& ed = docs_.front_doc()->ed;
    const IrName* n = t->name_at(ed.cursor());
    GridSpec& grid = fd.views[frame_.focus_view()].grid;
    if (!n || grid.top_line >= ed.buf.line_count()) return;
    decos_.assign(grid.decos.begin(), grid.decos.end());
    const u64 from = ed.buf.line_start(grid.top_line);
    for (auto it = std::ranges::lower_bound(t->names, from, {}, &IrName::at); it != t->names.end(); ++it) {
        const u64 line = ed.buf.line_of(it->at);
        if (line >= grid.bottom()) break;
        if (it->of != n->of) continue;
        const u64 start = ed.buf.line_start(line);
        const u32 c0 = ed.col_between(start, it->at);
        decos_.push_back({line, c0, std::max(ed.col_between(start, it->at + it->len), c0 + 1), kDecoMatch});
        ++lit_;
    }
    grid.decos = decos_;
}

std::string IrFeature::dump() {
    const auto t = text(5000);
    if (!t) return "no IR in front";
    const Editor& ed = docs_.front_doc()->ed;
    const IrName* n = t->name_at(ed.cursor());
    if (!n) return "no name at the cursor";
    const IrThing& th = t->things[n->of];
    std::string out = th.name + ": " + (th.def == ~0u ? "defined nowhere" : "defined " + std::to_string(ed.buf.line_of(th.def) + 1));
    bool any = false;
    for (const IrName& u : t->names)
        if (u.of == n->of && !u.def) out += (std::exchange(any, true) ? " " : ", used ") + std::to_string(ed.buf.line_of(u.at) + 1);
    return out + ", " + std::to_string(lit_) + " lit";
}

}  // namespace blit
