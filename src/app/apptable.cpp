// The table tabs in the app (tabletabs.hpp has what they show and are
// asked): a CSV or TSV file opened as a table in a tab, or as its text,
// and a SQLite database's tables;
// their views given to them in their tabs' order, each where its tab is;
// keys and the mouse passed to the one they are for; and the find box, the
// clipboard, files opened at a line and text tabs lent to them (Tables,
// their Host).
#include <SDL3/SDL.h>

#include <algorithm>
#include <memory>
#include <mutex>

#include "apptable.hpp"
#include "apppython.hpp"
#include "datafile.hpp"
#include "doc.hpp"
#include "docsaccess.hpp"
#include "escapes.hpp"
#include "hops.hpp"
#include "strutil.hpp"
#include "compute.hpp"
#include "csv.hpp"
#include "engine.hpp"
#include "fnv.hpp"
#include "install.hpp"
#include "missing.hpp"
#include "numbuf.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "rowtable.hpp"
#include "table.hpp"
#include "tabletabs.hpp"
#include "tfevents.hpp"
#include "fsio.hpp"
#include "wake.hpp"

namespace blit {

struct TableFeature::Tables final : TableTabs::Host {
    TableFeature& feature;
    TableTabs tabs;

    explicit Tables(TableFeature& f) : feature(f), tabs(*this, f.frame_.renderer()) {}

    TabLooks looks() override { return feature.panels_.tab_looks(); }
    float scroll_lines() override { return feature.workspace_.config().scroll_lines; }
    void redraw() override { feature.status_.redraw(); }
    void copy(const std::string& text) override {
        feature.input_.clip_set(text);
    }
    void ask_text(u64 doc, const std::string& title, std::function<void(TableView&, const std::string&)> answer, const std::string& typed = {}, const std::string& wrong = {}) override {
        feature.status_.ask(title, typed, [this, doc, answer = std::move(answer)](const std::string& s) {
            Doc* d = feature.docs_.find_doc(doc);
            if (d && d->table) answer(*d->table, s);
        });
        if (!wrong.empty()) feature.status_.find_ask_footer(wrong, true);
    }
    void ask_save(u64 doc, const std::string& title, const std::string& of, const std::string& name, std::function<void(TableView&, const std::string&)> answer) override {
        const std::string dir = of.empty() || is_remote(of) ? feature.workspace_.work_root() : parent_of(full_path(of));
        std::string file = name;
        for (char& c : file)
            if (c == '/' || c == ':') c = '-';
        feature.status_.ask(title, dir + "/" + file, [this, doc, answer = std::move(answer)](const std::string& typed) {
            if (typed.empty()) return;
            std::string path = full_path(typed);
            if (!path.ends_with(".csv") && !path.ends_with(".tsv")) path += ".csv";
            if (fs_kind(path) == 2) return feature.status_.notify(path + " is a folder", 1);
            if (fs_kind(path) == 1 && !feature.status_.confirm(std::string(path_base(path)) + " is there: write over it?", "Write over it")) return;
            Doc* d = feature.docs_.find_doc(doc);
            if (d && d->table) answer(*d->table, path);
        });
    }
    void saved(const std::string& said, const std::string& path) override { feature.status_.notify(said, path.empty() ? 1 : 0, path); }
    void go_to(const std::string& path, u32 line, u32 col) override { feature.docs_.go_to(path, line, col); }
    void go_to_recorded(const std::string& from, const std::string& file, u32 line) override { feature.go_to_recorded(from, file, line); }
    bool source_of(u64 doc, const std::string& cell) override { return feature.views_.report_cell_source(doc, cell); }
    void compute_compare(u64 doc, const std::string& path, std::shared_ptr<const ComputeModel> m) override { feature.compute_compare(doc, path, std::move(m)); }
    std::function<std::string()> python_for(const std::string& full) override { return feature.views_.python_for_reader(parent_of(full)); }
    void open_picture(const std::string& full) override { feature.views_.open_data_picture(full); }
    void open_rows(const std::string& title, std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)> make) override { feature.open_source(title, std::move(make)); }
    void query_buffer(const std::string& db) override { feature.views_.query_buffer(db); }
    void retitle(u64 doc, const std::string& title) override {
        if (Doc* d = feature.docs_.find_doc(doc)) d->title = title;
        feature.status_.redraw();
    }
    void text_instead(u64 doc, const std::string& path) override {
        feature.tasks_.job([this, doc, path](std::stop_token) -> std::function<void()> {  // (not while its tab is being drawn)
            return [this, doc, path] {
                feature.layout_.doc_close_forced(doc);
                feature.views_.open_as_text(path);
            };
        });
    }
    void show_page(const std::string& title, const std::string& markdown) override { feature.panels_.open_page(title, markdown); }
    void chart_inks(float (*ink)[3]) override {
        const TabLooks lk = feature.panels_.tab_looks();
        md_ink_colours(*lk.colours, lk.theme->bg, ink);
    }
    void show_text(const std::string& title, const std::string& text) override {
        Doc* d = feature.docs_.new_doc();
        d->title = title;
        d->read_only = true;
        d->ed.open_bytes({}, text);
        d->ed.mark_saved();
        feature.docs_.show_doc(d->id);
    }
};

