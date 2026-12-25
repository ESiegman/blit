// Pinned outputs (appcellpins.hpp).
#include "appcellpins.hpp"

#include <SDL3/SDL_events.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>

#include "appmarkdown.hpp"
#include "appnotebook.hpp"
#include "appnoterun.hpp"
#include "doc.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "nbview.hpp"
#include "notebook.hpp"
#include "notesaid.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 8u << 20;
constexpr size_t kMostPins = 200;  // (of a file)

using Said = std::vector<NoteSaid>;

std::string pins_dir() { return blit_state_dir().empty() ? std::string() : blit_state_dir() + "/pins"; }
std::string picture_of(const std::string& name) { return pins_dir() + "/pictures/" + name; }

// Where a file's pins are kept: by its path.
std::string pins_file(const std::string& path) {
    u64 h = 1469598103934665603ull;
    for (const char c : path) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.json", static_cast<unsigned long long>(h));
    return pins_dir() + "/" + name;
}

std::string whole_path(const Doc& d) { return d.ed.path.empty() ? std::string() : full_path(d.ed.path); }
std::string file_name(const Doc& d) { return d.ed.path.empty() ? d.title.empty() ? "untitled" : d.title : d.ed.path.substr(d.ed.path.find_last_of("/\\") + 1); }

bool nothing(const std::shared_ptr<const std::string>& outputs) { return !outputs || str_trim(*outputs).empty() || str_trim(*outputs) == "[]"; }

// A path in a Markdown link.
std::string in_link(const std::string& path) {
    std::string out;
    for (const char c : path) {
        char b[4];
        if (std::string_view("%?#<>\\ ").find(c) == std::string_view::npos) out += c;
        else std::snprintf(b, sizeof b, "%%%02X", static_cast<unsigned>(static_cast<u8>(c))), out += b;
    }
    return out;
}

std::string time_said(i64 when) {
    char b[40] = "";
    const std::time_t t = when;
    std::tm tm{};
    if (::localtime_r(&t, &tm)) std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm);
    return b;
}

// Every file of pins but one (`but`, its file; "" for none).
template <class F>
void each_file(const std::string& but, F each) {
    for (const FsEntry& e : fs_list(pins_dir())) {
        const std::string file = pins_dir() + "/" + e.name;
        std::string text;
        CellPins pins;
        if (!e.dir && e.name.ends_with(".json") && file != but && fs_read(file, &text, 64u << 20) && cell_pins_read(text, &pins)) each(file, pins);
    }
}

}  // namespace

struct CellPinsFeature::Open {
    std::string path;
    bool read = false;
    CellPins pins;
    bool dirty = false;  // where the pins' cells are has changed since they were written
    // The cells, as of the text's revision and a notebook's outputs.
    u64 rev = ~0ull, gen = 0;
    bool note = false;
    std::vector<PinnedCell> cells;
    std::vector<u64> ends;  // (the line after what is saved under each)
    std::vector<NotebookFeature::Gave> gave;            // (a notebook's)
    std::vector<std::shared_ptr<const Said>> said;      // (a note's; null: nothing)
    std::vector<int> placed;
    // A notebook's outputs read on a worker, by the outputs (held: their address is the key).
    struct Reading {
        std::shared_ptr<const std::string> outputs;
        std::shared_ptr<const Said> said;  // (null: not yet)
    };
    std::map<const std::string*, Reading> readings;
    // The comparison: its tab, the pin on show, and what it was made of.
    u64 tab = 0;
    size_t which = 0;
    std::string made;
    std::string shown;
    // The marks after the cells' first lines, of these words.
    std::vector<std::pair<int, std::string>> words;
    u32 font = ~0u;
    std::vector<std::vector<u32>> mark_cells;

