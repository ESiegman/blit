// SQL in the editor (appsql.hpp). A .sql file's first line names its database:
//
//     -- blit: query /path/to/people.db
//     -- blit: query postgresql://ada@db.example/shop
//
// (a file's path from the .sql file's folder). "Query a database…" writes
// that line, or opens a query buffer: a .sql file of its own for each
// database, kept in blit's cache, so that what was written there is there
// the next time (Q in a database's table tab opens it too).
//
// Cmd+Enter (Ctrl+Enter off a Mac) runs the statement the cursor is in, "Run
// the SQL file" all of them, read only; one that writes is asked about
// first, and one the database alone knows to write (a function that does) is
// refused by it, asked about and run again. A SQLite file's rows open in its
// own table tab, others' in a table tab under the file.
//
// Once typing pauses the statements are checked by the database without
// being run (sqldb.hpp), and what is wrong is marked where it is. A database
// on another machine is not asked anything by itself for a file from a
// folder that is not trusted: only once the user has run something there.
#include "appsql.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <functional>

#include "apptable.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "headermove.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "textbox.hpp"
#include "trust.hpp"

namespace blit {

namespace {

constexpr u64 kTextMost = 2u << 20;         // a file checked and completed (a dump of a database is only run)
constexpr u64 kRowsMost = 5'000'000;        // the rows of an answer kept
constexpr u64 kPause = 350'000'000;         // typing paused: looked at
constexpr u64 kSchemaAgain = 60'000'000'000;  // a database's tables listed again, when it is asked anyway
constexpr u32 kViewsMost = 16;

std::string plural(u64 n, const char* what) {
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3; i -= 3) s.insert(i - 3, ",");
    return s + " " + what + (n == 1 ? "" : "s");
}
std::string cut_at(std::string s, size_t most) {
    if (s.size() <= most) return s;
    while (most > 0 && (static_cast<u8>(s[most]) & 0xC0) == 0x80) --most;
    return s.substr(0, most) + "\xE2\x80\xA6";
}
std::string one_line(std::string s) {
    std::ranges::replace(s, '\n', ' ');
    return s;
}
u64 lines_to(std::string_view text, size_t at) { return static_cast<u64>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(std::min(at, text.size())), '\n')); }

// The addresses there are: "a SQLite file's path or postgresql://...".
std::string addresses() {
    std::string out;
    for (const SqlKind* k : sql_kinds()) out = k->example + (out.empty() ? "" : " or " + out);
    return out;
}

// (what is lost if it was not meant)
bool drastic(std::string_view statement) {
    const std::string w = sql_first_word(statement);
    return w == "drop" || w == "truncate" || sql_every_row(statement);
}

}  // namespace

SqlFeature::SqlFeature(TableFeature& tables, BufferAccess& docs, FrameAccess& frame, InputAccess& input, PanelHost& panels, Status& status, TaskRunner& tasks, Workspace& workspace)
    : tables_(tables), docs_(docs), frame_(frame), input_(input), panels_(panels), status_(status), tasks_(tasks), workspace_(workspace) {}

SqlFeature::~SqlFeature() {
    if (run_) run_->stop.request_stop();
}

bool SqlFeature::sql_doc(const Doc* d) {
    return d && !d->table && !d->term && !d->loading && d->title.empty() && d->has_own_text() && d->ed.path.ends_with(".sql");
}

// ---------------------------------------------------------------- the database

SqlFeature::Where SqlFeature::where(const std::string& address, const std::string& path) const {
    Where w;
    w.address = sql_address_bare(address, &w.password);
    w.kind = sql_kind_of(w.address);
    if (!w.kind) return w;
    if (!*w.kind->typed && !is_remote(w.address)) {  // (a file, from the .sql file's folder)
        w.address = from_tilde(w.address);
        if (!w.address.starts_with('/')) w.address = parent_of(is_remote(path) ? path : full_path(path)) + "/" + w.address;
        if (!is_remote(w.address)) w.address = path_plain(w.address);
    }
    w.shown = w.kind->shown(w.address);
    if (w.password.empty())
        if (const auto it = passwords_.find(w.address); it != passwords_.end()) w.password = it->second;
    return w;
}