TableFeature::Tables& TableFeature::made() {
    if (!tables_) tables_ = std::make_shared<Tables>(*this);
    return *tables_;
}

void TableFeature::gone() { tables_.reset(); }

// The views open, in their tabs' order (`front`: only those in front of their splits).
std::vector<TableView*> TableFeature::views(bool front) const {
    std::vector<TableView*> out;
    layout_.each_tab([&](Doc& d, bool in_front) {
        if (d.table && (in_front || !front)) out.push_back(d.table.get());
    });
    return out;
}

// A CSV or TSV file as a table in a tab of its own, or a database's tables
// (open_path() sends them here; another machine's CSV comes as text first, and its bytes are given
// here once they are there and it is not a capture: appremote.cpp).
bool TableFeature::open(const std::string& full, Pane* in, size_t in_at, std::string* bytes) {
    Tables& t = made();
    return layout_.view_tab_open(full, [&](Doc& d) { d.table = t.tabs.open(full, d.id, bytes); }, in, in_at) != nullptr;
}

// "Open TensorBoard's logs…": a folder asked for (the project's runs/ or
// logs/ offered, where it has one).
void TableFeature::tensorboard_pick() {
    std::string root = workspace_.build_root();
    while (root.size() > 1 && root.back() == '/') root.pop_back();
    std::string typed = root + "/";
    for (const char* d : {"runs", "logs", "lightning_logs", "tb_logs"})
        if (fs_kind(root + "/" + d) == 2) {
            typed = root + "/" + d + "/";
            break;
        }
    status_.ask_folder("TensorBoard's logs in", typed, [this](const std::string& chose) {
        if (!chose.empty()) tensorboard_open(chose);
    });
}

