// "Light the function's exits (on or off)": every return, throw, raise and
// co_return that leaves the function at the cursor (and Rust's `?`), lit as
// the uses of a name are, following the cursor from function to function
// until it is turned off. From the syntax tree, so with or without a
// language server; a lambda's exits are its own.
#include "appexits.hpp"

#include <algorithm>
#include <map>

#include "doc.hpp"
#include "render.hpp"
#include "syntax.hpp"

namespace blit {

ExitsFeature::ExitsFeature(BufferAccess& docs, FrameAccess& frame, Status& status) : docs_(docs), frame_(frame), status_(status), found_(std::make_unique<SyntaxExits>()) {}
ExitsFeature::~ExitsFeature() = default;

// The function at the cursor and its exits, as the tree has them now: kept
// while the text is the same and the cursor stays in it (and out of the
// functions in it).
bool ExitsFeature::ask(int wait_ms) {
    Doc& d = *docs_.front_doc();
    const u64 cur = d.ed.cursor(), rev = d.ed.revision();
    if (doc_ == d.id && rev_ == rev) {
        const SyntaxExits& f = *found_;
        const bool inner = std::ranges::any_of(f.inner, [&](const std::pair<u64, u64>& r) { return cur >= r.first && cur < r.second; });
        if (cur == at_ || (f.end && cur >= f.start && cur < f.end && !inner)) return true;
    }
    if (!d.syntax.active()) return false;
    SyntaxExits got;
    if (!d.syntax.ask_exits(d.ed.buf, cur, &got, wait_ms)) return false;
    *found_ = std::move(got);
    doc_ = d.id, rev_ = rev, at_ = cur;
    return true;
}

void ExitsFeature::toggle() {
    on_ = !on_;
    due_ns_ = 0;
    status_.redraw();
    if (!on_) return status_.notify("The function's exits are not lit any more");
    Doc& d = *docs_.front_doc();
    if (!d.syntax.active()) {
        on_ = false;
        return status_.notify("No syntax tree for this file: its functions' exits are not known");
    }
    if (!ask(500)) return status_.notify("Exits lit once the file is parsed");
    if (!found_->end) return status_.notify("Exits lit in the function the cursor is in (it is in none now)");
    // How many, by their words: "3 exits: 2 return, 1 throw".
    std::map<std::string, int> words;
    for (const auto& [lo, hi] : found_->exits) ++words[d.ed.buf.text(lo, hi - lo)];
    std::string said;
    for (const auto& [w, n] : words) said += (said.empty() ? ": " : ", ") + std::to_string(n) + " " + w;
    const size_t n = found_->exits.size();
    status_.notify(n ? std::to_string(n) + (n == 1 ? " exit" : " exits") + said : "No return or throw here: the function leaves at its end alone");
}

void ExitsFeature::marks(FrameDesc& fd) {
    if (!on_ || frame_.focus_view() >= fd.view_count) return;
    Doc& d = *docs_.front_doc();
    if (!d.syntax.active()) return;
    const u64 now = now_ns(), rev = d.ed.revision();
    if (doc_ == d.id && rev != rev_ && rev != seen_rev_) due_ns_ = now + 150'000'000ull;  // (an edit: asked once typing pauses)
    seen_rev_ = rev;
    if (due_ns_ && now < due_ns_) return;
    due_ns_ = 0;
    if (!ask(30)) {
        due_ns_ = now + 100'000'000ull;  // (the tree is not there yet)
        return;
    }
    if (found_->exits.empty()) return;
    const Editor& ed = d.ed;
    GridSpec& grid = fd.views[frame_.focus_view()].grid;
    decos_.assign(grid.decos.begin(), grid.decos.end());
    for (const auto& [lo, hi] : found_->exits) {
        const u64 line = ed.buf.line_of(lo);
        if (line < grid.top_line || line >= grid.bottom()) continue;
        const u64 start = ed.buf.line_start(line);
        const u32 c0 = ed.col_between(start, lo), c1 = ed.col_between(start, hi);
        decos_.push_back({line, c0, std::max(c1, c0 + 1), kDecoMatch});
    }
    grid.decos = decos_;
}

int ExitsFeature::wait_ms() const {
    if (!on_ || !due_ns_) return -1;
    const u64 now = now_ns();
    return now >= due_ns_ ? 0 : static_cast<int>((due_ns_ - now) / 1'000'000) + 1;
}

std::string ExitsFeature::dump() {
    if (!on_) return "exits: off";
    if (!ask(2000)) return "exits: no tree";
    if (!found_->end) return "exits: in no function";
    const Buffer& b = docs_.front_doc()->ed.buf;
    std::string out = "exits of " + std::to_string(b.line_of(found_->start) + 1) + "-" + std::to_string(b.line_of(found_->end - 1) + 1) + ":";
    for (const auto& [lo, hi] : found_->exits) {
        const u64 line = b.line_of(lo), start = b.line_start(line);
        out += " " + std::to_string(line + 1) + ":" + std::to_string(lo - start + 1) + "-" + std::to_string(hi - start + 1);
    }
    return out + (found_->exits.empty() ? " none" : "");
}

}  // namespace blit