SqlFeature::Where SqlFeature::where_of(const Doc& d) const {
    if (!sql_doc(&d)) return {};
    const std::string address = sql_header(d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 4096)));
    return address.empty() ? Where() : where(address, d.ed.path);
}

// "Query a database…": one known already, or one of each kind given.
void SqlFeature::choose(std::function<void()> then) {
    const Doc* front = docs_.front_doc();
    const u64 doc = sql_doc(front) && !front->read_only ? front->id : 0;
    std::vector<std::string> known(chosen_.begin(), chosen_.end());
    for (const Doc* d : docs_.open_docs()) {
        const Where w = where_of(*d);
        if (w.kind) known.push_back(w.address);
        else if (d->table && sql_kind_of(d->ed.path) && is_db_path(d->ed.path)) known.push_back(d->ed.path);
    }
    std::ranges::sort(known);
    known.erase(std::unique(known.begin(), known.end()), known.end());
    std::vector<std::string> items = known;
    for (const SqlKind* k : sql_kinds()) items.push_back(k->pick + std::string("\xE2\x80\xA6"));
    status_.choose("Database", items, [this, known, doc, then](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) < known.size()) return chosen(known[static_cast<size_t>(i)], doc, then);
        const SqlKind& k = *sql_kinds()[static_cast<size_t>(i) - known.size()];
        auto got = [this, doc, then](const std::string& s) {
            if (!s.empty()) chosen(s, doc, then);
        };
        auto typed = [got, &k](const std::string& s) { got(s.empty() || k.owns(s) ? s : k.typed + s); };
        if (!*k.typed) return status_.ask_file(k.pick, workspace_.default_workdir() + "/", got);
        // (It may have a password in it: not kept with what is asked.)
        status_.ask(k.pick, k.typed, typed, AskKeep::kNever);
        status_.find_ask_footer(std::string(k.example) + "; a password in it is kept out of the file");
    });
}

void SqlFeature::chosen(const std::string& typed, u64 doc, const std::function<void()>& then) {
    Doc* d = doc ? docs_.find_doc(doc) : nullptr;
    const Where w = where(typed, d ? d->ed.path : workspace_.default_workdir() + "/x.sql");
    if (!w.kind) return status_.notify("Not a database's address: " + addresses(), 1);
    chosen_.insert(w.address);
    if (!w.password.empty()) {
        passwords_[w.address] = w.password;
        status_.notify("The password is kept until blit quits, and written nowhere");
    }
    schemas_.erase(w.address);
    if (!d) {
        buffer_open(w.address);
    } else {
        docs_.show_doc(d->id);
        // (A file beside the .sql file, or under it, by its path from there: the two may move together.)
        std::string address = w.address;
        const std::string dir = parent_of(is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path)) + "/";
        if (!*w.kind->typed && address.starts_with(dir)) address = address.substr(dir.size());
        const std::string head = d->ed.buf.text(0, std::min<u64>(d->ed.buf.size(), 4096));
        const u64 end = sql_header(head).empty() ? 0 : std::min(head.find('\n'), head.size());
        const std::string line = sql_header_line(address) + (end ? "" : "\n");
        const u64 cursor = d->ed.cursor();
        docs_.front_edit(0, end, line);
        if (cursor > end || !end) d->ed.move_to(cursor - end + line.size(), false), docs_.cursor_shown();  // (where it was in the text)
        docs_.vim_attach();
    }
    forced_ = true;
    look_soon(0);
    if (then) then();
    status_.redraw();
}