// The events files under the folder (its runs: the folders they are in),
// read on a thread, their scalars written as a CSV in blit's cache and
// opened as a table. Opened again, read again (a run still going: its
// steps so far).
void TableFeature::tensorboard_open(const std::string& chosen) {
    std::string dir = chosen;
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    status_.notify("Reading TensorBoard's logs in " + dir + "\xE2\x80\xA6");
    tasks_.job([this, dir](std::stop_token stop) -> std::function<void()> {
        std::vector<TfRun> runs;
        std::string why;
        size_t files = 0;
        std::vector<std::pair<std::string, int>> todo = {{dir, 0}};
        while (!todo.empty() && files < 2000 && !stop.stop_requested()) {
            const auto [d, depth] = todo.back();
            todo.pop_back();
            for (const FsEntry& e : fs_list(d)) {
                const std::string path = d + "/" + e.name;
                if (e.dir) {
                    if (depth < 6 && !e.name.starts_with(".")) todo.push_back({path, depth + 1});
                    continue;
                }
                if (!e.name.starts_with("events.out.tfevents.")) continue;
                ++files;
                std::string bytes;
                if (!fs_read(path, &bytes, 1ull << 30)) continue;
                const std::string run = d.size() > dir.size() ? d.substr(dir.size() + 1) : dir.substr(dir.find_last_of('/') + 1);
                auto it = std::ranges::find(runs, run, &TfRun::name);
                if (it == runs.end()) {
                    runs.push_back({run, {}});
                    it = runs.end() - 1;
                }
                if (!tf_scalars(bytes, &it->scalars, &why)) why = e.name + ": " + why;
            }
        }
        std::erase_if(runs, [](const TfRun& r) { return r.scalars.empty(); });
        std::ranges::sort(runs, {}, &TfRun::name);
        for (TfRun& r : runs) std::ranges::stable_sort(r.scalars, {}, &TfScalar::step);
        std::string csv, err;
        std::string name = dir.substr(dir.find_last_of('/') + 1);
        for (char& c : name)
            if (c == '/' || c == ' ') c = '_';
        // (In a folder of the logs' own: another project's "runs" is another table.)
        char of[20];
        std::snprintf(of, sizeof of, "%016llx", static_cast<unsigned long long>(fnv1a(dir)));
        const std::string out = cache_dir() + "/tensorboard/" + of + "/" + (name.empty() ? std::string("logs") : name) + ".csv";
        bool wrote = false;
        if (!runs.empty()) {
            csv = tf_table_csv(runs);
            wrote = fs_mkdirs(parent_of(out), &err) && fs_write(out, csv, &err);
        }
        return [this, dir, out, files, runs = runs.size(), wrote, why, err] {
            if (!files) return status_.notify("No TensorBoard events files in " + dir, 1);
            if (!runs) return status_.notify("No scalars in TensorBoard's logs in " + dir + (why.empty() ? std::string() : " (" + why + ")"), 1);
            if (!wrote) return status_.notify("Cannot write the table: " + err, 2);
            Pane* in = nullptr;  // (opened before: read again, in its place)
            size_t at = 0;
            if (layout_.tab_where([&](const Doc& d) { return d.table && d.ed.path == out; }, &in, &at)) return (void)open(out, in, at);
            open(out);
            status_.notify(std::to_string(runs) + (runs == 1 ? " run" : " runs") + " read: p plots a column, a Ctrl+V block several");
        };
    });
}

// Rows from elsewhere (a notebook kernel's DataFrame: kerneltable.hpp) as a
// table in a tab of its own, named `name`.
bool TableFeature::open_source(const std::string& name, std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)> make, std::function<void(const std::string&)> enter, u64 in_doc) {
    Tables& t = made();
    if (Doc* there = in_doc ? docs_.find_doc(in_doc) : nullptr; there && there->table) {  // (that tab's rows, again)
        there->title = name;
        there->table = t.tabs.open_source(name, there->id, std::move(make), std::move(enter));
        status_.redraw();
        return true;
    }
    layout_.view_tab_add([&](Doc& d) {
        d.title = name;
        d.table = t.tabs.open_source(name, d.id, std::move(make), std::move(enter));
    });
    return true;
}

// A query buffer's answers (appsql.cpp).
void TableFeature::answer(const std::string& db, const std::string& sql, std::shared_ptr<TableSource> rows, bool cut, bool wrote) {
    Tables& t = made();
    Doc* tab = nullptr;
    const Pane* here = layout_.tab_split(docs_.front_id());  // (one behind the .sql file would hide it)
    layout_.each_tab_split([&](Pane* split, Doc& d, bool) {
        if (!tab && split != here && d.table && d.ed.path == db) tab = &d;
    });
    if (tab) layout_.tab_shown_there(tab->id);
    else
        tab = layout_.view_tab_below([&](Doc& d) {
            d.ed.path = db;
            d.read_only = true;
            d.table = t.tabs.open(db, d.id);
        });
    t.tabs.answer(*tab->table, sql, std::move(rows), cut, wrote);
    status_.redraw();
}

u64 TableFeature::answer_in(u64 tab, const std::string& title, std::shared_ptr<TableSource> rows, std::function<void(const std::string&)> enter) {
    Tables& t = made();
    Doc* d = tab ? docs_.find_doc(tab) : nullptr;
    auto fill = [&](Doc& to) {
        to.title = title;
        to.read_only = true;
        to.table = t.tabs.open_source(title, std::move(rows), to.id, std::move(enter));
    };
    if (d && d->table && layout_.tab_split(d->id) != layout_.tab_split(docs_.front_id())) fill(*d), layout_.tab_shown_there(d->id);
    else d = layout_.view_tab_below(fill);
    status_.redraw();
    return d->id;
}

