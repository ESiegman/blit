// Binary messages as a tree beside their bytes: "Read the bytes as
// messages…" on a file in front (a file, its hex view, a program in the
// binary inspector) lists what its bytes can be read as, the likeliest
// first: the formats blit knows (msg_formats), each message of a .proto of
// the project's, each Kaitai Struct description (.ksy) there. The one chosen
// opens the file's hex view and, beside it, a tab of the values read, a line
// each. The value the cursor is on is lit in the hex view, which scrolls to
// it; with the hex view in front, the value whose bytes the cursor is among
// is gone to in the tree. Bytes edited are read again as they are typed, and
// so is everything when the .proto or the .ksy it is read by is saved. Keys
// in the tree's tab:
//
//   Enter, za     open or close the message or list on the line ("… more":
//                 the next of them)
//   zo zc zR zM   open, close, open all, close all
//   t             the value's bytes read in the next way they can be
//   x             to its bytes, in the hex view
//   d             to the line that describes it, in the .proto or the .ksy
//   e             to the next value that could not be read
//   yp yy         copy the value's path; the value, as JSON
//   r             read again as something else
//
// Reading is on a worker, and so is what waits until it is asked for (a
// .ksy's instances: MsgTree::more); while a tree is being added to there,
// nothing here looks at it.
#include <algorithm>
#include <cstdio>
#include <utility>

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_keycode.h>

#include "appmessages.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "hexrows.hpp"
#include "ksyfile.hpp"
#include "protofile.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMost = 64u << 20;            // (a file's bytes: as the hex view's)
constexpr u64 kDescriptionMost = 4u << 20;  // (a .proto's or a .ksy's)
constexpr size_t kDescriptionsMost = 400;   // (of a project's, listed)
constexpr u64 kPauseNs = 250'000'000;       // (typing in the bytes has paused)
constexpr u32 kOpenedMost = 200'000;        // (read by "open all" of what waits, at most)

std::string hex_of(u64 v) {
    char s[24];
    std::snprintf(s, sizeof s, "0x%llx", static_cast<unsigned long long>(v));
    return s;
}

bool description(const std::string& path, std::string* text) { return fs_read(path, text, kDescriptionMost); }

std::string beside(const std::string& path, const std::string& root) {
    return !root.empty() && path.starts_with(root + "/") ? path.substr(root.size() + 1) : path;
}

bool under(const MsgTree& t, u32 n, u32 node) {
    while (n != MsgNode::kNone && n != node) n = t[n].parent;
    return n == node;
}

}  // namespace

struct MessagesFeature::View {
    std::string path, name;
    MsgAsk ask;
    u64 hex = 0, tree = 0;  // its two tabs
    std::unique_ptr<MsgPage> page;
    // Under way on a worker: the file read (the page is still the last
    // reading's), or more of the page's tree (which is the worker's until
    // it is back).
    bool reading = false, adding = false;
    bool again = false;  // (and to be read once more after: something changed meanwhile)
    std::stop_source stop;
    u64 read_rev = ~0ull;                   // the revision of the hex view's text that was read
    u64 seen_rev = ~0ull, changed_ns = 0;   // and the last one seen, and when
    std::pair<u64, u64> seen{};             // the tab in front, and the line or the byte its cursor was on, when they were last linked
    u32 lit = MsgNode::kNone;
    bool z = false, y = false;

    bool ready() const { return page && !adding; }
    u64 revision(BufferAccess& docs) const {
        const Doc* d = hex ? docs.find_doc(hex) : nullptr;
        return d ? d->ed.revision() : ~0ull;
    }
};

struct MessagesFeature::Row {
    std::string text, note;
    std::function<void()> act;
};

MessagesFeature::MessagesFeature(BufferAccess& docs, PanelHost& panels, LayoutAccess& layout, TaskRunner& tasks, Status& status, Workspace& workspace, ViewAccess& views)
    : docs_(docs), panels_(panels), layout_(layout), tasks_(tasks), status_(status), workspace_(workspace), views_(views) {}

