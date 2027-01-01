// editor.autosave: files with changes saved by themselves. "focus" saves
// one when its tab is left (another tab or split, the side panel) and all
// of them when another program comes to the front; "pause" saves one once
// nothing has been typed in it for editor.autosave_ms.
//
// It writes what is there and never asks. So a file that changed or went
// away on disk, a read-only one, one not on disk yet and a tab that is more
// than a file's text (a folder's, a hex view, a merge) wait for a save of
// one's own; and nothing is formatted or trimmed, which would move the text
// from under the typing.
#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "app.hpp"
#include "appdesktop.hpp"
#include "appshare.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "appremote.hpp"
#include "mlx.hpp"
#include "remote.hpp"
#include "safewrite.hpp"
#include "strutil.hpp"
#include "vim.hpp"

namespace blit {

namespace {
constexpr u64 kPauseMost = 32u << 20;  // a larger file is not written at each pause
}

struct App::Autosave {
    struct Seen {
        u64 rev = ~0ull, ns = 0;  // the text last seen, and when it was new
        bool tried = false;       // saved as it is (or that failed: not again until it changes)
    };
    std::map<u64, Seen> docs;  // those with changes
    std::set<u64> left;        // those to save now ("focus")
    std::set<u64> sent;        // those on their way to another machine
    u64 front = 0;             // the document with the keyboard (0: the side panel has it)
};

App::Autosave& App::autosaved() {
    if (!autosave_) autosave_ = std::make_shared<Autosave>();
    return *autosave_;
}

// Whether it may be saved with nobody asked.
bool App::autosave_wants(Doc& d) {
    if (!d.ed.modified() || d.ed.path.empty() || d.loading || d.read_only || !d.title.empty() || !d.given.empty()) return false;
    if (d.hex || d.dired || d.pins_list || d.macro || d.results || d.diagram || d.merge || d.for_git() || d.app || d.mlx || is_mlapp_path(d.ed.path)) return false;
    if (d.disk_moved || d.gone || d.renamed_from || sharing().owned(d)) return false;
    if (cfg_.autosave == "pause" && (d.ed.buf.size() > kPauseMost || script_runs(d.ed.path))) return false;  // (a script half typed is not run)
    if (is_remote(d.ed.path)) return d.disk_stamp != 0 && !remote().saving(d.id) && !remote().read_only_there(d.id);  // (what is there now is looked at there)
    const std::string full = full_path(d.ed.path);
    const i64 now = file_stamp(d.ed.path);
    if (!now || file_read_only(full)) return false;
    if (now == d.disk_stamp) return true;
    d.disk_stamp = now;
    disk_changed_under(d);  // (said once: the next save asks)
    return false;
}

bool App::autosave_conflict(Doc& d) {
    if (!autosave_sent(d)) return false;
    if (remote().read_only_there(d.id)) notify(std::string(path_base(d.ed.path)) + " is read-only there: its changes here are kept, and saving asks first", 1);  // (said once: not tried again until it is saved by hand)
    else disk_changed_under(d);
    return true;
}

bool App::autosave_sent(const Doc& d) { return autosave_ && autosave_->sent.erase(d.id) > 0; }

void App::autosave_note() {
    if (cfg_.autosave == "off") return void(autosave_.reset());
    Autosave& a = autosaved();
    std::set<u64> changed;
    for (const Doc* d : open_docs()) {
        if (!d->ed.modified()) continue;
        changed.insert(d->id);
        Autosave::Seen& s = a.docs[d->id];
        if (const u64 rev = d->ed.revision(); s.rev != rev) s = {rev, now_ns(), false};
    }
    std::erase_if(a.docs, [&](const auto& x) { return !changed.contains(x.first); });
    std::erase_if(a.sent, [&](u64 id) { return !changed.contains(id); });
}

void App::autosave_blur() {
    if (cfg_.autosave != "focus") return;
    autosave_note();
    for (const auto& [id, s] : autosaved().docs)
        if (!s.tried) autosaved().left.insert(id);
}

int App::autosave_wait_ms() const {
    if (!autosave_ || cfg_.autosave != "pause") return -1;
    u64 due = ~0ull;
    for (const auto& [id, s] : autosave_->docs)
        if (!s.tried) due = std::min(due, s.ns + u64{cfg_.autosave_ms} * 1'000'000);
    if (due == ~0ull) return -1;
    const u64 now = now_ns();
    return due <= now ? 0 : static_cast<int>((due - now) / 1'000'000 + 1);
}

void App::autosave_tick() {
    if (!autosave_ || !pane_ || !pane_->doc || restoring_) return;
    Autosave& a = *autosave_;
    const u64 now = now_ns();
    if (cfg_.autosave == "focus") {
        const u64 front = panel_has_keyboard() ? 0 : pane_->doc->id;
        if (const u64 was = std::exchange(a.front, front); was && was != front) {
            autosave_note();  // (typed in and left before a frame was drawn)
            if (a.docs.contains(was) && !a.docs[was].tried) a.left.insert(was);
        }
    } else if (cfg_.autosave == "pause") {
        for (const auto& [id, s] : a.docs)
            if (!s.tried && now - s.ns >= cfg_.autosave_ms * 1'000'000ull) a.left.insert(id);
    } else {
        return void(autosave_.reset());
    }
    if (a.left.empty()) return;
    // The one in front is saved where it is. Another's tab comes to the
    // front for that and goes back, which would end Insert mode, an
    // operator or a drag here: it waits for them.
    const bool busy = (cfg_.modal && (vim_->mode() != Vim::kNormal || vim_->pending())) || find_is_open() || dragging_ || dragging_thumb_ || text_press_ ||
                      SDL_GetMouseState(nullptr, nullptr) != 0;
    std::vector<u64> others;
    bool front = false;
    for (Doc* d : open_docs()) {
        if (!a.left.contains(d->id)) continue;
        const bool here = d == pane_->doc;
        if (!here && busy) continue;
        a.left.erase(d->id);
        a.docs[d->id].tried = true;
        if (!autosave_wants(*d)) continue;
        if (is_remote(d->ed.path)) a.sent.insert(d->id);
        if (here) front = true;
        else others.push_back(d->id);
    }
    if (!busy) a.left.clear();  // (what is left of them has closed)
    if (!front && others.empty()) return;
    autosaving_ = true;
    if (front) save();
    save_docs(others);
    autosaving_ = false;
}

}  // namespace blit
