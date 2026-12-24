// A hunk edited before it is staged, in a tab of its own (git add -p's e),
// and a patch file's headings counted again as it is saved: the rest of
// appgit.hpp's GitFeature, over patchedit.hpp.
#include <utility>

#include "appgit.hpp"
#include "doc.hpp"
#include "config.hpp"
#include "git.hpp"
#include "highlight.hpp"
#include "patchedit.hpp"

namespace blit {

// A hunk's tab: the diff it is of, which of its hunks, and whether that is
// of what is staged.
struct HunkTab {
    std::shared_ptr<const std::string> source;
    std::shared_ptr<const GitDiff> diff;
    size_t hunk = 0;
    bool staged = false;
    u32 kept = 0;           // (as it was sent: lines of the file the edit had lost)
    u64 coloured = ~0ull;   // the text's revision its colours were made for
};

void GitFeature::hunk_open(std::shared_ptr<const std::string> source, std::shared_ptr<const GitDiff> diff, size_t hunk, bool staged, const std::string& name) {
    const GitDiff::Hunk& h = diff->hunks[hunk];
    const std::string text = source->substr(diff->line_off[h.first], diff->line_off[h.last] - diff->line_off[h.first]);
    // The cursor on its first change.
    u32 line = h.first + 1;
    while (line + 1 < h.last && (*source)[diff->line_off[line]] != '+' && (*source)[diff->line_off[line]] != '-') ++line;
    input_.keys_to_files();
    Doc* d = docs_.new_doc();
    d->title = name + (staged ? " (staged hunk)" : " (hunk)");
    d->hunk_tab = std::make_shared<HunkTab>();
    d->hunk_tab->source = std::move(source);
    d->hunk_tab->diff = std::move(diff);
    d->hunk_tab->hunk = hunk;
    d->hunk_tab->staged = staged;
    d->ed.open_bytes({}, text);
    d->ed.mark_saved();
    d->ed.move_to(d->ed.buf.line_start(std::min<u64>(line - h.first, d->ed.buf.line_count() - 1)), false);
    hunk_colour(*d);
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
    status_.redraw();
}

// Its colours, made again whenever its text has changed (want): each line
// by its sign, as a diff tab's are.
void GitFeature::hunk_colour(Doc& d) {
    HunkTab& t = *d.hunk_tab;
    if (t.coloured == d.ed.revision()) return;
    t.coloured = d.ed.revision();
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    std::vector<u32> off;
    std::vector<u8> style;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at);
        const char c = text[at];
        const u8 st = c == '+' ? 1 : c == '-' ? 2 : c == '@' ? 3 : c == '\\' ? 4 : 0;
        if (style.empty() || style.back() != st) off.push_back(static_cast<u32>(at)), style.push_back(st);
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    // (Made again in the same place: the frame being drawn may hold it.)
    if (!d.marks) d.marks = std::make_unique<Highlights>();
    Highlights& h = *d.marks;
    h.base = 0;
    h.end = text.size();
    h.off = std::move(off);
    h.style = std::move(style);
    h.seal();
    d.style_bits[1] = kInkAdded << kCellInkShift;
    d.style_bits[2] = kInkDiagnostic << kCellInkShift;
    d.style_bits[3] = kInkAccent << kCellInkShift;
    d.style_bits[4] = kInkMuted << kCellInkShift;
    d.widest_rev = d.indent_rev = ~0ull;
    layout_.split_stale(layout_.tab_split(d.id));
}

// The hunk staged as it is in the tab in front: a patch of the index, made
// so that it applies (hunk_edited). The tab goes once git has taken it.
void GitFeature::hunk_save() {
    Doc& d = *docs_.front_doc();
    if (!d.hunk_tab) return;
    if (hunk_sent_ && docs_.find_doc(hunk_sent_)) return status_.notify("Still staging the hunk before it");
    HunkTab& t = *d.hunk_tab;
    HunkEdit e = hunk_edited(*t.source, *t.diff, t.hunk, d.ed.buf.text(0, d.ed.buf.size()), t.staged);
    if (!e.why.empty()) return status_.notify("Not staged: " + e.why, 1);
    if (e.patch.empty()) return status_.notify(t.staged ? "The hunk is staged as it is here already" : "Nothing in the hunk to stage");
    t.kept = e.kept;
    hunk_sent_ = d.id;
    act({"apply", "--cached", "--unidiff-zero", "--whitespace=nowarn", "-"}, std::string(kHunkLabel), std::move(e.patch));
}

void GitFeature::hunk_sent(bool ok, const std::string& text) {
    const Doc* d = docs_.find_doc(std::exchange(hunk_sent_, 0));
    if (!ok) return status_.notify("The hunk was not staged: " + text.substr(0, text.find('\n')), 2);
    const u32 kept = d && d->hunk_tab ? d->hunk_tab->kept : 0;
    if (d) layout_.tab_close_here(d->id);
    status_.notify("Staged the hunk as edited" + (kept ? ", with " + std::to_string(kept) + (kept == 1 ? " line" : " lines") + " of the file put right" : std::string()));
}

// A patch file about to be saved: its headings made to count the lines
// under them (git.recount_patches), as an edit undo takes back.
void GitFeature::patch_saving(Doc& d) {
    constexpr u64 kMost = 64u << 20;
    if (!cfg().recount_patches || d.read_only || d.binary || !patch_path(d.ed.path) || !d.ed.modified() || d.ed.buf.size() > kMost) return;
    const std::vector<LineEdit> edits = patch_recount(d.ed.buf.text(0, d.ed.buf.size()));
    if (edits.empty()) return;
    // The cursor stays by the text it is by.
    Editor::Caret caret = d.ed.caret();
    for (u64* at : {&caret.cursor, &caret.anchor}) {
        i64 moved = 0;
        for (const LineEdit& e : edits)
            if (*at >= e.end) moved += static_cast<i64>(e.text.size()) - static_cast<i64>(e.end - e.start);
            else if (*at > e.start) moved += static_cast<i64>(e.start) - static_cast<i64>(*at);
        *at = static_cast<u64>(static_cast<i64>(*at) + moved);
    }
    d.ed.begin_group();
    for (auto e = edits.rbegin(); e != edits.rend(); ++e) d.ed.replace(e->start, e->end, e->text);
    d.ed.set_caret(caret);
    d.ed.end_group();
}

}  // namespace blit