MessagesFeature::~MessagesFeature() {
    for (const Shared& v : open_) v->stop.request_stop();
}

MessagesFeature::Shared MessagesFeature::of_tree(u64 doc) const {
    for (const Shared& v : open_)
        if (doc && v->tree == doc) return v;
    return nullptr;
}

MessagesFeature::Shared MessagesFeature::of_file(const std::string& path) const {
    for (const Shared& v : open_)
        if (v->path == path) return v;
    return nullptr;
}

bool MessagesFeature::busy() const {
    return std::ranges::any_of(open_, [](const Shared& v) { return v->reading || v->adding; });
}

// ---------------------------------------------------------------- what to read, and as what

void MessagesFeature::open() {
    Doc* d = docs_.front_doc();
    if (!d) return;
    std::string path = views_.hex_file(d->id);
    if (const Shared v = of_tree(d->id)) path = v->path;
    if (path.empty() && !d->file().empty()) path = full_path(d->file());
    if (path.empty()) return status_.notify("Read the bytes as messages: the tab in front has no file", 1);
    std::string bytes, why;
    const u64 hex = views_.hex_tab(path);
    if (hex ? !views_.hex_bytes(hex, &bytes, &why) : !fs_read_whole(path, &bytes, &why, kMost, {})) return status_.notify("Cannot read " + path + (why.empty() ? "" : ": " + why), 1);
    if (bytes.empty()) return status_.notify(std::string(base_name(path)) + " is empty", 1);
    choose(path, std::make_shared<const std::string>(std::move(bytes)), 0, hex ? views_.hex_cursor(hex) : 0);
}

void MessagesFeature::pick(const std::string& prompt, std::vector<Row> rows) {
    std::vector<std::string> items, notes;
    for (const Row& r : rows) items.push_back(r.text), notes.push_back(r.note);
    status_.choose(prompt, std::move(items), [rows = std::move(rows)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < rows.size()) rows[static_cast<size_t>(i)].act();
    });
    status_.find_notes(std::move(notes));
}