// The buffer of a database, beside its table tab if that is in front.
void SqlFeature::buffer_open(const std::string& given) {
    std::string db = given;
    const Doc* front = docs_.front_doc();
    const bool beside = front && front->table;
    if (db.empty() && beside && is_db_path(front->ed.path)) db = front->ed.path;
    const Where w = db.empty() ? Where() : where(db, workspace_.default_workdir() + "/x.sql");
    if (!w.kind) return status_.notify("No database's tab in front (a SQLite file opened as its tables)", 1);
    std::string safe = w.address.substr(w.address.find_last_of('/') + 1);
    safe = safe.substr(0, safe.find('?'));
    for (char& c : safe)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') c = '_';
    const std::string dir = cache_dir() + "/sql";
    const std::string path = dir + "/" + safe + "-" + std::to_string(std::hash<std::string>{}(w.address) % 1000000007ull) + ".sql";
    chosen_.insert(w.address);
    if (fs_kind(path) != 1) {
        std::string err;
        const std::string text = sql_header_line(w.address) + "\n-- " + std::string(kPrimaryMod == SDL_KMOD_GUI ? "Cmd" : "Ctrl") +
                                 "+Enter runs the statement the cursor is in; its rows open in a table. What writes is asked about first.\n\n" + w.kind->starter + "\n";
        if (!fs_mkdirs(dir, &err) || !fs_write(path, text, &err)) return status_.notify("Could not make the query buffer: " + err, 1);
    }
    if (beside) input_.keys_to_split_beside();  // (a split to the table's right, made if there is none)
    docs_.open_file(path);
    // (the cursor on its last statement)
    if (Doc* d = docs_.front_doc(); d && d->ed.path == path) {
        const u64 n = d->ed.buf.line_count();
        d->ed.move_to(d->ed.buf.line_start(n > 1 && d->ed.buf.line_start(n - 1) == d->ed.buf.size() ? n - 2 : n - 1), false);
        docs_.cursor_shown();
    }
}

// ---------------------------------------------------------------- run

bool SqlFeature::key(const SDL_KeyboardEvent& k) {
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT)) || !(k.mod & kPrimaryMod)) return false;
    const Doc* d = docs_.front_doc();
    if (!d || !sql_doc(d) || !where_of(*d).kind) return false;
    panels_.key_taken();
    frame_.popups_close();
    run(false);
    status_.redraw();
    return true;
}

void SqlFeature::run(bool file) {
    const Doc* d = docs_.front_doc();
    if (!sql_doc(d)) return status_.notify("SQL is run from a .sql file: open one, or \"Query a database\xE2\x80\xA6\"");
    if (run_) return status_.notify("Still running on " + run_->to.shown + ": \"Stop the SQL that runs\" ends it", 1);
    auto r = std::make_shared<Run>();
    const std::string head = sql_header(d->ed.buf.text(0, std::min<u64>(d->ed.buf.size(), 4096)));
    if (head.empty()) return choose([this, file] { run(file); });
    r->to = where_of(*d);
    if (!r->to.kind) return status_.notify("No database blit knows: " + head + " (" + addresses() + ")", 1);
    r->doc = d->id, r->revision = d->ed.revision(), r->file = file;
    r->text = d->ed.buf.text(0, d->ed.buf.size());
    r->all = sql_statements(r->text);
    if (!file) {
        const i64 at = sql_statement_index(r->text, r->all, d->ed.cursor());
        if (at < 0) return status_.notify("No statement at the cursor");
        r->all = {r->all[static_cast<size_t>(at)]};
    }
    if (r->all.empty()) return status_.notify("No statement in the file");
    for (const SqlStatement& s : r->all) {
        r->statements.push_back(r->text.substr(s.from, s.to - s.from));
        r->write = r->write || sql_writes(r->statements.back());
    }
    chosen_.insert(r->to.address);
    if (r->write && !run_asked(*r, "")) return;
    start(std::move(r));
}

std::string SqlFeature::line_of(const Run& r, size_t at) const { return "line " + std::to_string(lines_to(r.text, at) + 1); }

// What writes, asked about: which database, and what will be done to it.
bool SqlFeature::run_asked(const Run& r, const std::string& whose) const {
    size_t writes = 0, first = 0;
    bool careful = false, every = false;
    for (size_t i = 0; i < r.statements.size(); ++i) {
        if (!sql_writes(r.statements[i])) continue;
        if (!writes++) first = i;
        careful = careful || drastic(r.statements[i]);
        every = every || sql_every_row(r.statements[i]);
    }
    std::string what;
    if (r.statements.size() == 1) {
        what = "Run this on " + r.to.shown + "? " + (whose.empty() ? "It writes to the database." : whose) + "\n\n" + cut_at(sql_shown(r.statements[0]), 400);
        if (every) what += "\n\nIt has no WHERE: every row is changed.";
    } else {
        what = "Run " + plural(r.statements.size(), "statement") + " on " + r.to.shown + "? " +
               (writes ? std::to_string(writes) + (writes == 1 ? " writes" : " write") + " to the database, from " + line_of(r, r.all[first].from) + " on:\n\n" + cut_at(sql_shown(r.statements[first]), 400) : whose);
        if (every) what += "\n\nOne has no WHERE: every row is changed.";
    }
    return status_.confirm(what, "Run", "Cancel", !careful);
}

