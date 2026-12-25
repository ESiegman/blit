// The engineering scratchpad: "Calculator…" (or Vim's :Calc EXPR) shows a
// page beside the file in front where each line is worked out as it is typed,
// units and all, its answer after it, or what is wrong underlined
// (calcpage.hpp). The page is a file in blit's data folder, saved by itself
// as typing pauses; any other .calc file is worked out in the same way, and
// saved as files are. "Add a calculation…" puts one of the presets at its
// end, and "Put the line's answer in the code…" writes an answer where the
// cursor was in the file the page was opened from.
#include "appscratchpad.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>

#include "calcparts.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "render.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u64 kPageMost = 256u << 10;       // (a larger one is not worked out)
constexpr u64 kSaveAfter = 1'000'000'000;   // the page saved, once nothing was typed for this long
constexpr u64 kWrongAfter = 600'000'000;    // what is wrong with a line being typed said
constexpr u32 kColumnMost = 48;             // the answers in one column, where the lines leave room for one

constexpr std::string_view kStarter =
    "# Scratchpad: each line is worked out as it is typed, units too.\n"
    "# \"Add a calculation\" in the command search has dividers, filters, traces and power.\n"
    "\n";

std::string pad_path() {
    const char* const own = std::getenv("BLIT_SCRATCH_DIR");  // (where the scratch tabs are kept: appscratch.cpp)
    const std::string dir = own && *own ? std::string(own) : grammar_dir();
    return dir.empty() ? std::string() : dir + "/scratchpad.calc";
}

i64 stamp_of(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

bool is_page(const Doc* d) { return d && calc_file(d->ed.path) && d->has_own_text() && !d->hex && !d->loading; }

}  // namespace

// A page as it was last worked out, and drawn.
struct ScratchpadFeature::Page {
    u64 revision = ~0ull, typed_ns = 0;
    std::vector<CalcLine> lines;
    std::vector<u32> ends;  // where each one's text ends (columns)
    u32 column = 0;         // the end of the longest that is no longer than kColumnMost
    u32 widest = 0;         // the widest answer, as it is written after its line
    bool large = false;
    // The answers on show, as cells, by what they say.
    struct Note {
        std::vector<u32> cells;
        u64 font = 0;
    };
    std::unordered_map<std::string, Note> notes;
};

ScratchpadFeature::ScratchpadFeature(BufferAccess& docs, FrameAccess& frame, InputAccess& input, LayoutAccess& layout, Status& status)
    : docs_(docs), frame_(frame), input_(input), layout_(layout), status_(status) {}
ScratchpadFeature::~ScratchpadFeature() = default;

ScratchpadFeature::Page& ScratchpadFeature::page_of(const Doc& d) {
    Page& p = pages_[d.id];
    if (p.revision == d.ed.revision()) return p;
    p.typed_ns = p.revision == ~0ull ? 0 : now_ns();  // (just opened: nothing is being typed)
    p.revision = d.ed.revision();
    p.lines.clear(), p.ends.clear();
    const Buffer& b = d.ed.buf;
    p.large = b.size() > kPageMost;
    if (p.large) return p;
    p.lines = calc_page(b.text(0, b.size()));
    p.column = p.widest = 0;
    p.ends.resize(p.lines.size());
    for (size_t i = 0; i < p.lines.size() && i < b.line_count(); ++i) {
        if (p.lines[i].kind == CalcLine::kNothing) continue;
        p.ends[i] = d.ed.col_between(b.line_start(i), d.ed.line_end(i));
        if (p.ends[i] <= kColumnMost) p.column = std::max(p.column, p.ends[i]);
        if (p.lines[i].kind == CalcLine::kAnswer) p.widest = std::max(p.widest, width_of(p.lines[i].text) + (p.lines[i].note.empty() ? 2 : 5 + width_of(p.lines[i].note)));
    }
    return p;
}

// The page in front, made if there is none yet.
bool ScratchpadFeature::show(std::string* why) {
    const Doc* const front = docs_.front_doc();
    if (front && !is_page(front) && !front->read_only && front->has_own_text()) from_ = front->id;
    const std::string path = pad_path();
    if (path.empty()) return *why = "there is no folder to keep it in", false;
    if (fs_kind(path) == 0) {
        const std::string dir = path.substr(0, path.rfind('/'));
        if (fs_kind(dir) == 0 && !fs_mkdirs(dir, why)) return false;
        if (!fs_write(path, kStarter, why)) return false;
    }
    if (!layout_.open_id(path)) {
        const bool blank = !front || (front->ed.path.empty() && front->has_own_text() && front->title.empty() && front->ed.buf.size() == 0);
        if (!blank) input_.keys_to_split_beside();
        docs_.open_file(path);
    }
    const u64 pad = layout_.open_id(path);
    if (!pad) return *why = path + " could not be opened", false;
    layout_.tab_focus(pad);
    if (!is_page(docs_.front_doc()) || docs_.front_doc()->read_only) return *why = path + " cannot be written in", false;
    return true;
}