void TableFeature::database_changed(const std::string& db) {
    layout_.each_tab([&](Doc& d, bool) {
        if (d.table && d.ed.path == db) made().tabs.database_changed(*d.table);
    });
}

// Rows made here (a JSON array's: appjson.cpp) in a table tab of their own, beside the one in front.
void TableFeature::show_source(const std::string& title, std::unique_ptr<TableSource> src) {
    Tables& t = made();
    layout_.view_tab_add([&](Doc& d) {
        d.title = title;
        d.table = t.tabs.open_source(title, std::move(src), d.id);
    });
}

u64 TableFeature::show_rows(TableRows rows) {
    Tables& t = made();
    return layout_.view_tab_add([&](Doc& d) {
        d.title = rows.title;
        d.table = t.tabs.open_rows(std::move(rows), d.id);
    })->id;
}

bool TableFeature::add_rows(u64 doc, std::vector<TableRow> more) {
    Doc* d = docs_.find_doc(doc);
    if (!d || !d->table) return false;
    made().tabs.add_rows(*d->table, std::move(more));
    return true;
}

void TableFeature::feed(u64 doc, TableFeed feed) {
    Doc* d = docs_.find_doc(doc);
    if (!d) return;
    Tables& t = made();
    if (d->table) t.tabs.feed(*d->table, std::move(feed));
    else d->table = t.tabs.open_feed(std::move(feed), doc);
    status_.redraw();
}

TableCursor TableFeature::cursor(u64 doc) {
    Doc* d = docs_.find_doc(doc);
    return d && d->table ? made().tabs.cursor(*d->table) : TableCursor{};
}

std::vector<u64> TableFeature::shown_ids(u64 doc) {
    Doc* d = docs_.find_doc(doc);
    return d && d->table ? TableTabs::shown_ids(*d->table) : std::vector<u64>();
}

u64 TableFeature::plot_numbers(const std::string& title, std::unique_ptr<NumTable> numbers, i64 x, bool markers, u64 in_doc) {
    Tables& t = made();
    std::vector<u32> ys;
    for (u32 c = 0; c < numbers->columns().size(); ++c)
        if (static_cast<i64>(c) != x) ys.push_back(c);
    auto fill = [&](Doc& d) {
        d.title = title;
        d.table = t.tabs.open_source(title, std::move(numbers), d.id);
        TableTabs::plot_when_read(*d.table, x, std::move(ys), markers);
    };
    if (Doc* there = in_doc ? docs_.find_doc(in_doc) : nullptr; there && there->table) {
        fill(*there);
        status_.redraw();
        return in_doc;
    }
    return layout_.view_tab_add(fill)->id;
}

void TableFeature::cell_inks(u64 doc, const std::vector<std::array<u64, 3>>& inks) {
    Doc* d = docs_.find_doc(doc);
    if (!d || !d->table || !tables_) return;
    std::vector<TableTabs::CellInk> list;
    list.reserve(inks.size());
    for (const auto& [row, col, ink] : inks) list.push_back({row, static_cast<u32>(col), static_cast<u32>(ink)});
    tables_->tabs.cell_inks(*d->table, list);
}

void TableFeature::save_shown() {
    Doc* const d = docs_.front_doc();
    if (!d || !d->table) return status_.notify("No table in front");
    made().tabs.save_shown(*d->table);
}

void TableFeature::group() {
    Doc* const d = docs_.front_doc();
    if (!d || !d->table) return status_.notify("No table in front");
    made().tabs.group(*d->table);
}

// The table in front as its text, or the CSV or TSV file in front as a table.
void TableFeature::toggle() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || !TableTabs::is_table_path(d.ed.path)) return status_.notify("Not a CSV or TSV file");
    const std::string path = d.ed.path;
    const bool to_text = d.table != nullptr;
    // One open already, as the other: brought to the front.
    Pane* in = nullptr;
    size_t at = 0;
    if (layout_.tab_where([&](const Doc& o) { return o.ed.path == path && (o.table != nullptr) != to_text; }, &in, &at)) {
        layout_.tab_focus_at(in, at);
        return;
    }
    if (!to_text) {
        open(path);
        return;
    }
    views_.open_as_text(path);  // (this once, the file's text, though its table is open)
}