    // What a cell has given (null: nothing, or it is still being read: *wait).
    const Said* now(int cell, bool* wait = nullptr) const {
        if (cell < 0) return nullptr;
        const size_t c = static_cast<size_t>(cell);
        if (note) return said[c].get();
        if (nothing(gave[c].outputs)) return nullptr;
        const auto it = readings.find(gave[c].outputs.get());
        const Said* const s = it == readings.end() ? nullptr : it->second.said.get();
        if (!s && wait) *wait = true;
        return s;
    }
    // The pins by their cells' order, then by when they were pinned.
    std::vector<size_t> order() const {
        std::vector<size_t> all(pins.pins.size());
        for (size_t k = 0; k < all.size(); ++k) all[k] = k;
        std::ranges::stable_sort(all, {}, [&](size_t k) { return std::pair(placed[k] < 0 ? static_cast<int>(cells.size()) : placed[k], pins.pins[k].when); });
        return all;
    }
};

CellPinsFeature::CellPinsFeature(BufferAccess& docs, LayoutAccess& layout, TaskRunner& tasks, Status& status, NotebookAccess& views, NotebookFeature& notebooks,
                                 NoteRunFeature& notes, MarkdownFeature& pages)
    : docs_(docs), layout_(layout), tasks_(tasks), status_(status), views_(views), notebooks_(notebooks), notes_(notes), pages_(pages) {}
CellPinsFeature::~CellPinsFeature() = default;

// The file the commands are for: the one in front, the notebook whose view
// is, or the one whose comparison is (null: none).
Doc* CellPinsFeature::asked() {
    Doc* const front = docs_.front_doc();
    if (!front) return nullptr;
    for (const auto& [id, o] : open_)
        if (o->tab == front->id) return docs_.find_doc(id);
    Doc* const d = views_.nb_of(*front);
    return d ? d : front->has_own_text() && !front->loading ? front : nullptr;
}

// What is known of a file, its pins read the first time.
CellPinsFeature::Open& CellPinsFeature::open(Doc& d) {
    std::unique_ptr<Open>& o = open_[d.id];
    if (!o) o = std::make_unique<Open>();
    const std::string path = whole_path(d);
    if (o->read && o->path == path) return *o;
    const bool had = o->read && !o->pins.pins.empty();
    o->read = true;
    o->path = path;
    if (had) {  // (saved for the first time, or under another name: they go with it)
        o->pins.path = path;
        keep(d, *o, true);
        return *o;
    }
    std::string text;
    if (path.empty() || pins_dir().empty() || !fs_read(pins_file(path), &text, 64u << 20) || !cell_pins_read(text, &o->pins) || o->pins.path != path) o->pins = {path, {}};
    o->rev = ~0ull;
    return *o;
}

// The pins written, where they are other than they were.
void CellPinsFeature::keep(Doc& d, Open& o, bool changed) {
    (void)d;
    o.dirty = false;
    if (!changed || o.path.empty() || pins_dir().empty()) return;
    const std::string file = pins_file(o.path);
    std::string err;
    if (o.pins.pins.empty()) {
        std::error_code ec;
        std::filesystem::remove(file, ec);
        return;
    }
    if (!fs_mkdirs(pins_dir(), &err) || !fs_write(file, cell_pins_write(o.pins), &err)) status_.notify("The pins were not kept: " + err, 2);
}