// What the bytes from `from` on can be read as, the likeliest first.
void MessagesFeature::choose(const std::string& path, std::shared_ptr<const std::string> bytes, u64 from, u64 cursor) {
    MsgAsk ask;
    ask.bytes = bytes;
    ask.from = from;
    ask.file = description;
    ask.roots = workspace_.extra_folders();
    const std::string root = workspace_.work_root();
    if (!root.empty()) ask.roots.insert(ask.roots.begin(), root);

    std::vector<Row> rows;
    const std::string name(base_name(path));
    const std::string ending = name.find('.') == std::string::npos ? "" : str_lower(name.substr(name.rfind('.') + 1));
    // The descriptions there are: the project's, or those beside the file.
    std::vector<std::string> found = files_under(root.empty() ? std::string(parent_of(path)) : root, {".ksy", ".proto"}, 8, kDescriptionsMost);
    if (!root.empty() && !path.starts_with(root + "/"))
        for (std::string& f : files_under(std::string(parent_of(path)), {".ksy", ".proto"}, 1, kDescriptionsMost)) found.push_back(std::move(f));
    std::ranges::sort(found);
    std::vector<Row> fitting, rest;
    for (const std::string& f : found) {
        MsgAsk a = ask;
        a.description = f;
        const std::string where = beside(f, root);
        if (f.ends_with(".proto")) {
            rest.push_back({"A message of " + std::string(base_name(f)) + "\xE2\x80\xA6", where, [this, a, path] { choose_message(a, path); }});
            continue;
        }
        std::string text, title;
        std::vector<std::string> endings;
        if (!description(f, &text) || !ks_about(text, &title, &endings)) continue;  // (one that is no Kaitai description)
        a.format = msg_format("kaitai");
        const bool fits = !ending.empty() && std::ranges::any_of(endings, [&](const std::string& e) { return str_lower(e) == ending; });
        (fits ? fitting : rest).push_back({title.empty() ? std::string(base_name(f)) : title, fits ? "." + ending + " files, " + where : where, [this, a, path] { start(path, a); }});
    }
    for (Row& r : fitting) rows.push_back(std::move(r));
    // The formats read alone: the one its name or its bytes say, then the others.
    const std::string_view read = std::string_view(*bytes).substr(from);
    const MsgFormat* guess = msg_guess(from ? std::string() : path, read);
    auto alone = [&](const MsgFormat& f) {
        MsgAsk a = ask;
        a.format = &f;
        rows.push_back({std::string(f.name), &f == guess ? "what its bytes look like" : f.fits && f.fits(read) ? "its bytes could be" : "", [this, a, path] { start(path, a); }});
    };
    if (guess && guess->description.empty()) alone(*guess);
    for (Row& r : rest) rows.push_back(std::move(r));
    for (const MsgFormat& f : msg_formats())
        if (f.description.empty() && &f != guess) alone(f);
    rows.push_back({"By a .proto or .ksy file elsewhere\xE2\x80\xA6", "", [this, ask, path] {
                        status_.ask_file("A .proto or .ksy file to read it by", std::string(parent_of(path)) + "/", [this, ask, path](const std::string& f) {
                            MsgAsk a = ask;
                            a.description = full_path(f);
                            if (f.ends_with(".proto")) return choose_message(std::move(a), path);
                            a.format = msg_format("kaitai");
                            start(path, std::move(a));
                        });
                    }});
    if (cursor && cursor != from && cursor < bytes->size())
        rows.push_back({"From the hex view's cursor on (" + hex_of(cursor) + ")\xE2\x80\xA6", "", [this, path, bytes, cursor] { choose(path, bytes, cursor, cursor); }});
    if (from) rows.push_back({"From the start\xE2\x80\xA6", "", [this, path, bytes, cursor] { choose(path, bytes, 0, cursor); }});
    pick("Read " + name + (from ? " from " + hex_of(from) + " on" : "") + " as", std::move(rows));
}

// Which of a .proto's messages the bytes are, one of them or a run of them.
void MessagesFeature::choose_message(MsgAsk ask, const std::string& path) {
    ProtoFile f;
    std::string why;
    if (!proto_file(ask.description, ask.roots, ask.file, &f, &why)) return status_.notify(why, 1);
    const std::string file(base_name(ask.description));
    if (f.own.empty()) return status_.notify(file + " has no messages", 1);
    const std::string_view read = std::string_view(*ask.bytes).substr(ask.from);
    const bool run = !msg_proto_fits(read) && msg_proto_stream_fits(read);
    std::vector<Row> one, many;
    for (const std::string& m : f.own) {
        MsgAsk a = ask;
        a.message = m;
        a.format = msg_format("proto");
        one.push_back({m, "", [this, a, path] { start(path, a); }});
        a.format = msg_format("proto-stream");
        many.push_back({m + ", one after another", "each with its length first", [this, a, path] { start(path, a); }});
    }
    std::vector<Row>&first = run ? many : one, &then = run ? one : many;
    for (Row& r : then) first.push_back(std::move(r));
    pick("Which message of " + file, std::move(first));
}

// ---------------------------------------------------------------- reading

void MessagesFeature::start(const std::string& path, MsgAsk ask) {
    Shared v = of_file(path);
    if (!v) {
        v = open_.emplace_back(std::make_shared<View>());
        v->path = path;
        v->name = base_name(path);
    }
    ask.chosen.clear();
    v->ask = std::move(ask);
    if (v->page && v->ready()) v->seen = {};
    read(v, false);
}

