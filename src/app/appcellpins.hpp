#pragma once
// Pinned outputs (cellpins.hpp): what a cell gave, kept to be held against
// what it gives later, in a notebook, a "# %%" file and a note alike. A pin
// is no part of the file: it is in blit's own state folder, by the file's
// path, with its pictures, so it is there when blit is opened again. The
// cell says whether it still gives the same; the two are compared in a tab
// beside it that follows each run. A feature of its own, through the parts
// of AppCore it takes.
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "cellpins.hpp"
#include "frame.hpp"
#include "grid.hpp"
#include "layoutaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

struct SDL_KeyboardEvent;

namespace blit {

class Font;
class MarkdownFeature;
class NotebookFeature;
class NoteRunFeature;
struct FrameDesc;

class CellPinsFeature {
public:
    CellPinsFeature(BufferAccess& docs, LayoutAccess& layout, TaskRunner& tasks, Status& status, NotebookAccess& views, NotebookFeature& notebooks, NoteRunFeature& notes,
                    MarkdownFeature& pages);
    ~CellPinsFeature();
    CellPinsFeature(const CellPinsFeature&) = delete;
    CellPinsFeature& operator=(const CellPinsFeature&) = delete;

    // Of the cell the cursor is in: what it has given pinned; the last pin
    // of it (else the file's first) compared, in a tab beside; that pin, or
    // the one the comparison shows, let go of.
    void pin();
    void compare();
    void unpin();

    void marks(FrameDesc& fd, Font& font);  // (each frame, after what else is said of the cells) whether each pinned gives the same; the comparisons as they are now
    void forget(const Doc& d);              // its tab is closed
    void files_moved(const std::vector<std::pair<std::string, std::string>>& moves);

    bool settled() const { return working_ == 0; }  // (the tests)
    std::string dump();                             // (the tests: the pins of the file in front, a line each)

private:
    struct Open;
    Doc* asked();
    Open& open(Doc& d);
    void refresh(Doc& d, Open& o);
    void read_now(Doc& d, Open& o, size_t cell);
    void work(const std::string& path, std::function<std::function<void()>(std::stop_token)> what);
    void keep(Doc& d, Open& o, bool changed);
    int cell_at_cursor(const Doc& d, const Open& o) const;
    void show(Doc& d, Open& o, bool to_front);
    bool page_key(u64 doc, const SDL_KeyboardEvent& k);
    void remove(Doc& d, Open& o, size_t which);

    BufferAccess& docs_;
    LayoutAccess& layout_;
    TaskRunner& tasks_;
    Status& status_;
    NotebookAccess& views_;
    NotebookFeature& notebooks_;
    NoteRunFeature& notes_;
    MarkdownFeature& pages_;
    std::map<u64, std::unique_ptr<Open>> open_;  // (by their tabs' numbers)
    int working_ = 0;
    std::vector<GridNote> marks_[kMaxViews];
};

}  // namespace blit
