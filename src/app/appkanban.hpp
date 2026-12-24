#pragma once
// "Show the project board" (appkanban.cpp, over kanban.hpp): a tab with the
// project's TODO comments and its notes' tasks as cards in columns, and its
// decision records beside them. A card is moved by an edit of the line it
// is written on; the board is read again whenever that text changes, here
// or by another program. A feature of its own, through the parts of AppCore
// it takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "kanban.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
class NotesFeature;
class UiPaint;
struct FrameDesc;
struct Theme;

class KanbanFeature {
public:
    KanbanFeature(NotesFeature& notes, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, LspAccess& code, InputAccess& input, FrameAccess& frame)
        : notes_(notes), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), code_(code), input_(input), frame_(frame) {}

    void open();
    void changed() { stale_ = true; }  // a file was saved here, or written by another program: read again, once it is on show

    bool busy() const { return asked_ != told_ || (stale_ && panels_.on_show(doc_)); }
    bool key(const SDL_KeyboardEvent& k);
    bool wheel(const SDL_MouseWheelEvent& w);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) the columns, painted under the text's lines
    std::string dump(const std::string& arg);  // (the tests)

private:
    enum class From : u8 { kProject, kAll, kNone };  // which of the notes' tasks
    struct Read;
    // Where a card, a decision or a column was painted (pixels).
    struct Spot {
        int x = 0, y = 0, w = 0, h = 0;
        size_t col = 0, at = 0;
        bool whole = false;  // (the column, behind its cards)
    };

    void read();
    void read_notes(u64 asked, std::shared_ptr<Read> r);
    void take(u64 asked, Read& r, bool last);
    void lay();
    void fill();
    void choose(size_t col, size_t at);
    void move(std::string state);
    void move_ask();
    void go();
    void filter_ask();
    u64 stamp() const;

    size_t count() const { return board_.columns.size() + !board_.decisions.empty(); }
    bool decisions_at(size_t col) const { return !board_.decisions.empty() && col == board_.columns.size(); }
    size_t rows(size_t col) const { return decisions_at(col) ? board_.decisions.size() : col < board_.columns.size() ? board_.columns[col].cards.size() : 0; }
    std::string name(size_t col) const { return decisions_at(col) ? "Decisions" : kanban_name(board_.columns[col].state); }
    const KanbanCard* card() const;          // the one chosen (null: none, or a decision)
    const KanbanDecision* decision() const;  // the same
    std::string key_of(size_t col, size_t at) const;
    const std::vector<std::string>& wrapped(UiPaint& ui, const std::string& text, int width, float pt);

    NotesFeature& notes_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    LspAccess& code_;
    InputAccess& input_;
    FrameAccess& frame_;

    u64 doc_ = 0;
    std::string root_;
    Kanban board_;
    bool read_once_ = false, stale_ = false, again_ = false;
    u64 asked_ = 0, told_ = 0, asked_ns_ = 0, stamp_ = 0;
    From from_ = From::kProject;
    u32 others_ = 0;  // (open tasks in notes not about this project)
    std::string filter_;
    size_t col_ = 0, at_ = 0;
    std::string chosen_;                 // (key_of the one chosen, to be found again)
    std::map<std::string, size_t> top_;  // (by the column's name: its first card on show)
    size_t left_ = 0;                    // the first column on show
    bool follow_ = false;                // the one chosen is to be brought into view
    std::vector<Spot> spots_;
    std::unordered_map<std::string, std::vector<std::string>> wraps_;
    int wrap_w_ = 0;
    float wrap_pt_ = 0;
};

}  // namespace blit