// Lines put at the end of the page in front (`apart`: a blank line before
// them), the cursor at the end of the last.
void ScratchpadFeature::append(const std::string& lines, bool apart) {
    const Buffer& b = docs_.front_doc()->ed.buf;
    const u64 size = b.size();
    std::string before;
    if (size) {
        const std::string tail = b.text(size - std::min<u64>(size, 2), std::min<u64>(size, 2));
        if (!tail.ends_with('\n')) before = "\n";
        if (apart && tail != "\n\n") before += "\n";
    }
    if (!before.empty() || !lines.empty()) docs_.front_edit(size, size, before + lines);
    const Doc& d = *docs_.front_doc();
    const u64 last = d.ed.buf.line_count() - 1, line = lines.ends_with('\n') && last ? last - 1 : last;
    layout_.front_go(line, d.ed.line_end(line) - d.ed.buf.line_start(line));
    status_.redraw();
}

void ScratchpadFeature::open(const std::string& line) {
    std::string why;
    if (!show(&why)) return status_.notify("The scratchpad: " + why, 1);
    append(line, false);
}

void ScratchpadFeature::add() {
    std::vector<std::string> rows, groups;
    for (const CalcPreset& p : calc_presets()) rows.emplace_back(p.name), groups.emplace_back(p.group);
    status_.choose("Add a calculation", std::move(rows), [this](int i) {
        if (i < 0 || static_cast<size_t>(i) >= calc_presets().size()) return;
        std::string why;
        const Doc* const front = docs_.front_doc();
        if ((!is_page(front) || front->read_only) && !show(&why)) return status_.notify("The scratchpad: " + why, 1);
        append(std::string(calc_presets()[static_cast<size_t>(i)].text), true);
    });
    status_.find_notes(std::move(groups));
}

void ScratchpadFeature::answer() {
    const Doc* const d = docs_.front_doc();
    if (!is_page(d)) return status_.notify("Put the cursor on a line of the scratchpad first (Calculator\xE2\x80\xA6 opens it)", 1);
    const Page& p = page_of(*d);
    const u64 line = docs_.front_cursor_line();
    if (line >= p.lines.size() || p.lines[line].kind != CalcLine::kAnswer) return status_.notify("This line has no answer", 1);
    std::vector<std::string> rows, notes;
    for (const CalcForm& f : p.lines[line].forms) rows.push_back(f.text), notes.push_back(f.note);
    const Doc* const to = docs_.find_doc(from_);
    const bool there = to && !to->read_only;
    status_.find_preview_item(there ? "Put in the code" : "Copy", rows, 0, nullptr, [this, rows](int i) {
        if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
        const std::string& text = rows[static_cast<size_t>(i)];
        if (const Doc* code = docs_.find_doc(from_); code && !code->read_only) {
            layout_.tab_focus(from_);
            docs_.paste(text);
            return status_.redraw();
        }
        input_.clip_set(text);
        status_.notify("Copied " + text);
    }, nullptr);
    status_.find_notes(std::move(notes));
}