void SqlFeature::start(std::shared_ptr<Run> r) {
    run_ = r;
    if (const auto it = looks_.find(r->doc); it != looks_.end()) std::erase_if(it->second.faults, [](const Fault& f) { return f.ran; });
    tasks_.job(JobFacts{.name = "SQL on " + r->to.shown, .kind = "query", .key = "sql", .stop = [this] { stop(); }}, [this, r](std::stop_token closing) -> std::function<void()> {
        const std::stop_callback both(closing, [&] { r->stop.request_stop(); });
        SqlRun got = r->to.kind->run({r->to.address, r->to.password}, r->statements, r->write, kRowsMost, r->stop.get_token());
        if (closing.stop_requested()) return {};
        auto kept = std::make_shared<SqlRun>(std::move(got));
        return [this, r, kept] { ended(r, std::move(*kept)); };
    });
    status_.redraw();
}

void SqlFeature::stop() {
    if (!run_) return status_.notify("No SQL is running");
    run_->stop.request_stop();
}

void SqlFeature::ended(const std::shared_ptr<Run>& r, SqlRun got) {
    if (run_ == r) run_.reset();
    status_.redraw();
    const bool wrote = r->write && got.why.empty();
    if (wrote) {  // (what is known of it may be so no more)
        schemas_.erase(r->to.address);
        for (auto& [id, l] : looks_)
            if (l.address == r->to.address) l.looked = false;
    }
    forced_ = true;
    look_soon(0);
    if (r->stop.stop_requested()) {
        if (r->write) tables_.database_changed(r->to.address);
        return status_.notify("Stopped" + std::string(r->write ? ": what was done before that stays done" : ""), r->write ? 1 : 0);
    }
    if (!got.why.empty()) {
        if (got.missing && r->to.kind->program) return status_.install_offer(r->to.kind->program, "");
        return status_.notify(r->to.shown + ": " + one_line(got.why), 2);
    }
    if (got.writes) {  // (read only it was refused: nothing of it was done)
        if (!run_asked(*r, std::string(r->to.kind->name) + " says it writes to the database.")) return;
        if (run_) return status_.notify("Still running on " + run_->to.shown, 1);
        r->write = true;
        return start(r);
    }
    if (r->file) {
        show_file(r, got);
    } else if (!got.answers.empty()) {
        show_rows(*r, 0, got.answers[0], wrote);
    }
    if (wrote && (r->file || got.failed || !got.answers[0].rows)) tables_.database_changed(r->to.address);
    if (got.failed && got.fault.at < r->all.size()) {
        const SqlStatement& s = r->all[got.fault.at];
        const u64 a = s.from + got.fault.from, b = got.fault.to > got.fault.from ? s.from + got.fault.to : sql_token_end(r->text, s.from);
        if (const Doc* d = docs_.find_doc(r->doc); d && d->ed.revision() == r->revision) {
            Look& l = looks_[r->doc];
            if (l.revision != r->revision) l.faults.clear(), l.revision = r->revision;
            l.address = r->to.address;
            std::erase_if(l.faults, [&](const Fault& f) { return f.a < b && a < f.b; });
            l.faults.push_back({a, std::max(a + 1, b), one_line(got.fault.message), true});
        }
        std::string said = r->to.shown + ", " + line_of(*r, a) + ": " + one_line(got.fault.message);
        if (r->file && got.fault.at > 0) said += ". " + plural(got.fault.at, "statement") + (wrote ? " before it ran, and what was written stays" : " before it ran");
        return status_.notify(said, 2);
    }
    if (wrote && sql_left_open(r->text, r->all)) status_.notify("The transaction has no COMMIT: what was written in it was not kept", 1);
}