// The cells as the text is now, which each pin is of, and what those have given.
void CellPinsFeature::refresh(Doc& d, Open& o) {
    u64 gen = 0;
    (void)notebooks_.model(d, &gen);  // (a note, a script not run in a kernel: 0)
    if (o.rev == d.ed.revision() && o.gen == gen) return;
    o.rev = d.ed.revision(), o.gen = gen;
    o.cells.clear(), o.ends.clear(), o.gave.clear(), o.said.clear();
    o.note = notes_.runs(d);
    if (o.note) {
        std::vector<NoteRunCell> all = note_run_cells(d.ed.buf.text(0, d.ed.buf.size()));
        o.cells = cell_pins_note(all);
        for (NoteRunCell& c : all) {
            o.ends.push_back(std::max(c.end, c.cell.end));
            for (NoteSaid& s : c.said) s.line = s.end = 0;
            o.said.push_back(c.said.empty() ? nullptr : std::make_shared<const Said>(std::move(c.said)));
        }
    } else if (notebooks_.has_cells(d)) {
        notebooks_.code_cells(d, &o.cells, &o.gave);
        for (const PinnedCell& c : o.cells) o.ends.push_back(c.end);
    }
    o.placed = cell_pins_placed(o.pins.pins, o.cells);
    for (size_t k = 0; k < o.placed.size(); ++k) {
        if (o.placed[k] < 0) continue;
        const PinnedCell& c = o.cells[static_cast<size_t>(o.placed[k])];
        CellPin& p = o.pins.pins[k];
        if (p.seen != c.code || p.nth != c.nth) p.seen = c.code, p.nth = c.nth, o.dirty = true;
        if (!o.note) read_now(d, o, static_cast<size_t>(o.placed[k]));
    }
    std::set<const std::string*> held;
    for (const NotebookFeature::Gave& g : o.gave) held.insert(g.outputs.get());
    std::erase_if(o.readings, [&](const auto& r) { return r.second.said && !held.contains(r.first); });
}

void CellPinsFeature::work(const std::string& path, std::function<std::function<void()>(std::stop_token)> what) {
    ++working_;
    auto all = [this, what = std::move(what)](std::stop_token stop) -> std::function<void()> {
        return [this, then = what(stop)] {
            --working_;
            then();
            status_.redraw();
        };
    };
    if (!is_remote(path)) return tasks_.job(std::move(all));
    if (!tasks_.remote_errand(std::move(all))) --working_, status_.notify("The other machine cannot be reached", 1);
}

// A notebook's cell's outputs read as a note has them, on a worker: its
// pictures written to blit's cache, as its view does.
void CellPinsFeature::read_now(Doc& d, Open& o, size_t cell) {
    const std::shared_ptr<const std::string> outputs = o.gave[cell].outputs;
    if (nothing(outputs) || o.readings.contains(outputs.get())) return;
    o.readings[outputs.get()].outputs = outputs;
    std::map<i64, u32> nth;  // (Jupyter's counts, which another run changes, as the cells' places)
    for (size_t k = 0; k < o.gave.size(); ++k)
        if (o.gave[k].count >= 0) nth[o.gave[k].count] = o.cells[k].nth;
    work({}, [this, outputs, nth, id = d.id](std::stop_token) -> std::function<void()> {
        auto said = std::make_shared<const Said>(note_said(nb_outputs(*outputs, markdown_keep_picture), [&](i64 n) {
            const auto it = nth.find(n);
            return it == nth.end() ? 0u : it->second;
        }));
        return [this, outputs, said, id] {
            const auto it = open_.find(id);
            if (it == open_.end()) return;
            if (const auto r = it->second->readings.find(outputs.get()); r != it->second->readings.end()) r->second.said = said;
        };
    });
}

int CellPinsFeature::cell_at_cursor(const Doc& d, const Open& o) const {
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    for (size_t k = 0; k < o.cells.size(); ++k)
        if (line >= o.cells[k].line && line < o.ends[k]) return static_cast<int>(k);
    return -1;
}

// ---------------------------------------------------------------- the commands