// "Open a folder of arrays…": a Zarr store is a folder, asked for as one.
void TableFeature::arrays_pick() {
    std::string root = workspace_.build_root();
    while (root.size() > 1 && root.back() == '/') root.pop_back();
    status_.ask_folder("Arrays (Zarr) in", root + "/", [this](const std::string& chose) {
        if (!chose.empty()) arrays_open(chose);
    });
}

bool TableFeature::arrays_open(const std::string& folder) {
    std::string dir = folder;
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    if (!is_remote(dir) && !is_array_folder(dir)) return status_.notify("No arrays in " + dir + ": it has no zarr.json, .zgroup or .zarray", 1), false;
    return open(dir);
}

void TableFeature::array_details() {
    Doc& d = *docs_.front_doc();
    if (!d.table || !tables_ || !tables_->tabs.array_details(*d.table)) status_.notify("Not a file of arrays");
}

bool TableFeature::arrays_front() const {
    const Doc& d = *docs_.front_doc();
    return d.table && TableTabs::has_arrays(*d.table);
}

void TableFeature::sync() {
    if (tables_) tables_->tabs.sync(views(false));
}

void TableFeature::layout(FrameDesc& fd) {
    if (!tables_) return;
    std::vector<TableTabs::Placed> on_show;
    layout_.each_split([&](Pane*, Doc& d, int x, int y, int w, int h) {
        if (d.table) on_show.push_back({d.table.get(), x, y, w, h});
    });
    tables_->tabs.layout(on_show, fd);
}

// The table tab in front of its split under a point (null: none), and its split.
Doc* TableFeature::hit(int px, int py, Pane** split) {
    Doc* found = nullptr;
    layout_.each_split([&](Pane* p, Doc& d, int, int, int, int) {
        if (found || !d.table || !TableTabs::hit(*d.table, px, py)) return;
        found = &d;
        if (split) *split = p;
    });
    return found;
}

bool TableFeature::key(const SDL_KeyboardEvent& k) {
    Doc* const d = docs_.front_doc();
    if (!d || !d->table || input_.keys_taken_elsewhere()) return false;
    if (tables_->tabs.key(*d->table, k) == TableTabs::Key::kNotMine) return false;
    panels_.key_taken();
    status_.redraw();
    return true;
}

bool TableFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    Doc* const d = hit(static_cast<int>(mx), static_cast<int>(my), nullptr);
    if (!d) return false;
    tables_->tabs.wheel(*d->table, w, SDL_GetModState(), my);
    status_.redraw();
    return true;
}

// A click gives the tab the keyboard, and the tab the click.
bool TableFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    const float px = b.x * frame_.density(), py = b.y * frame_.density();
    Pane* split = nullptr;
    Doc* const d = hit(static_cast<int>(px), static_cast<int>(py), &split);
    if (!d) return false;
    input_.keys_back(split);
    status_.redraw();
    tables_->tabs.mouse_down(*d->table, b, px, py);
    return true;
}

// Over a plot: what is under the pointer, read out.
bool TableFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!tables_) return false;
    const float px = m.x * frame_.density(), py = m.y * frame_.density();
    Doc* const d = hit(static_cast<int>(px), static_cast<int>(py), nullptr);
    if (!d) return false;
    tables_->tabs.mouse_motion(*d->table, px, py);
    return false;  // (the pointer's shape and the rest still follow it)
}

bool TableFeature::busy() const { return going_ || (tables_ && tables_->tabs.busy(views(false))); }

// (The tests: the first table tab in front, else the first behind.)
std::string TableFeature::dump(std::string_view what) {
    std::vector<TableView*> front = views(true);
    if (front.empty()) front = views(false);  // (one behind another tab: what Enter opened came to the front)
    if (!tables_ || front.empty()) return "no table tab";
    return what.empty() ? tables_->tabs.dump(*front.front()) : tables_->tabs.dump_more(front.front(), what);
}