// One statement's answer: its rows in a table, else what it did.
void SqlFeature::show_rows(const Run& r, size_t i, const SqlAnswer& a, bool wrote) {
    const std::string what = sql_shown(r.statements[i]);
    if (a.rows) {
        if (!*r.to.kind->typed) tables_.answer(r.to.address, what, a.rows, a.cut, wrote);
        else {
            const u64 tab = tables_.answer_in(looks_[r.doc].rows, r.to.shown + ": " + cut_at(what, 40), a.rows);
            looks_[r.doc].rows = tab;
            if (a.cut) status_.notify("The first " + plural(kRowsMost, "row"));
        }
    }
    std::string said = a.changed >= 0 ? plural(static_cast<u64>(a.changed), "row") + " changed in " + r.to.shown : a.rows ? "" : "Done in " + r.to.shown + ": " + cut_at(what, 60);
    if (!a.said.empty()) said += (said.empty() ? r.to.shown + ": " : ". ") + one_line(a.said);
    if (!said.empty()) status_.notify(said);
}

// A file's statements, a row each with what it gave; Enter on one shows its rows.
void SqlFeature::show_file(const std::shared_ptr<Run>& r, const SqlRun& got) {
    auto list = std::make_shared<SqlTable>(std::vector<std::string>{"n", "line", "statement", "result"}, "SQL");
    for (size_t c = 0; c < 4; ++c) list->saw(c, c < 2 ? 1 : 4);
    u64 rows = 0;
    for (size_t i = 0; i < r->statements.size(); ++i) {
        std::string result = "not run";
        if (i < got.answers.size()) {
            const SqlAnswer& a = got.answers[i];
            if (a.rows) result = (a.cut ? "the first " : "") + plural(a.rows->rows(), "row"), ++rows;
            if (a.changed >= 0) result = (a.rows ? result + ", " : "") + plural(static_cast<u64>(a.changed), "row") + " changed";
            else if (!a.rows) result = "done";
            if (!a.said.empty()) result += ": " + one_line(a.said);
        } else if (got.failed && got.fault.at == i) {
            result = one_line(got.fault.message);
        }
        list->add({std::to_string(i + 1), std::to_string(lines_to(r->text, r->all[i].from) + 1), sql_shown(r->statements[i]), result});
    }
    list->done();
    const std::string name = r->to.shown + ": ";
    const std::string path = [&] {
        const Doc* d = docs_.find_doc(r->doc);
        return d ? d->ed.path.substr(d->ed.path.find_last_of('/') + 1) : std::string("SQL");
    }();
    auto kept = std::make_shared<std::vector<SqlAnswer>>(got.answers);
    const u64 tab = tables_.answer_in(looks_[r->doc].answers, name + path, list, [this, r, kept, name](const std::string& n) {
        const size_t i = static_cast<size_t>(std::max(1, std::atoi(n.c_str())) - 1);
        if (i >= kept->size() || !(*kept)[i].rows) return status_.notify("That statement gave no rows");
        const u64 at = tables_.answer_in(looks_[r->doc].rows, name + cut_at(sql_shown(r->statements[i]), 40), (*kept)[i].rows);
        looks_[r->doc].rows = at;
    });
    looks_[r->doc].answers = tab;
    if (!got.failed) status_.notify(plural(got.answers.size(), "statement") + " run on " + r->to.shown + (rows ? ": Enter on one shows its rows" : ""));
}

// ---------------------------------------------------------------- checked as it is typed

void SqlFeature::look_soon(u64 ms) { due_ns_ = std::max<u64>(1, now_ns() + ms * 1'000'000); }

// Whether a file's database may be asked by itself.
bool SqlFeature::may_look(const Doc& d, const Where& w) const {
    if (!w.kind->reaches(w.address) || chosen_.contains(w.address)) return true;
    const std::string path = is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path);
    return !folder_held_back(trust_top(parent_of(path)));
}

void SqlFeature::look(const Doc& d) {
    due_ns_ = 0;
    const bool forced = std::exchange(forced_, false);
    const Where w = where_of(d);
    Look& l = looks_[d.id];
    if (!w.kind || d.ed.buf.size() > kTextMost) {
        std::erase_if(l.faults, [](const Fault& f) { return !f.ran; });
        l.address = w.address, l.why.clear();
        return;
    }
    if (!workspace_.config().sql_check && !forced) return;
    if (!may_look(d, w)) {
        l.address = w.address, l.faults.clear();
        l.why = "not checked: run a statement here to ask " + w.shown;
        return;
    }
    const Schema& known = schemas_[w.address];
    const bool list = !known.tables || now_ns() - known.ns > kSchemaAgain;
    looking_ = true;
    std::string text = d.ed.buf.text(0, d.ed.buf.size());
    tasks_.job([this, w, list, doc = d.id, revision = d.ed.revision(), text = std::move(text)](std::stop_token stop) mutable -> std::function<void()> {
        std::vector<SqlStatement> all = sql_statements(text);
        auto got = std::make_shared<SqlLook>(w.kind->look({w.address, w.password}, text, all, list, stop));
        if (stop.stop_requested()) return {};
        return [this, doc, revision, w, text = std::move(text), all = std::move(all), got]() mutable { looked(doc, revision, w, std::move(text), std::move(all), std::move(*got)); };
    });
}

