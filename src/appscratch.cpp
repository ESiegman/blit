// Scratch tabs: an untitled tab (Cmd+N, "New scratch tab", Vim's :Scratch)
// with text in it is kept when blit quits, without being asked about, and
// is back, unsaved as it was, at the next start (editor.keep_scratch; in
// blit's data folder, scratch/). Closing the tab and saying not to save it
// is what lets it go.
#include <dirent.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "app.hpp"
#include "fsio.hpp"
#include "grammars.hpp"

namespace blit {

namespace {

constexpr u64 kScratchMost = 16u << 20;  // (a larger one is not kept)

}  // namespace

// Under blit's data folder; for a run with no window (the tests), only
// where BLIT_SCRATCH_DIR says.
std::string App::scratch_dir() const {
    if (!cfg_.keep_scratch) return {};
    if (const char* own = std::getenv("BLIT_SCRATCH_DIR"); own && *own) return own;
    if (!win_) return {};
    const std::string data = grammar_dir();
    return data.empty() ? std::string() : data + "/scratch";
}

bool App::scratch_kept(const Doc& d) const {
    return d.ed.path.empty() && d.title.empty() && !d.read_only && !d.term && !d.prof && !d.md && !d.image && !d.pdf && !d.table && !d.wave && !d.hex && !d.nb &&
           d.ed.buf.size() > 0 && d.ed.buf.size() <= kScratchMost && !scratch_dir().empty();
}

void App::scratch_keep() {
    const std::string dir = scratch_dir();
    if (dir.empty()) return;
    std::vector<std::string> texts;
    for (Doc* d : open_docs())
        if (scratch_kept(*d)) texts.push_back(d->ed.buf.text(0, d->ed.buf.size()));
    std::string err;
    if (texts.empty() && fs_kind(dir) == 0) return;
    if (fs_kind(dir) == 0 && !fs_mkdirs(dir, &err)) return;
    // (Those kept before go: what is kept is what is open now.)
    if (DIR* d = ::opendir(dir.c_str())) {
        std::vector<std::string> gone;
        while (const dirent* e = ::readdir(d))
            if (std::string_view(e->d_name).starts_with("scratch-")) gone.push_back(e->d_name);
        ::closedir(d);
        for (const std::string& name : gone) std::remove((dir + "/" + name).c_str());
    }
    for (size_t i = 0; i < texts.size(); ++i) {
        char name[48];
        std::snprintf(name, sizeof name, "/scratch-%03zu.txt", i + 1);
        if (!fs_write(dir + name, texts[i], &err)) notify("A scratch buffer was not kept: " + err, 1);
    }
}

void App::scratch_restore() {
    const std::string dir = scratch_dir();
    if (dir.empty()) return;
    std::vector<std::string> names;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (std::string_view(e->d_name).starts_with("scratch-")) names.push_back(e->d_name);
        ::closedir(d);
    }
    std::ranges::sort(names);
    for (const std::string& name : names) {
        std::string text;
        if (!fs_read(dir + "/" + name, &text, kScratchMost) || text.empty()) continue;
        // (The empty tab blit starts with takes the first.)
        Doc& front = *pane_->doc;
        const bool blank = front.ed.path.empty() && front.title.empty() && front.ed.buf.size() == 0 && !front.ed.modified() && !front.term && !front.read_only;
        if (!blank) tab_new();
        Doc& d = *pane_->doc;
        d.ed.insert(text);
        d.ed.move_to(0, false);
    }
    if (!names.empty()) dirty_ = true;
}

}  // namespace blit
