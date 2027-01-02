#pragma once
// SQL in the editor (appsql.cpp): a .sql file whose first line names its
// database ("-- blit: query people.db", "-- blit: query postgresql://...")
// is completed with that database's tables and columns, checked against it
// as it is typed, and its statements run on it, one or the whole file; what
// writes, only once the user has said so. Which databases there are, and
// how each is asked, is sqldb.hpp's. A notebook's or a note's SQL cell with
// that line is run, asked about and completed the same way; what it gave goes
// back to the feature whose cell it is (kernelsql.hpp).
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "inputaccess.hpp"
#include "kernelsql.hpp"
#include "panelhost.hpp"
#include "sqldb.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct CompletionItem;  // (lsp.hpp)
struct FrameDesc;
class TableFeature;

class SqlFeature {
public:
    SqlFeature(TableFeature& tables, BufferAccess& docs, FrameAccess& frame, InputAccess& input, PanelHost& panels, Status& status, TaskRunner& tasks, Workspace& workspace);
    ~SqlFeature();

    // The commands: the statement at the cursor run, the whole file, what
    // runs stopped; a database chosen, for the .sql file in front (its first
    // line) or a new query buffer; the query buffer of one (db: its address;
    // "": the one whose table tab is in front).
    void run_statement() { run(false); }
    void run_file() { run(true); }
    void stop();
    void choose() { choose({}); }
    void buffer_open(const std::string& db = {});
    bool key(const SDL_KeyboardEvent& k);  // (Cmd+Enter in a file that names its database)

    static bool sql_doc(const Doc* d);

    // A cell that names a database (sql_cell_database), run on it; the table
    // of all its rows, in the tab `tab` if that is open still (its number).
    void cell_run(DatabaseAsk ask);
    u64 cell_rows(u64 tab, const std::string& title, std::shared_ptr<TableSource> rows);
    bool in_cell();  // the cursor is in one's SQL

    // What completes the word at the cursor of the .sql file in front, or of
    // such a cell: where it starts (false: nothing does, or it is neither).
    bool names(bool asked, u64* from, u32* tail, std::vector<CompletionItem>* out);

    void marks(FrameDesc& fd);  // (each frame: the mistakes drawn, and the file looked at again once typing pauses)
    int wait_ms() const;        // until it is to be looked at (-1: it is not)
    bool busy() const { return run_ != nullptr || looking_ || listing_; }
    std::string dump();         // (the tests: the database, its tables, each mistake in the file in front; of a cell, the first two)

private:
    struct Where {  // a database a file names
        const SqlKind* kind = nullptr;
        std::string address;  // (whole: a file's from the .sql file's folder; no password in it)
        std::string password;
        std::string shown;
    };
    struct Fault {
        u64 a = 0, b = 0;  // bytes of the text
        std::string message;
        bool ran = false;  // (from running it, not from looking at it)
    };
    struct Look {  // what is known of an open file
        std::string address, why;
        u64 revision = 0;    // of the text looked at
        bool looked = false;
        std::vector<Fault> faults;
        u64 answers = 0, rows = 0;  // the tabs its answers are in: a file's statements, one's rows
    };
    struct Schema {
        std::shared_ptr<const SqlSchema> tables;
        u64 ns = 0;  // (when it was listed)
    };
    struct Run {
        Where to;
        u64 doc = 0, revision = 0;
        bool file = false, write = false;
        std::string text;
        std::vector<SqlStatement> all;       // the statements run
        std::vector<std::string> statements;
        std::stop_source stop;
        bool cell = false;  // (the text is a cell's, not a file's)
    };
    struct Cell {  // one asked to run
        DatabaseAsk ask;
        DatabaseSql sql;
        Run run;
    };
    struct InCell {  // the cell of the file in front that the cursor is in, as of these
        u64 doc = 0, revision = ~0ull, line = 0;
        std::string address;  // ("": it is in none on a database)
        u64 from = 0;         // where its SQL starts in the file
        std::string text;
        bool head = false;    // the cursor is on the line that names the database
    };

    Where where_of(const Doc& d) const;
    Where where(const std::string& address, const std::string& path) const;
    void choose(std::function<void()> then);
    void chosen(const std::string& typed, u64 doc, const std::function<void()>& then);
    void run(bool file);
    bool run_asked(const Run& r, const std::string& whose) const;
    void start(std::shared_ptr<Run> r);
    void ended(const std::shared_ptr<Run>& r, SqlRun got);
    std::string file_of(const std::string& path) const;
    void cell_begin(const std::shared_ptr<Cell>& c);
    void cell_start(const std::shared_ptr<Cell>& c);
    void cell_ended(const std::shared_ptr<Cell>& c, const SqlRun& got, double ms);
    void written_to(const std::string& address);
    const InCell& cell_here(const Doc& d);
    void list_tables(const Doc& d, const InCell& c);
    void show_rows(const Run& r, size_t i, const SqlAnswer& a, bool wrote);
    void show_file(const std::shared_ptr<Run>& r, const SqlRun& got);
    bool may_look(const Doc& d, const Where& w) const;
    void look(const Doc& d);
    void looked(u64 doc, u64 revision, const Where& w, std::string text, std::vector<SqlStatement> all, SqlLook got);
    void look_soon(u64 ms);
    std::string line_of(const Run& r, size_t at) const;

    TableFeature& tables_;
    BufferAccess& docs_;
    FrameAccess& frame_;
    InputAccess& input_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;

    std::map<u64, Look> looks_;                 // (each open .sql file's, by its tab)
    std::map<std::string, Schema> schemas_;     // (each database's tables, by its address)
    std::map<std::string, std::string> passwords_;  // (said in this session: by address)
    std::set<std::string> chosen_;              // (the databases the user chose or ran something on: asked without asking again)
    std::shared_ptr<Run> run_;                  // (one at a time)
    u64 seen_doc_ = 0, seen_revision_ = ~0ull, due_ns_ = 0;
    bool looking_ = false, forced_ = false;  // (forced: after a run or a choice, whatever the setting)
    InCell in_cell_;
    bool listing_ = false;  // (a cell's database is being asked for its tables)

    struct Note {
        std::vector<u32> cells;
        u64 font = 0;
    };
    std::map<std::string, Note> notes_;  // (each text's cells, kept from frame to frame)
    std::vector<std::vector<GridNote>> note_views_;
    std::vector<std::vector<GridDeco>> deco_views_;
};

}  // namespace blit