// The bytes read, on a worker. `again`: as they were, for bytes or a
// description that changed (what was open stays so, and the tabs where they are).
void MessagesFeature::read(const Shared& v, bool again) {
    if (v->reading || v->adding) {
        v->again = true;
        v->stop.request_stop();
        return;
    }
    v->hex = views_.hex_tab(v->path);
    if (v->hex) {
        std::string bytes, why;
        v->read_rev = v->seen_rev = v->revision(docs_);
        if (!views_.hex_bytes(v->hex, &bytes, &why)) {
            if (!again) status_.notify(why, 1);
            return;  // (a digit is missing, on its way: read once it is there)
        }
        v->ask.bytes = std::make_shared<const std::string>(std::move(bytes));
    }
    v->reading = true;
    v->stop = {};
    const std::string note = "Reading " + v->name + "\xE2\x80\xA6";
    if (!again) status_.notify(note);
    tasks_.job([this, v, again, note, ask = v->ask, stop = v->stop](std::stop_token closing) -> std::function<void()> {
        const std::stop_callback ends(closing, [stop]() mutable { stop.request_stop(); });
        auto tree = std::make_shared<MsgTree>();
        std::string why;
        const bool good = msg_read(ask, tree.get(), &why, stop.get_token());
        return [this, v, again, note, tree, why, good] {
            v->reading = false;
            status_.unnotify(note);
            if (std::exchange(v->again, false)) return read(v, again);  // (something changed meanwhile)
            if (!good) {
                status_.notify(why, 1);
                if (!v->page) std::erase(open_, v);
                return;
            }
            const bool first = !panels_.tab_open(v->tree);
            if (first && again) return forget(*v);  // (closed meanwhile)
            std::string title = v->name + " as " + std::string(v->ask.format->name);
            if (!v->ask.description.empty()) title = v->name + " by " + std::string(base_name(v->ask.description)) + (v->ask.message.empty() ? "" : ", " + v->ask.message);
            auto page = std::make_unique<MsgPage>(tree, title);
            if (v->page && again) page->carry(*v->page);
            v->page = std::move(page);
            v->lit = MsgNode::kNone;
            v->seen = {};
            if (first) {
                views_.hex_edit(v->path, v->ask.from, [this, v](bool there) { show_first(v, there); });
                return;
            } else {
                fill(*v, again ? MsgNode::kNone : 0);
                light(*v, v->page->node_at(static_cast<u64>(std::max<i64>(0, panels_.tab_cursor_line(v->tree)))), false);
            }
            if (!again) layout_.tab_focus(v->tree);
            read_more(v, MsgNode::kNone);
        };
    });
}

// The tree, read for the first time, beside the file's bytes once they are there.
void MessagesFeature::show_first(const Shared& v, bool there) {
    v->hex = there ? views_.hex_tab(v->path) : 0;
    if (!v->hex) return std::erase(open_, v), void();  // (it could not be opened, and that was said)
    if (panels_.tab_open(v->tree)) return;
    v->read_rev = v->seen_rev = v->revision(docs_);
    layout_.tab_focus(v->hex);  // (its bytes may have come later: the tree goes beside them)
    Doc* const d = layout_.new_doc_beside();
    d->title = "Messages: " + v->name;
    d->read_only = true;
    d->no_numbers = true;
    d->lang = "-";
    d->page_of = v->path;
    v->tree = d->id;
    fill(*v, 0);
    layout_.tab_focus(v->tree);
    read_more(v, MsgNode::kNone);
}

// What waits under the nodes that are open (all_of: under all there are of
// that node, to be opened) read, on a worker.
void MessagesFeature::read_more(const Shared& v, u32 all_of) {
    if (!v->ready() || v->reading) return;
    if (!v->page->tree().more) all_of = MsgNode::kNone;
    const std::vector<u32> some = v->page->unread();
    if (all_of == MsgNode::kNone && (some.empty() || !v->page->tree().more)) return;
    v->adding = true;
    v->stop = {};
    tasks_.job([this, v, all_of, some, stop = v->stop](std::stop_token closing) -> std::function<void()> {
        const std::stop_callback ends(closing, [stop]() mutable { stop.request_stop(); });
        MsgTree& t = v->page->tree();
        const std::shared_ptr<MsgMore> more = t.more;
        if (all_of == MsgNode::kNone)
            for (const u32 n : some) more->open(t, n, stop.get_token());
        else
            for (u32 n = all_of; n < t.nodes.size() && t.nodes.size() < kOpenedMost && !stop.stop_requested(); ++n)
                if (t[n].ref && under(t, n, all_of)) more->open(t, n, stop.get_token());
        return [this, v, all_of] {
            v->adding = false;
            if (std::exchange(v->again, false)) return read(v, true);
            if (!panels_.tab_open(v->tree)) return;
            if (all_of != MsgNode::kNone) v->page->open_all(all_of);
            v->seen = {};
            fill(*v);
            read_more(v, MsgNode::kNone);
        };
    });
}