// Waits until the tables are read and their workers done (20 s at most).
void TableFeature::wait() {
    tasks_.settle_until([&] { return !busy(); }, 20'000);
    frame_.frame_now();
}

// ---------------------------------------------------------------- compared

struct TableFeature::CompareUi {
    struct Done {
        u64 doc = 0;
        std::string host, prefix, dir, self;     // where the database is, and its own workload's folder
        std::shared_ptr<const ComputeModel> m;
        bool listed = false;                      // (else compared)
        bool reports = false;                     // (its choices are report files, not workload folders)
        std::vector<std::pair<std::string, std::string>> folders;  // each workload folder beside it, its GPU's arch
        std::string db, why;                      // (compared) the database it made, or why not
    };
    std::mutex mu;
    std::vector<Done> done;                 // (under mu)
    std::vector<std::shared_ptr<Engine>> runs;
};

namespace {

// rocprof-compute's ERROR lines, their colours gone; else its last line.
std::string compute_said(const std::string& text) {
    std::string out, last;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string l = without_escapes(std::string_view(text).substr(at, nl - at), true);
        at = nl + 1;
        const size_t a = l.find_first_not_of(" \t");
        if (a == std::string::npos) continue;
        l = l.substr(a);
        last = l;
        if (l.starts_with("ERROR ")) out += (out.empty() ? "" : "; ") + l.substr(6);
    }
    return out.empty() ? last : out;
}

std::string base_of(const std::string& path) { return std::string(path_base(path)); }

// A workload folder's name: its parent's (".../saxpy-2026-12-01-142233/workload").
std::string workload_name(const std::string& folder) {
    const std::string parent = folder.substr(0, folder.rfind('/'));
    return base_of(parent);
}

}  // namespace

void TableFeature::go_to_recorded(const std::string& from, const std::string& file, u32 line) {
    std::string host, path = from;
    if (is_remote(from)) split_remote(from, &host, &path);
    const std::string prefix = host.empty() ? std::string() : remote_prefix(host);
    std::vector<std::string> tries;
    if (file.starts_with('/')) tries.push_back(prefix + file);
    std::string slashes = file;
    std::ranges::replace(slashes, '\\', '/');
    for (const std::string& dir : {prefix + path.substr(0, path.rfind('/')), workspace_.build_root()})
        for (size_t at = slashes.starts_with('/') ? 1 : 0; !dir.empty(); ++at) {  // (each shorter end of its path)
            tries.push_back(dir + "/" + slashes.substr(at));
            if (at = slashes.find('/', at); at == std::string::npos) break;
        }
    going_ = true;
    tasks_.job([this, tries, file, line](std::stop_token stop) -> std::function<void()> {
        for (const std::string& t : tries) {
            if (stop.stop_requested()) return {};
            if (fs_kind(t) == 1) return [this, t, line] { going_ = false, docs_.go_to(t, line, 1); };
        }
        return [this, file] { going_ = false, status_.notify("The source is not here: " + file, 1); };
    });
}