void CellPinsFeature::pin() {
    Doc* const d = asked();
    if (!d) return status_.notify("The tab in front has no cells", 1);
    Open& o = open(*d);
    refresh(*d, o);
    const int cell = cell_at_cursor(*d, o);
    if (cell < 0) return status_.notify(o.cells.empty() ? "The file has no cells that can be run" : "The cursor is in no cell that can be run", 1);
    const size_t c = static_cast<size_t>(cell);
    if (o.note ? notes_.busy(*d, o.cells[c].line) : o.gave[c].busy) return status_.notify("The cell is still running", 1);
    if (o.note ? !o.said[c] : nothing(o.gave[c].outputs))
        return status_.notify(!o.note && !d->nb ? "The cell's output is not kept here: Run the cell in a kernel (# %%) first" : "The cell has given nothing yet: run it first", 1);
    if (o.pins.pins.size() >= kMostPins) return status_.notify("The file has " + std::to_string(kMostPins) + " pins: unpin some first", 1);
    if (pins_dir().empty()) return status_.notify("There is no folder to keep pins in", 2);
    CellPin p;
    p.kind = o.cells[c].kind, p.code = p.seen = o.cells[c].code, p.nth = o.cells[c].nth;
    p.when = static_cast<i64>(std::time(nullptr));
    // (A notebook's outputs may not have been read yet; pictures are copied here, whatever becomes of the file's.)
    if (o.note) p.said = *o.said[c];
    else read_now(*d, o, c);
    std::map<std::string, std::string> from;
    for (const NoteSaid& s : p.said)
        if (s.kind == NoteSaid::kPicture) from[s.text] = notes_.picture_file(*d, s.text);
    const std::shared_ptr<const std::string> outputs = o.note ? nullptr : o.gave[c].outputs;
    std::map<i64, u32> nth;
    for (size_t k = 0; k < o.gave.size(); ++k)
        if (o.gave[k].count >= 0) nth[o.gave[k].count] = o.cells[k].nth;
    work(o.note && !from.empty() ? o.path : std::string(), [this, id = d->id, p, from, outputs, nth](std::stop_token) mutable -> std::function<void()> {
        if (outputs) {
            p.said = note_said(nb_outputs(*outputs, [&](std::string_view bytes, std::string_view kind) {
                                   const std::string path = markdown_keep_picture(bytes, kind);
                                   if (!path.empty()) from[path.substr(path.rfind('/') + 1)] = path;
                                   return path;
                               }),
                               [&](i64 n) {
                                   const auto it = nth.find(n);
                                   return it == nth.end() ? 0u : it->second;
                               });
        }
        std::string err;
        for (const auto& [name, path] : from) {
            std::string bytes;
            if (fs_kind(picture_of(name)) == 1) continue;
            if (!fs_read(path, &bytes, 64u << 20)) err = "its picture " + name + " cannot be read";
            else if (fs_mkdirs(pins_dir() + "/pictures", &err)) (void)fs_write(picture_of(name), bytes, &err);  // (err says if it was not)
            if (!err.empty()) break;
        }
        return [this, id, p, err] {
            if (!err.empty()) return status_.notify("Not pinned: " + err, 2);
            Doc* const x = docs_.find_doc(id);
            if (!x) return;
            Open& at = open(*x);
            if (std::ranges::any_of(at.pins.pins, [&](const CellPin& q) { return q.kind == p.kind && q.code == p.code && q.seen == p.seen && cell_said_same(q.said, p.said); }))
                return status_.notify("That is pinned already");
            at.pins.pins.push_back(p);
            at.rev = ~0ull;
            keep(*x, at, true);
            status_.notify("Pinned: the cell's first line says when a later run gives something else");
        };
    });
}

void CellPinsFeature::compare() {
    Doc* const d = asked();
    if (!d) return status_.notify("The tab in front has no cells", 1);
    Open& o = open(*d);
    refresh(*d, o);
    if (o.pins.pins.empty()) return status_.notify("Nothing is pinned here: Pin the cell's output first", 1);
    const Doc* const front = docs_.front_doc();
    if (front && front->id == o.tab) return;  // (it is on show)
    // The cell's last; it has none: the nearest above, else the first.
    const int cell = cell_at_cursor(*d, o);
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    std::optional<size_t> own, near;
    for (const size_t k : o.order()) {
        if (cell >= 0 && o.placed[k] == cell) own = k;
        if (!near || (o.placed[k] >= 0 && o.cells[static_cast<size_t>(o.placed[k])].line <= line)) near = k;
    }
    o.which = own ? *own : *near;
    if (!own) status_.notify("This cell has no pin: the one on show is another's");
    show(*d, o, true);
}