// The tree's lines made again, the cursor on `to`'s (kNone: where it was).
void MessagesFeature::fill(View& v, u32 to) {
    Doc* const d = docs_.find_doc(v.tree);
    if (!d || !v.page) return;
    // (Where it was: on the node it was on, wherever its line is now.)
    const u32 was = v.page->node_at(d->ed.buf.line_of(d->ed.cursor()));
    const bool more = v.page->more_at(d->ed.buf.line_of(d->ed.cursor()));
    MsgPage::Text t = v.page->fill();
    const i64 line = to != MsgNode::kNone ? v.page->line_of(to) : was != MsgNode::kNone && !more ? v.page->line_of(was) : -1;
    panels_.view_fill(d->id, std::move(t.text), std::move(t.off), std::move(t.style), line, 0);
    d->style_bits[kMsgBad] = kInkDiagnostic << kCellInkShift;
}

void MessagesFeature::forget(View& v) {
    v.stop.request_stop();
    if (v.hex) views_.hex_light(v.hex, {}, false);
    std::erase_if(open_, [&](const Shared& o) { return o.get() == &v; });
}

void MessagesFeature::saved(const std::string& path) {
    if (!path.ends_with(".proto") && !path.ends_with(".ksy")) return;
    const std::string full = full_path(path);
    for (const Shared& v : std::vector(open_)) {
        // (One of those it imports as well.)
        const bool of_it = v->ask.description == full || (v->ready() && std::ranges::any_of(v->page->tree().files, [&](const std::string& f) { return full_path(f) == full; }));
        if (of_it) read(v, true);
    }
}

// ---------------------------------------------------------------- the tree and the bytes

int MessagesFeature::wait_ms() const {
    int wait = -1;
    for (const Shared& v : open_)
        if (v->changed_ns) {
            const u64 now = now_ns(), due = v->changed_ns + kPauseNs;
            const int ms = now >= due ? 0 : static_cast<int>((due - now) / 1'000'000 + 1);
            if (wait < 0 || ms < wait) wait = ms;
        }
    return wait;
}

void MessagesFeature::tick() {
    for (const Shared& v : std::vector(open_)) {
        if (!v->tree || !v->page) continue;  // (being read for the first time)
        if (!panels_.tab_open(v->tree)) {
            forget(*v);
            continue;
        }
        // Its bytes edited: read again once the typing pauses.
        if (const u64 rev = v->revision(docs_); rev != ~0ull && rev != v->seen_rev) v->seen_rev = rev, v->changed_ns = now_ns();
        if (v->changed_ns && now_ns() >= v->changed_ns + kPauseNs) {
            v->changed_ns = 0;
            if (v->seen_rev != v->read_rev) read(v, true);
        }
        if (v->ready()) link(*v);
    }
}

