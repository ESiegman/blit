#pragma once
// Bookmarks, and their side panel tab (appbookmarks.cpp, over bookmarks.hpp):
// a feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "bookmarks.hpp"
#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;
struct SDL_MouseButtonEvent;

namespace blit {

class Editor;
class Font;
struct TextBox;
struct Ink;

class BookmarksFeature {
public:
    BookmarksFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, TaskRunner& tasks, InputAccess& input);
    ~BookmarksFeature();

    void here();            // "Bookmark this line…": its note asked for (or changed)
    void remove_here();     // "Remove the bookmark on this line"
    void step(int by);      // "Go to the next bookmark", and the one before

    void sync();                          // each frame: the files opened and edited since followed
    void saved(const std::string& path);  // a file saved: its bookmarks written as they are now
    void doc_closed(const Doc& d);
    void renamed(const std::string& from, const std::string& to);  // a file or a folder

    u64 gen() const { return gen_; }
    u32 gutter(const Doc& d, u64 line, Font& font) const;  // the sign beside a line (0: none)

    // The Bookmarks tab.
    void shown();
    void draw(TextBox& box, Font& font, bool focused, const std::function<void(u32, u32, const std::string&, u32, Ink)>& name_at);
    bool key(const SDL_KeyboardEvent& k);
    void click(int row, const SDL_MouseButtonEvent& b);
    void wheel(float dy);
    std::string dump();  // (the tests)

private:
    struct Follow;
    Bookmark* find(i64 id);
    void load();
    void take(std::vector<Bookmark> rows);
    void changed(bool set);
    void write(Bookmark& b);
    void attach(Follow& f);
    void capture(Follow& f);
    void settle(Follow& f, bool by_us = false);
    void seek(Follow& f, bool lost);
    void undo_moves(Follow& f);
    Follow* follow_of(const std::string& path);
    void note_ask(i64 id, const std::string& path, u64 line, u64 doc);
    i64 at_line(const Doc& d, u64 line);
    void remove(i64 id);
    void put_back();
    void look_again();
    void go(i64 id);
    void choose(i64 to, int way);
    const std::vector<BookmarkRow>& rows();

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    InputAccess& input_;

    std::vector<Bookmark> all_;
    enum : u8 { kNotRead, kReading, kRead } read_ = kNotRead;
    i64 made_here_ = 0;                // (the last id given where no database is kept: they count down)
    std::map<u64, std::unique_ptr<Follow>> follows_;  // by the document's id
    std::set<std::string> missing_;    // files looked for and not found
    std::optional<Bookmark> removed_;  // the last one taken out ("u" puts it back)
    i64 going_ = 0;                    // one gone to whose file is still on its way
    u64 gen_ = 1, set_gen_ = 1;        // what is shown; which there are

    // The tab.
    std::vector<BookmarkRow> rows_;
    u64 rows_gen_ = 0;
    std::string rows_root_;
    bool everywhere_ = false;  // those of other folders too
    size_t sel_ = 0, top_ = 0;
    i64 chosen_ = 0;
    u32 first_ = 0, body_ = 0;
};

}  // namespace blit