void TableFeature::compute_compare(u64 doc, const std::string& full, std::shared_ptr<const ComputeModel> m) {
    if (!m) return;
    if (!compare_) compare_ = std::make_shared<CompareUi>();
    std::string host, path = full;
    if (is_remote(full)) split_remote(full, &host, &path);
    CompareUi::Done d;
    d.doc = doc, d.host = host, d.prefix = host.empty() ? std::string() : remote_prefix(host), d.m = m, d.listed = true;
    d.dir = path.substr(0, path.rfind('/'));
    d.self = d.dir + "/" + m->workload + "/workload";
    // The workload folders beside it (as the GPU counters kind keeps them), each with its GPU's arch.
    // (A report holds all of its own, so another is compared with it here: the reports beside it.)
    d.reports = !m->each.empty();
    if (d.reports) d.self = path;
    EngineSpec spec;
    spec.host = host;
    spec.argv = {"/bin/sh", "-c",
                 d.reports ? "for f in \"$1\"/*.ncu-rep \"$1\"/*.ncu-repz; do [ -f \"$f\" ] && echo \"$f|\"; done; true"
                           : "for d in \"$1\"/*/workload; do [ -f \"$d/sysinfo.csv\" ] || continue; "
                             "echo \"$d|\"; head -n 2 \"$d/sysinfo.csv\" 2>/dev/null | cut -c1-60000 | sed 's/^/ /'; done; true",
                 "sh", d.dir};
    spec.timeout_ms = 30'000;
    auto lines = std::make_shared<std::vector<std::string>>();
    auto mu = std::make_shared<std::mutex>();
    std::shared_ptr<CompareUi> keep = compare_;
    keep->runs.push_back(Engine::run(
        std::move(spec),
        [lines, mu](std::string_view line, Engine::Stream s) {
            if (s != Engine::kOut) return;
            std::lock_guard lock(*mu);
            lines->emplace_back(line);
        },
        [keep, lines, mu, d](const EngineExit&) mutable {
            {
                std::lock_guard lock(*mu);
                std::vector<std::string> names;  // (a folder's line, then its sysinfo.csv's columns and their values, each after a space)
                for (const std::string& l : *lines)
                    if (l.starts_with('/') && l.ends_with('|')) d.folders.push_back({l.substr(0, l.size() - 1), {}}), names.clear();
                    else if (l.starts_with(' ') && names.empty()) names = csv_fields(std::string_view(l).substr(1));
                    else if (l.starts_with(' ') && !d.folders.empty()) {
                        const std::vector<std::string> values = csv_fields(std::string_view(l).substr(1));
                        const size_t c = static_cast<size_t>(std::ranges::find(names, std::string("gpu_arch")) - names.begin());
                        if (c < names.size() && c < values.size()) d.folders.back().second = values[c];
                    }
            }
            {
                std::lock_guard lock(keep->mu);
                keep->done.push_back(std::move(d));
            }
            post_wake(Wake::kCompare);
        }));
}

bool TableFeature::compare_idle() const {
    if (!compare_) return true;
    std::lock_guard lock(compare_->mu);
    if (!compare_->done.empty()) return false;
    return std::ranges::none_of(compare_->runs, [](const std::shared_ptr<Engine>& e) { return e->running(); });
}