void ScratchpadFeature::marks(FrameDesc& fd) {
    std::erase_if(pages_, [&](const auto& p) { return !docs_.find_doc(p.first); });
    for (auto& [id, p] : pages_)
        if (p.notes.size() > 500) p.notes.clear();  // (before any split's: the frame points into them)
    notes_.resize(kMaxViews), decos_.resize(kMaxViews);
    const Doc* const front = docs_.front_doc();
    const u64 now = now_ns(), font = frame_.font().generation();
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* const d = docs_.find_doc(g.doc);
        if (!is_page(d)) continue;
        Page& p = page_of(*d);
        std::vector<GridNote>& notes = notes_[vi];
        std::vector<GridDeco>& decos = decos_[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        decos.assign(g.decos.begin(), g.decos.end());
        struct Words {
            const std::string& text;
            u32 ink;
        };
        // (`own`: the frame's notes point into a page's, which stay where they are.)
        const auto say = [&](u64 line, u32 col, std::initializer_list<Words> words) {
            std::string key;
            u32 wide = 0;
            for (const Words& w : words) key += std::to_string(w.ink) + w.text + "\n", wide += width_of(w.text);
            Page::Note& n = p.notes[key];
            if (n.font != font || n.cells.empty()) {
                TextBox box;
                box.resize(std::min<u32>(wide, 200), 1);
                u32 at = 0;
                for (const Words& w : words) at = box.put(frame_.font(), 0, at, w.text, w.ink);
                n.cells = std::move(box.cells), n.font = font;
            }
            for (const GridNote& x : notes)
                if (x.line == line && x.row < 0) col = std::max(col, x.col + x.count + 2);
            notes.push_back({line, col, n.cells.data(), static_cast<u32>(n.cells.size())});
        };
        static const std::string kEquals = "= ", kLarge = "too long a page to work out";
        if (p.large && g.top_line == 0) say(0, d->ed.col_between(0, d->ed.line_end(0)) + 3, {{kLarge, kInkMuted}});
        // (One column for the answers, nearer where the split is too narrow to
        // have them all there; the font is the split's own, if it is zoomed.)
        const u32 cell = static_cast<u32>(std::max(1, (fd.views[vi].font ? *fd.views[vi].font : frame_.font()).cell_w()));
        const u32 room = static_cast<u32>(std::max(0, fd.views[vi].w)) / cell + g.first_col - 1;  // (the last is under the scroll bar)
        const u64 end = std::min<u64>({g.bottom(), p.lines.size(), d->ed.buf.line_count()});
        const u64 typing = d == front && p.typed_ns && now < p.typed_ns + kWrongAfter ? docs_.front_cursor_line() : ~0ull;
        for (u64 line = g.top_line; line < end; ++line) {
            const CalcLine& l = p.lines[line];
            if (l.kind == CalcLine::kNothing) continue;
            const std::string after = l.note.empty() ? "" : "   " + l.note;
            const u32 wide = l.kind == CalcLine::kAnswer ? p.widest : width_of(l.text);
            const u32 col = std::max(std::min(p.column + 3, room > wide ? room - wide : 0), p.ends[line] + 2);
            if (l.kind == CalcLine::kAnswer) {
                say(line, col, {{kEquals, kInkMuted}, {l.text, kInkAccent}, {after, kInkMuted}});
                continue;
            }
            if (line == typing) continue;  // (said once it has been typed)
            const u64 start = d->ed.buf.line_start(line);
            decos.push_back({line, d->ed.col_between(start, start + l.from), d->ed.col_between(start, start + l.to), 1});
            say(line, col, {{l.text, kInkDiagnostic}});
        }
        g.notes = notes;
        g.decos = decos;
    }
}

// The scratchpad's own page written, if it has changes, and its file none
// that are not here (those are asked about, as any file's: Cmd+S).
void ScratchpadFeature::save() {
    const std::string path = pages_.empty() ? std::string() : pad_path();  // (none open: nothing to look for)
    const u64 pad = path.empty() ? 0 : layout_.open_id(path);
    Doc* const d = pad ? docs_.find_doc(pad) : nullptr;
    if (!is_page(d) || !d->ed.modified() || d->read_only || d->disk_moved || d->gone || stamp_of(d->ed.path) != d->disk_stamp) return;
    std::string err;
    if (d->ed.save(&err)) d->disk_stamp = stamp_of(d->ed.path);
    status_.redraw();
}

int ScratchpadFeature::wait_ms() const {
    const u64 now = now_ns();
    int least = -1;
    const auto until = [&](u64 due) {
        const int ms = now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1;
        if (least < 0 || ms < least) least = ms;
    };
    for (const auto& [id, p] : pages_) {
        if (!p.typed_ns || now >= p.typed_ns + kSaveAfter) continue;  // (tick has seen to it)
        if (now < p.typed_ns + kWrongAfter) until(p.typed_ns + kWrongAfter);
        until(p.typed_ns + kSaveAfter);
    }
    return least;
}

void ScratchpadFeature::tick() {
    const u64 now = now_ns();
    bool paused = false;
    for (auto& [id, p] : pages_) {
        if (!p.typed_ns) continue;
        if (now >= p.typed_ns + kWrongAfter) status_.redraw();
        if (now < p.typed_ns + kSaveAfter) continue;
        p.typed_ns = 0;
        paused = true;
    }
    if (paused) save();
}

std::vector<std::string> ScratchpadFeature::hover(u64 off) {
    const Doc* const d = docs_.front_doc();
    if (!is_page(d) || off > d->ed.buf.size()) return {};
    const Page& p = page_of(*d);
    const u64 line = d->ed.buf.line_of(off);
    if (line >= p.lines.size() || p.lines[line].kind == CalcLine::kNothing) return {};
    if (p.lines[line].kind == CalcLine::kWrong) return {p.lines[line].text};
    std::vector<std::string> out;
    for (const CalcForm& f : p.lines[line].forms) out.push_back(f.text + (f.note.empty() ? "" : "  (" + f.note + ")"));
    return out;
}

std::string ScratchpadFeature::dump() {
    const Doc* const d = docs_.front_doc();
    if (!is_page(d)) return "no page";
    const Page& p = page_of(*d);
    std::string out;
    for (size_t i = 0; i < p.lines.size(); ++i)
        if (const CalcLine& l = p.lines[i]; l.kind != CalcLine::kNothing)
            out += (out.empty() ? "" : " | ") + std::to_string(i + 1) + (l.kind == CalcLine::kWrong ? "! " : ": ") + l.text + (l.note.empty() ? "" : " (" + l.note + ")");
    return out.empty() ? "nothing" : out;
}

}  // namespace blit