void CellPinsFeature::unpin() {
    Doc* const d = asked();
    if (!d) return status_.notify("The tab in front has no cells", 1);
    Open& o = open(*d);
    refresh(*d, o);
    const Doc* const front = docs_.front_doc();
    if (front && front->id == o.tab && o.which < o.pins.pins.size()) return remove(*d, o, o.which);
    const int cell = cell_at_cursor(*d, o);
    std::optional<size_t> last;
    for (const size_t k : o.order())
        if (cell >= 0 && o.placed[k] == cell) last = k;
    if (!last) return status_.notify("The cell has no pin", 1);
    remove(*d, o, *last);
}

void CellPinsFeature::remove(Doc& d, Open& o, size_t which) {
    std::vector<std::string> pictures;
    for (const NoteSaid& s : o.pins.pins[which].said)
        if (s.kind == NoteSaid::kPicture) pictures.push_back(s.text);
    const std::vector<size_t> order = o.order();
    const size_t at = static_cast<size_t>(std::ranges::find(order, which) - order.begin());
    const size_t next = order.size() < 2 ? 0 : order[at + 1 < order.size() ? at + 1 : at - 1];
    o.pins.pins.erase(o.pins.pins.begin() + static_cast<std::ptrdiff_t>(which));
    if (o.which == which) o.which = next;
    if (o.which > which) --o.which;
    o.rev = ~0ull;
    refresh(d, o);
    keep(d, o, true);
    // (Its pictures go too, unless another pin has them.)
    std::set<std::string> kept;
    for (const auto& [id, other] : open_)
        for (const CellPin& p : other->pins.pins)
            for (const NoteSaid& s : p.said) kept.insert(s.text);
    std::erase_if(pictures, [&](const std::string& name) { return kept.contains(name); });
    if (!pictures.empty())
        work({}, [pictures](std::stop_token) mutable -> std::function<void()> {
            each_file({}, [&](const std::string&, const CellPins& pins) {
                for (const CellPin& p : pins.pins)
                    for (const NoteSaid& s : p.said) std::erase(pictures, s.text);
            });
            std::error_code ec;
            for (const std::string& name : pictures) std::filesystem::remove(picture_of(name), ec);  // (one that stays is one more file)
            return [] {};
        });
    status_.notify(o.pins.pins.empty() ? "Unpinned: the file has no pins now" : "Unpinned");
    if (o.tab && !docs_.find_doc(o.tab)) o.tab = 0;
    if (o.tab && o.pins.pins.empty()) layout_.tabs_close({std::exchange(o.tab, 0)});
    else if (o.tab) show(d, o, false);
    status_.redraw();
}

// ---------------------------------------------------------------- the comparison

// The pin chosen against its cell now, in its tab: made, or made again
// where it says something else than it did.
void CellPinsFeature::show(Doc& d, Open& o, bool to_front) {
    if (o.tab && !docs_.find_doc(o.tab)) o.tab = 0;
    if ((!o.tab && !to_front) || o.pins.pins.empty()) return;
    o.which = std::min(o.which, o.pins.pins.size() - 1);
    const CellPin& pin = o.pins.pins[o.which];
    const int cell = o.placed[o.which];
    bool wait = false;
    const Said* const now = o.now(cell, &wait);
    if (wait && o.tab && !to_front) return;  // (being read: as it was until then)
    // (Made again only where what it says may be another: this is asked each frame.)
    std::string of = std::to_string(o.rev) + " " + std::to_string(o.gen) + " " + std::to_string(o.which) + " " + std::to_string(o.pins.pins.size()) + " " + std::to_string(pin.when) + (now ? " now" : "");
    if (o.tab && !to_front && of == o.shown) return;
    o.shown = std::move(of);
    const std::vector<size_t> order = o.order();
    PinPage p;
    p.file = file_name(d);
    p.pin = &pin;
    p.which = static_cast<size_t>(std::ranges::find(order, o.which) - order.begin()), p.count = order.size();
    p.when = time_said(pin.when);
    p.cell = cell < 0 ? nullptr : &o.cells[static_cast<size_t>(cell)];
    p.now = now;
    p.picture = [&](const std::string& name, bool pinned) {
        if (pinned) return in_link(picture_of(name));
        if (!o.note) return in_link(cache_dir() + "/pictures/" + name);
        std::string host, there, path = notes_.picture_file(d, name);
        return in_link(split_remote(path, &host, &there) ? there : path);
    };
    // (Scrolled where it was while it is the same pin's.)
    const std::string made = std::to_string(pin.when) + " " + std::to_string(o.which);
    MdPage page;
    page.text = cell_pin_page(p);
    page.path = o.path;
    page.beside = true;
    page.stay = o.made == made;
    page.key = [this, id = d.id](const SDL_KeyboardEvent& k) { return page_key(id, k); };
    o.made = made;
    o.tab = pages_.page(o.tab, "Pinned: " + p.file, std::move(page));
    if (to_front) layout_.tab_to_front(o.tab);
    status_.redraw();
}