// The value the tree's cursor is on lights its bytes; the byte the hex
// view's is on, its value.
void MessagesFeature::link(View& v) {
    const Doc* front = docs_.front_doc();
    if (!front || (front->id != v.tree && front->id != v.hex)) return;
    const bool tree = front->id == v.tree;
    const std::pair<u64, u64> now{front->id, tree ? front->ed.buf.line_of(front->ed.cursor()) : views_.hex_cursor(v.hex)};
    if (now == v.seen) return;
    const bool came = v.seen.first != now.first;
    v.seen = now;
    if (tree) return light(v, v.page->node_at(now.second), true);
    // (The keyboard come to the hex view where its value's bytes start: that value is still the one.)
    MsgTree& t = v.page->tree();
    if (came && v.lit < t.nodes.size() && t[v.lit].len && now.second == t[v.lit].at) return;
    const u32 node = t.at_byte(now.second);
    if (node == MsgNode::kNone) return light(v, node, false);
    v.page->reveal(node);
    fill(v, node);
    light(v, node, false);
    if (const Shared self = of_tree(v.tree)) read_more(self, MsgNode::kNone);
}

void MessagesFeature::light(View& v, u32 node, bool go) {
    v.lit = node;
    HexLit lit;
    const MsgTree& t = v.page->tree();
    if (node < t.nodes.size() && t[node].len) {
        const MsgNode& n = t[node];
        lit = {n.at, n.len, n.head, n.name};
        if (n.kind == MsgNode::kValue && !n.value.empty()) lit.note += ": " + msg_value(n, 60);
        if (n.bad) lit.note += " (could not be read)";
    }
    views_.hex_light(v.hex, lit, go);
}

std::string MessagesFeature::at(u64 doc) const {
    const Shared v = of_tree(doc);
    if (!v || !v->ready()) return {};
    const MsgTree& t = v->page->tree();
    const u32 node = v->page->node_at(static_cast<u64>(std::max<i64>(0, panels_.tab_cursor_line(doc))));
    if (node >= t.nodes.size()) return v->name;
    const std::string path = t.path(node);
    const MsgNode& n = t[node];
    return (path.empty() ? n.name : path) + (n.len ? "  " + hex_of(n.at) + ", " + std::to_string(n.len) + (n.len == 1 ? " byte" : " bytes") : "");
}

// ---------------------------------------------------------------- keys