void SqlFeature::looked(u64 doc, u64 revision, const Where& w, std::string text, std::vector<SqlStatement> all, SqlLook got) {
    looking_ = false;
    status_.redraw();
    if (got.schema) schemas_[w.address] = {got.schema, now_ns()};
    if (!docs_.find_doc(doc)) return;
    Look& l = looks_[doc];
    std::erase_if(l.faults, [&](const Fault& f) { return !f.ran || revision != l.revision; });
    l.address = w.address, l.revision = revision, l.looked = true;
    l.why = got.why.empty() ? "" : "not checked: " + one_line(got.why);
    if (!workspace_.config().sql_check) return;
    for (SqlFault& f : got.faults) {
        const SqlStatement& s = all[f.at];
        const u64 a = s.from + f.from, b = f.to > f.from ? s.from + f.to : sql_token_end(text, s.from);
        if (std::ranges::none_of(l.faults, [&](const Fault& o) { return o.a < b && a < o.b; })) l.faults.push_back({a, std::max(a + 1, b), one_line(f.message), false});
    }
}

// The mistakes under their words with what is wrong after the line, as a
// language server's problems are, in every view of the file.
void SqlFeature::marks(FrameDesc& fd) {
    const Doc* front = docs_.front_doc();
    const u64 now = now_ns();
    if (sql_doc(front)) {
        if (front->id != seen_doc_ || front->ed.revision() != seen_revision_) {
            if (front->id != seen_doc_ || !due_ns_ || !forced_) due_ns_ = now + (front->id != seen_doc_ ? 0 : kPause);
            seen_doc_ = front->id, seen_revision_ = front->ed.revision();
        }
        if (due_ns_ && now >= due_ns_ && !looking_) look(*front);
    }
    if (looks_.empty()) return;
    std::erase_if(looks_, [&](const auto& l) { return !docs_.find_doc(l.first); });
    if (notes_.size() > 200) notes_.clear();
    note_views_.resize(kViewsMost);
    deco_views_.resize(kViewsMost);
    for (u32 vi = 0; vi < fd.view_count && vi < kViewsMost; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* d = docs_.find_doc(g.doc);
        if (!sql_doc(d)) continue;
        const auto it = looks_.find(d->id);
        const Look* l = it == looks_.end() ? nullptr : &it->second;
        const bool running = run_ && run_->doc == d->id;
        if (!running && (!l || (l->faults.empty() && l->why.empty()))) continue;
        std::vector<GridNote>& notes = note_views_[vi];
        std::vector<GridDeco>& decos = deco_views_[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        decos.assign(g.decos.begin(), g.decos.end());
        const Buffer& b = d->ed.buf;
        auto say = [&](u64 line, const std::string& text, u32 ink) {
            Note& n = notes_[std::to_string(ink) + text];
            if (n.font != frame_.font().generation() || n.cells.empty()) {
                TextBox box;
                box.resize(width_of(text), 1);
                box.put(frame_.font(), 0, 0, text, ink);
                n.cells = std::move(box.cells);
                n.font = frame_.font().generation();
            }
            u32 col = d->ed.col_between(b.line_start(line), d->ed.line_end(line)) + 2;
            for (const GridNote& x : notes)
                if (x.line == line && x.row < 0) col = std::max(col, x.col + x.count + 2);
            notes.push_back({line, col, n.cells.data(), static_cast<u32>(n.cells.size())});
        };
        auto on_show = [&](u64 line) { return line >= g.top_line && line < g.bottom(); };
        if (l) {
            // (Typed in since: what is past the change is not known any more.)
            const u64 good = l->revision == d->ed.revision() ? ~0ull : d->ed.edit_log().changed_since(l->revision, d->ed.revision());
            for (const Fault& f : l->faults) {
                if (f.a >= b.size() || f.b > good) continue;
                const u64 line = b.line_of(f.a);
                if (!on_show(line)) continue;
                const u64 start = b.line_start(line), end = std::min(std::max(f.b, f.a + 1), std::max(d->ed.line_end(line), f.a + 1));
                decos.push_back({line, d->ed.col_between(start, f.a), d->ed.col_between(start, end), 1});
                say(line, cut_at(f.message, 200), kInkDiagnostic);
            }
            if (!l->why.empty() && on_show(0)) say(0, cut_at(l->why, 200), kInkMuted);
        }
        if (running && run_->revision == d->ed.revision())
            if (const u64 line = run_->file ? 0 : b.line_of(run_->all[0].to); on_show(line)) say(line, "running\xE2\x80\xA6", kInkMuted);
        g.notes = notes;
        g.decos = decos;
    }
}

int SqlFeature::wait_ms() const {
    if (!due_ns_ || looking_ || !sql_doc(docs_.front_doc())) return -1;
    const u64 now = now_ns();
    return now >= due_ns_ ? 0 : static_cast<int>((due_ns_ - now) / 1'000'000) + 1;
}

// ---------------------------------------------------------------- completion

bool SqlFeature::names(bool asked, u64* from, u32* tail, std::vector<CompletionItem>* out) {
    const Doc* d = docs_.front_doc();
    if (!sql_doc(d) || d->read_only || d->ed.buf.size() > kTextMost) return false;
    const Where w = where_of(*d);
    const std::string text = d->ed.buf.text(0, d->ed.buf.size());
    SqlSchema all;
    if (const auto it = schemas_.find(w.address); it != schemas_.end() && it->second.tables) all = *it->second.tables;
    for (SqlTableInfo& t : sql_tables_made(text, sql_statements(text)))  // (those the file makes, unless they are there)
        if (std::ranges::none_of(all.tables, [&](const SqlTableInfo& o) { return o.name == t.name; })) all.tables.push_back(std::move(t));
    static constexpr SqlDialect kAny;
    size_t start = 0;
    const std::vector<SqlOffer> offers = sql_offers(text, d->ed.cursor(), all, w.kind ? w.kind->dialect : kAny, asked, &start);
    if (offers.empty()) return false;
    *from = start, *tail = 0;
    for (const SqlOffer& o : offers) {
        if (out->size() >= 500) break;
        CompletionItem it;
        it.label = it.filter = o.label;
        it.insert = o.insert;
        it.detail = o.detail;
        it.replace_from = start;
        it.kind = o.kind == SqlOffer::kColumn ? 5 : o.kind == SqlOffer::kTable ? 7 : o.kind == SqlOffer::kSchema ? 9 : o.kind == SqlOffer::kAlias ? 6 : o.kind == SqlOffer::kFunction ? 3 : 14;  // (Field, Class, Module, Variable, Function, Keyword)
        out->push_back(std::move(it));
    }
    return true;
}

std::string SqlFeature::dump() {
    const Doc* d = docs_.front_doc();
    if (!sql_doc(d)) return "sql: not a .sql file";
    frame_.frame_now();  // (it is looked at as a frame is drawn)
    tasks_.settle_until([this] { return !looking_ && !due_ns_; }, 20'000);
    const Where w = where_of(*d);
    std::string out = "sql: " + (w.kind ? std::string(w.kind->name) + " " + w.shown : "no database");
    if (const auto it = schemas_.find(w.address); it != schemas_.end() && it->second.tables) out += " " + plural(it->second.tables->tables.size(), "table");
    const auto it = looks_.find(d->id);
    if (it == looks_.end()) return out;
    if (!it->second.why.empty()) out += " | " + it->second.why;
    std::vector<Fault> faults = it->second.faults;
    std::ranges::sort(faults, {}, &Fault::a);
    for (const Fault& f : faults) {
        const u64 line = d->ed.buf.line_of(f.a);
        out += " | " + std::to_string(line + 1) + ":" + std::to_string(f.a - d->ed.buf.line_start(line) + 1) + " '" + d->ed.buf.text(f.a, f.b - f.a) + "' " + f.message;
    }
    return out;
}

}  // namespace blit