bool CellPinsFeature::page_key(u64 doc, const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_LEFT && k.key != SDLK_RIGHT && k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER && k.key != SDLK_X) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    Doc* const d = docs_.find_doc(doc);
    if (!d) return status_.notify("Its file is closed: open it and compare again", 1), true;
    Open& o = open(*d);
    refresh(*d, o);
    if (o.pins.pins.empty()) return true;
    o.which = std::min(o.which, o.pins.pins.size() - 1);
    if (k.key == SDLK_X) return remove(*d, o, o.which), true;
    if (k.key == SDLK_LEFT || k.key == SDLK_RIGHT) {
        const std::vector<size_t> order = o.order();
        const size_t at = static_cast<size_t>(std::ranges::find(order, o.which) - order.begin());
        if (k.key == SDLK_LEFT ? at > 0 : at + 1 < order.size()) o.which = order[k.key == SDLK_LEFT ? at - 1 : at + 1], show(*d, o, false);
        return true;
    }
    if (o.placed[o.which] < 0) return status_.notify("Its cell is not in the file any more", 1), true;
    const u64 line = std::min(o.cells[static_cast<size_t>(o.placed[o.which])].first, d->ed.buf.line_count() - 1);
    docs_.show_doc(d->id);
    docs_.vim_attach();
    d->ed.move_to(d->ed.buf.line_start(line), false);
    docs_.cursor_shown();
    return true;
}

// ---------------------------------------------------------------- what is on show