bool MessagesFeature::key(const SDL_KeyboardEvent& k) {
    const Doc* d = docs_.front_doc();
    const Shared v = d ? of_tree(d->id) : nullptr;
    if (!v || !v->page || !panels_.view_keys() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0, enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    auto took = [&] {
        panels_.key_taken();
        status_.redraw();
        return true;
    };
    const bool z = std::exchange(v->z, false), y = std::exchange(v->y, false);
    if (!z && !y) {
        if (shift || (!enter && k.key != SDLK_Z && k.key != SDLK_Y && k.key != SDLK_T && k.key != SDLK_X && k.key != SDLK_D && k.key != SDLK_E && k.key != SDLK_R)) return false;
        if (k.key == SDLK_Z) return v->z = true, took();
        if (k.key == SDLK_Y) return v->y = true, took();
    }
    if (!v->ready()) return took();  // (its tree is the worker's: for a moment)
    MsgPage& page = *v->page;
    MsgTree& t = page.tree();
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const u32 node = page.node_at(line);
    const bool on = node < t.nodes.size();
    // (1 open, 0 close, -1 the other way)
    auto fold = [&](int how) {
        if (!on) return;
        if (page.more_at(line)) {
            if (how) page.show_more(node, page.more_at(line)), fill(*v), read_more(v, MsgNode::kNone);
            return;
        }
        u32 at = node;
        const bool group = t[at].kind != MsgNode::kValue;
        if (how < 0) how = group && !page.open(at);
        if (how && !group) return;
        if (!how && (!group || !page.open(at))) at = t[at].parent;  // (a value, or a closed group: what it is in)
        if (at == MsgNode::kNone) return;
        page.set_open(at, how != 0);
        fill(*v, at);
        read_more(v, MsgNode::kNone);
    };
    if (z) {
        if (shift && k.key == SDLK_R) {
            page.open_all(0);
            fill(*v, on ? node : 0);
            read_more(v, 0);
        } else if (shift && k.key == SDLK_M) {
            // (The cursor on what it is in that is still shown.)
            u32 at = on ? node : 0;
            while (t[at].parent != MsgNode::kNone && t[at].parent != 0) at = t[at].parent;
            page.close_all();
            fill(*v, at);
        } else if (!shift && (k.key == SDLK_A || k.key == SDLK_O || k.key == SDLK_C)) {
            fold(k.key == SDLK_A ? -1 : k.key == SDLK_O);
        }
        return took();
    }
    if (y) {
        if (!shift && on && (k.key == SDLK_P || k.key == SDLK_Y)) {
            clip_ = k.key == SDLK_P ? t.path(node) : t.json(node);
            if (workspace_.windowed()) SDL_SetClipboardText(clip_.c_str());
            status_.notify(k.key == SDLK_P ? "Copied " + clip_ : std::string("Copied the value as JSON"));
        }
        return took();
    }
    if (enter) return fold(-1), took();
    if (k.key == SDLK_R) return open(), took();
    if (k.key == SDLK_E) {
        // (The next below the cursor, round to the first.)
        if (t.problems.empty()) return status_.notify("Every value was read"), took();
        const u64 from = on ? t[node].at : 0;
        const MsgTree::Problem* next = nullptr;
        for (const MsgTree::Problem& p : t.problems)
            if (p.node != node && (t[p.node].at > from || (t[p.node].at == from && p.node > node)) && (!next || t[p.node].at < t[next->node].at)) next = &p;
        if (!next) next = &*std::ranges::min_element(t.problems, {}, [&](const MsgTree::Problem& p) { return t[p.node].at; });
        const std::string why = t.path(next->node) + ": " + next->text;
        page.reveal(next->node);
        fill(*v, next->node);
        return status_.notify(why, 1), took();
    }
    if (!on) return took();
    if (k.key == SDLK_T) {
        const std::span<const std::string_view> ways = msg_readings(t[node].reads);
        if (ways.size() < 2) return status_.notify("These bytes can be read in one way only"), took();
        const u8 next = static_cast<u8>((t[node].reading + 1u) % ways.size());
        v->ask.chosen[t[node].at] = next;
        status_.notify(t.path(node) + " read as " + std::string(ways[next]));
        read(v, true);
    } else if (k.key == SDLK_X) {
        if (!t[node].len) return status_.notify("It is worked out from others: it has no bytes of its own"), took();
        const u64 byte = t[node].at;
        light(*v, node, true);
        views_.hex_edit(v->path, byte, [this, v, node](bool there) {
            if (const u64 hex = views_.hex_tab(v->path); there && hex != v->hex) v->hex = hex, light(*v, node, true);  // (its hex view had been closed)
        });
    } else if (k.key == SDLK_D) {
        if (!t[node].def || t[node].def_file >= t.files.size()) return status_.notify(v->ask.description.empty() ? "It is read without a description (r reads it by a .proto or a .ksy)" : "Nothing describes it"), took();
        const std::string file = t.files[t[node].def_file];
        const u32 at = t[node].def;
        if (panels_.tab_open(v->hex)) layout_.tab_focus(v->hex);  // (in its split: the tree stays in view)
        docs_.open_at(full_path(file), at - 1, 0);
    }
    return took();
}

// "TITLE [reading|adding]: PATH OF THE CURSOR'S | lit FROM+LEN | copied: ..."
std::string MessagesFeature::dump() const {
    const Doc* d = docs_.front_doc();
    Shared v = d ? of_tree(d->id) : nullptr;
    if (!v && !open_.empty()) v = open_.back();
    if (!v) return "no messages";
    std::string s = v->name + (v->reading ? " reading" : v->adding ? " adding" : "");
    if (v->ready()) {
        const MsgTree& t = v->page->tree();
        s += ": " + at(v->tree) + " | " + (v->lit < t.nodes.size() ? "lit " + (v->lit ? t.path(v->lit) : t[0].name) : "none lit");
    }
    return s + " | copied: " + clip_;
}

}  // namespace blit
