// Scratch tabs: an untitled tab (Cmd+N, "New scratch tab", Vim's :Scratch)
// with text in it is kept when blit quits, without being asked about, and
// is back, unsaved as it was, at the next start (editor.keep_scratch; in
// blit's data folder, scratch/). While blit runs, their text is kept for a
// crash with the other unsaved text (App::snap_save). Closing the tab and saying not to save it
// is what lets it go.
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "appscratch.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "safewrite.hpp"

namespace blit {

namespace {

constexpr u64 kScratchMost = 16u << 20;  // (a larger one is not kept)

// The files a scratch tab each was kept in, in order.
std::vector<std::string> kept_names(const std::string& dir) {
    std::vector<std::string> names;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (std::string_view(e->d_name).starts_with("scratch-")) names.push_back(e->d_name);
        ::closedir(d);
    }
    std::ranges::sort(names);
    return names;
}

}  // namespace

// Under blit's data folder; for a run with no window (the tests), only
// where BLIT_SCRATCH_DIR says.
std::string ScratchFeature::folder() const {
    if (!workspace_.config().keep_scratch) return {};
    const std::string mine = workspace_.notes_window().empty() ? "" : "-notes";  // (the Notes window's are its own: each keeps all it has open)
    if (const char* own = std::getenv("BLIT_SCRATCH_DIR"); own && *own) return own + mine;
    if (!workspace_.windowed()) return {};
    const std::string data = grammar_dir();
    return data.empty() ? std::string() : data + "/scratch" + mine;
}

bool ScratchFeature::kept(const Doc& d) const {
    return d.ed.path.empty() && d.title.empty() && !d.read_only && d.has_own_text() && !d.hex && !d.nb &&
           d.ed.buf.size() > 0 && d.ed.buf.size() <= kScratchMost && !folder().empty();
}

// What is open now is written first, after what is there already, and only
// then do the files this run took its tabs from go: another blit's stay,
// and a full disk loses none.
bool ScratchFeature::keep() {
    const std::string dir = folder();
    if (dir.empty()) return false;
    std::vector<std::string> texts;
    for (Doc* d : docs_.open_docs())
        if (kept(*d)) texts.push_back(d->ed.buf.text(0, d->ed.buf.size()));
    std::string err;
    bool ok = texts.empty() || fs_kind(dir) != 0 || fs_mkdirs(dir, &err);
    int n = 0;  // (the last number there)
    for (const std::string& name : kept_names(dir)) n = std::max(n, std::atoi(name.c_str() + std::strlen("scratch-")));
    for (const std::string& text : texts) {
        if (!ok) break;
        // (Its name taken first: another blit quitting at the same moment
        // writes under others.)
        std::string path;
        int fd = -1;
        do {
            char name[48];
            std::snprintf(name, sizeof name, "/scratch-%03d.txt", ++n);
            path = dir + name;
            fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        } while (fd < 0 && errno == EEXIST);
        if (fd < 0) err = errno_text(errno);
        else ::close(fd);
        ok = fd >= 0 && safe_write(path, text, &err, SafeWrite::kForce) == SafeWrite::kOpen;
        if (fd >= 0 && !ok) ::unlink(path.c_str());
    }
    if (!ok) return status_.notify("The scratch tabs were not all kept: " + err, 1), false;
    for (const std::string& file : taken_files()) std::remove(file.c_str());
    return true;
}

void ScratchFeature::restore() {
    const std::string dir = folder();
    if (dir.empty()) return;
    const std::vector<std::string> names = kept_names(dir);
    for (const std::string& name : names) {
        std::string text;
        if (!fs_read(dir + "/" + name, &text, kScratchMost) || text.empty()) continue;
        taken_.push_back(dir + "/" + name);
        // (The empty tab blit starts with takes the first.)
        Doc& front = *docs_.front_doc();
        const bool blank = front.ed.path.empty() && front.title.empty() && front.ed.buf.size() == 0 && !front.ed.modified() && !front.term && !front.read_only;
        if (!blank) docs_.new_tab();
        Doc& d = *docs_.front_doc();
        d.ed.insert(text);
        d.ed.move_to(0, false);
    }
    if (!names.empty()) status_.redraw();
}

}  // namespace blit