void CellPinsFeature::marks(FrameDesc& fd, Font& font) {
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* const d = docs_.find_doc(g.doc);
        if (!d || fd.views[vi].buf != &d->ed.buf || !d->has_own_text() || d->loading || d->ed.buf.size() > kMostText) continue;
        Open& o = open(*d);
        if (o.pins.pins.empty()) {
            o.words.clear();
            continue;
        }
        refresh(*d, o);
        if (o.dirty && !d->ed.modified()) keep(*d, o, true);  // (as the file is on the disk)
        // Each pinned cell's last pin against what it gives.
        std::map<int, size_t> last;
        for (const size_t k : o.order())
            if (o.placed[k] >= 0) last[o.placed[k]] = k;
        const bool busy = o.note && notes_.busy(*d);
        std::vector<std::pair<int, std::string>> words;
        for (const auto& [cell, k] : last) {
            const PinnedCell& c = o.cells[static_cast<size_t>(cell)];
            const bool runs = o.note ? busy && notes_.busy(*d, c.line) : o.gave[static_cast<size_t>(cell)].busy;
            const Said* const now = runs ? nullptr : o.now(cell);
            words.emplace_back(cell, !now ? "pinned" : cell_said_same(o.pins.pins[k].said, *now) ? "= as pinned" : "\xE2\x89\xA0 not as pinned");
        }
        if (words != o.words || o.font != font.generation()) {
            o.words = words, o.font = font.generation();
            o.mark_cells.clear();
            for (const auto& [cell, said] : words) {
                TextBox box;
                box.resize(width_of(said), 1);
                const Ink ink = said.starts_with("\xE2") ? ink::kWarning : ink::kMuted;
                box.put(font, 0, 0, said, ink.ink, ink.style);
                o.mark_cells.push_back(std::move(box.cells));
            }
        }
        std::vector<GridNote>& all = marks_[vi];
        all.assign(g.notes.begin(), g.notes.end());
        for (size_t k = 0; k < words.size(); ++k) {
            const u64 line = o.cells[static_cast<size_t>(words[k].first)].line;
            u32 col = d->ed.col_between(d->ed.buf.line_start(line), d->ed.line_end(line)) + 3;
            for (const GridNote& n : g.notes)
                if (n.line == line && n.row < 0) col = std::max(col, n.col + n.count + 2);
            u32 count = static_cast<u32>(o.mark_cells[k].size());
            if (g.wrap_cols) count = std::min(count, g.wrap_cols - std::min(g.wrap_cols, col));  // (not over the scroll bar)
            if (count) all.push_back({line, col, o.mark_cells[k].data(), count});
        }
        g.notes = all;
    }
    // The comparisons on show, as their cells are now (a file's behind another tab too).
    for (const auto& [id, o] : open_) {
        if (!o->tab) continue;
        Doc* const d = docs_.find_doc(id);
        if (!d || !docs_.find_doc(o->tab)) {
            o->tab = 0;
            continue;
        }
        refresh(*d, *o);
        show(*d, *o, false);
    }
}

void CellPinsFeature::forget(const Doc& d) {
    const auto it = open_.find(d.id);
    if (it == open_.end()) return;
    if (it->second->dirty && !d.ed.modified()) keep(*docs_.find_doc(d.id), *it->second, true);
    open_.erase(it);
}

// Files renamed or moved (a folder, with all in it): their pins with them.
void CellPinsFeature::files_moved(const std::vector<std::pair<std::string, std::string>>& moves) {
    if (pins_dir().empty()) return;
    work({}, [moves](std::stop_token) -> std::function<void()> {
        each_file({}, [&](const std::string& file, CellPins& pins) {
            for (const auto& [from, to] : moves) {
                if (pins.path != from && !pins.path.starts_with(from + "/")) continue;
                pins.path = to + pins.path.substr(from.size());
                std::string err;
                const std::string moved = pins_file(pins.path);
                if (fs_kind(moved) == 1 || fs_write(moved, cell_pins_write(pins), &err)) {  // (there already: its tab was open)
                    std::error_code ec;
                    std::filesystem::remove(file, ec);
                }
                break;
            }
        });
        return [] {};
    });
}

std::string CellPinsFeature::dump() {
    Doc* const d = asked();
    if (!d) return "none\n";
    Open& o = open(*d);
    refresh(*d, o);
    std::string out;
    for (const size_t k : o.order()) {
        const CellPin& p = o.pins.pins[k];
        const Said* const now = o.now(o.placed[k]);
        out += (o.placed[k] < 0 ? "gone" : std::to_string(o.cells[static_cast<size_t>(o.placed[k])].line + 1)) + " " + p.kind + std::to_string(p.nth) + (!now ? " none" : cell_said_same(p.said, *now) ? " same" : " differs");
        for (const NoteSaid& s : p.said) out += std::string(" ") + "TEMP"[s.kind] + ":" + s.text.substr(0, s.text.find('\n'));
        out += "\n";
    }
    return out + "marks:" + [&] {
        std::string said;
        for (const auto& [cell, words] : o.words) said += " " + std::to_string(cell < static_cast<int>(o.cells.size()) ? o.cells[static_cast<size_t>(cell)].line + 1 : 0) + "[" + words + "]";
        return said;
    }() + "\n";
}

}  // namespace blit