void TableFeature::compute_compare_done() {
    if (!compare_) return;
    CompareUi& u = *compare_;
    std::vector<CompareUi::Done> done;
    {
        std::lock_guard lock(u.mu);
        done.swap(u.done);
    }
    std::erase_if(u.runs, [](const std::shared_ptr<Engine>& e) { return !e->running(); });
    for (CompareUi::Done& d : done) {
        if (!d.listed) {
            if (!d.why.empty()) {
                status_.notify(d.why, 2);
                continue;
            }
            open(d.prefix + d.db);
            continue;
        }
        const ComputeModel& m = *d.m;
        if (d.reports) {
            std::vector<std::string> items, files;
            if (m.base) items.push_back("No baseline"), files.push_back({});
            for (const auto& [file, none] : d.folders)
                if (file != d.self) items.push_back(base_of(file)), files.push_back(d.prefix + file);
            if (items.empty()) {
                status_.notify("No report to compare " + m.workload + " with: no other one beside it in " + d.dir + (d.host.empty() ? "" : " on " + d.host), 1);
                continue;
            }
            status_.choose("Compare " + m.workload + " with", std::move(items), [this, files, id = d.doc](int i) {
                Doc* doc = docs_.find_doc(id);
                if (i >= 0 && static_cast<size_t>(i) < files.size() && doc && doc->table && tables_) tables_->tabs.compute_baseline(*doc->table, files[static_cast<size_t>(i)]);
            });
            continue;
        }
        // What to compare with: the database's other workloads, none, and the folders beside it.
        struct Choice {
            i64 row = -2;          // (a workload in the database; -1: none)
            std::string folder;    // (else a folder beside it)
        };
        std::vector<std::string> items;
        std::vector<Choice> choices;
        for (u32 r = 0; r < m.workload_names.size(); ++r) {
            if (r == m.shown_row || (m.base && r == m.base_row)) continue;
            items.push_back(m.workload_names[r] + " (in this database)");
            choices.push_back({r, {}});
        }
        if (m.base) {
            items.push_back("No baseline");
            choices.push_back({-1, {}});
        }
        bool self_there = false;
        for (const auto& [folder, arch] : d.folders) {
            if (folder == d.self) {
                self_there = true;
                continue;
            }
            std::string label = workload_name(folder);
            if (!arch.empty()) label += " \xC2\xB7 " + arch;
            if (!arch.empty() && !m.arch.empty() && arch != m.arch) label += " (another GPU)";
            items.push_back(label);
            choices.push_back({-2, folder});
        }
        if (items.empty()) {
            status_.notify("No workload to compare " + m.workload + " with: none other in its database, and no workload folder beside it in " + d.dir + (d.host.empty() ? "" : " on " + hop_label(d.host)), 1);
            continue;
        }
        const bool compares = self_there || d.folders.empty();
        auto ctx = std::make_shared<CompareUi::Done>(std::move(d));
        status_.choose("Compare " + m.workload + " with", std::move(items), [this, ctx, choices, self_there](int i) {
            if (i < 0 || static_cast<size_t>(i) >= choices.size()) return;
            const Choice& c = choices[static_cast<size_t>(i)];
            Doc* doc = docs_.find_doc(ctx->doc);
            if (c.row != -2) {
                if (doc && doc->table && tables_) tables_->tabs.compute_reload(*doc->table, ctx->m->shown_row, c.row);
                return;
            }
            if (!self_there)
                return status_.notify("This database's own workload folder is not beside it (" + ctx->self + "), and rocprof-compute compares workload folders", 1);
            // rocprof-compute's analyze -p BASE -p THIS, there, into a database beside them.
            std::string name = ctx->m->workload + "-vs-" + workload_name(c.folder);
            for (char& ch : name)
                if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '_' && ch != '-') ch = '_';
            std::vector<std::string> argv{"/bin/sh", "-c", rocm_tool_shell(true), "sh"};
            const auto engines = perf_.script_gpu_engines(ctx->host.empty() ? "here" : ctx->host);
            std::vector<std::string> tool{"rocprof-compute"};
            for (const char* k : {"analyze", "rocprof_compute"})
                if (const auto it = engines.find(k); it != engines.end() && !it->second.empty()) {
                    tool = it->second;
                    break;
                }
            argv.insert(argv.end(), tool.begin(), tool.end());
            argv.insert(argv.end(), {"analyze", "-p", c.folder, "-p", ctx->self, "--output-format", "db", "--output-name", name});
            EngineSpec spec;
            spec.host = ctx->host;
            spec.argv = std::move(argv);
            spec.cwd = ctx->dir;
            status_.notify("Comparing " + ctx->m->workload + " with " + workload_name(c.folder) + ": rocprof-compute on " + machine_name(ctx->host) + "\xE2\x80\xA6");
            auto said = std::make_shared<std::string>();
            auto mu = std::make_shared<std::mutex>();
            std::shared_ptr<CompareUi> keep = compare_;
            CompareUi::Done r;
            r.doc = ctx->doc, r.host = ctx->host, r.prefix = ctx->prefix, r.dir = ctx->dir;
            r.db = ctx->dir + "/" + name + ".db";
            keep->runs.push_back(Engine::run(
                std::move(spec),
                [said, mu](std::string_view line, Engine::Stream) {
                    std::lock_guard lock(*mu);
                    if (said->size() < (256u << 10)) said->append(line).push_back('\n');
                },
                [keep, said, mu, r, tool](const EngineExit& e) mutable {
                    std::string text;
                    {
                        std::lock_guard lock(*mu);
                        text = *said;
                    }
                    if (e.code == 127) {
                        const std::string missing = shell_not_found(text);
                        r.why = not_installed(missing.empty() ? tool[0] : missing, r.host) + " (nor in /opt/rocm/bin)";
                    } else if (e.code != 0 && rocprof_compute_python_missing(text)) {
                        r.why = rocprof_compute_python_text(text, r.host);
                    } else if (e.code != 0 || !e.started) {
                        const std::string why = !e.error.empty() ? e.error : compute_said(text);
                        r.why = "rocprof-compute could not compare them" + (r.host.empty() ? std::string() : " on " + hop_label(r.host)) + (why.empty() ? "" : ": " + why);
                    }
                    {
                        std::lock_guard lock(keep->mu);
                        keep->done.push_back(std::move(r));
                    }
                    post_wake(Wake::kCompare);
                }));
        });
        status_.find_ask_footer(compares ? std::string() : "This database's own workload folder is not beside it");
    }
    status_.redraw();
}

}  // namespace blit
