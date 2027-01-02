#pragma once
// Tables (apptable.cpp; tabletabs.hpp): a CSV or TSV file in a tab of its own,
// read and ordered on workers, a database's tables, rows from elsewhere;
// TensorBoard's logs as a table; rocprof-compute's workloads compared; what
// a query buffer's statements give (appsql.hpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <array>
#include <memory>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class NumTable;
struct ComputeModel;
struct FrameDesc;
struct TableCursor;
struct TableFeed;
struct TableRow;
struct TableRows;
struct TableView;

class TableFeature {
public:
    TableFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PerfAccess& perf, FrameAccess& frame,
                 LayoutAccess& layout, InputAccess& input, ViewAccess& views, WriteAccess& writes)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), perf_(perf), frame_(frame), layout_(layout),
          input_(input), views_(views), writes_(writes) {}
    // A place in the source as the build that made a report names it, on
    // whatever machine that was: that file, else the one its path ends in
    // beside the report or in the project.
    void go_to_recorded(const std::string& from, const std::string& file, u32 line);
    void compute_compare(u64 doc, const std::string& full, std::shared_ptr<const ComputeModel> m);
    void compute_compare_done();  // (Wake::kCompare)
    bool compare_idle() const;    // (tests) no listing or comparing running, nothing left to take
    // What a query buffer's statement gave (appsql.cpp): rows in their
    // database's own table tab (`db`: its file), made under the split with
    // the keyboard if no other split has it; or, for a database that has no tab, in
    // the table tab `tab` (0, or closed: a new one under it; its number given
    // back), Enter on a row given its first cell. The keyboard stays. (wrote:
    // the statement did, too: the database's tables are listed again.)
    void answer(const std::string& db, const std::string& sql, std::shared_ptr<TableSource> rows, bool cut, bool wrote);
    u64 answer_in(u64 tab, const std::string& title, std::shared_ptr<TableSource> rows, std::function<void(const std::string&)> enter = {});
    void database_changed(const std::string& db);  // written to: its tabs read again
    void show_source(const std::string& title, std::unique_ptr<TableSource> src);  // rows made here (a JSON array's), in a table tab of their own
    // Rows a feature hands over (rowtable.hpp) in a table tab of their own, its
    // number given back; and rows added to it (false: it is closed).
    u64 show_rows(TableRows rows);
    bool add_rows(u64 doc, std::vector<TableRow> more);
    // Rows a feature goes on giving, in its tab `doc`, which shows them as a table's from then on.
    void feed(u64 doc, TableFeed feed);
    TableCursor cursor(u64 doc);
    std::vector<u64> shown_ids(u64 doc);
    bool open(const std::string& full, Pane* in = nullptr, size_t in_at = 0, std::string* bytes = nullptr);  // (in: in that tab's place; bytes: fetched already)
    // The table tab `doc`'s cells in inks of their own: {source row, column, ink of the palette} each.
    void cell_inks(u64 doc, const std::vector<std::array<u64, 3>>& inks);
    // TensorBoard's logs (a folder's events files, its runs its folders):
    // their scalars by step in the table view, to plot.
    void tensorboard_pick();
    void tensorboard_open(const std::string& chosen);
    bool open_source(const std::string& name, std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)> make, std::function<void(const std::string&)> enter = {}, u64 in_doc = 0);  // rows from elsewhere (a kernel's frame); enter: Enter on a row, given its first cell; in_doc: in that tab, in place of what it had
    // Numbers in buffers (a script's: blit.plot) in a table tab of their own,
    // or in the tab `in_doc` in place of what it had, plotted: column x along
    // (-1: the rows' places), every other up. Its tab's number.
    u64 plot_numbers(const std::string& title, std::unique_ptr<NumTable> numbers, i64 x, bool markers, u64 in_doc);
    void arrays_pick();                            // a folder of arrays (Zarr's) asked for, and opened
    bool arrays_open(const std::string& folder);   // (it, chosen)
    void array_details();                          // the array on show, or the tree's row: its chunks, compression and what to do about them
    bool arrays_front() const;                     // a file of arrays in front
    void save_shown();  // "Save the rows shown as CSV…"
    void group();       // "Group the table's rows by this column"
    void toggle();  // the table in front as its text, or the CSV or TSV file in front as a table
    void sync();
    void gone();  // (the tabs let go: before the renderer goes)
    void layout(FrameDesc& fd);
    bool key(const SDL_KeyboardEvent& k);
    bool wheel(const SDL_MouseWheelEvent& w);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    bool mouse_motion(const SDL_MouseMotionEvent& m);  // (not while a split's edge or a scrollbar is dragged)
    bool busy() const;
    void wait();
    std::string dump(std::string_view what = {});

private:
    bool going_ = false;  // (a report's place in the source being looked for)
    struct Tables;  // (tabletabs.hpp: what the tabs show and are asked; Tables lends them the app's services)
    struct CompareUi;
    Tables& made();
    std::vector<TableView*> views(bool front) const;  // in their tabs' order (front: those in front of their splits)
    Doc* hit(int px, int py, Pane** split);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PerfAccess& perf_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    ViewAccess& views_;
    WriteAccess& writes_;
    std::shared_ptr<Tables> tables_;
    std::shared_ptr<CompareUi> compare_;
};

}  // namespace blit
