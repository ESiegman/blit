// The table tabs in the app (tabletabs.hpp has what they show and are
// asked): a CSV or TSV file opened as a table in a tab, or as its text,
// and a SQLite database's tables;
// their views given to them in their tabs' order, each where its tab is;
// keys and the mouse passed to the one they are for; and the find box, the
// clipboard, files opened at a line and text tabs lent to them (Tables,
// their Host).
#include <SDL3/SDL.h>

#include <algorithm>
#include <mutex>

#include "app.hpp"
#include "compute.hpp"
#include "engine.hpp"
#include "install.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "table.hpp"
#include "tabletabs.hpp"
#include "tfevents.hpp"
#include "fsio.hpp"
#include "wake.hpp"

namespace blit {

struct App::Tables final : TableTabs::Host {
    App& app;
    TableTabs tabs;

    explicit Tables(App& a) : app(a), tabs(*this, *a.gpu_) {}

    TabLooks looks() override { return app.tab_looks(); }
    float scroll_lines() override { return app.cfg_.scroll_lines; }
    void redraw() override { app.dirty_ = true; }
    void copy(const std::string& text) override {
        if (app.win_) SDL_SetClipboardText(text.c_str());
    }
    void ask_text(u64 doc, const std::string& title, std::function<void(TableView&, const std::string&)> answer) override {
        app.find_choose(kFindInput, title, "", [this, doc, answer = std::move(answer)](const std::string& s) {
            Doc* d = app.find_doc(doc);
            if (d && d->table) answer(*d->table, s);
        });
    }
    void go_to(const std::string& path, u32 line, u32 col) override { app.go_to_place(path, line, col); }
    bool source_of(u64 doc, const std::string& cell) override { return app.report_cell_source(doc, cell); }
    void compute_compare(u64 doc, const std::string& path, std::shared_ptr<const ComputeModel> m) override { app.compute_compare(doc, path, std::move(m)); }
    std::function<std::string()> python_for(const std::string& full) override {
        // (Waited for on the reader's thread: a first open before the
        // folder's Python is found asks the project's, not python3.)
        const std::string dir = parent_of(full);
        if (const std::optional<PyFound> py = app.py_known(dir))
            return [exe = !py->exe.empty() && py->from != "uv" ? py->exe : std::string("python3")] { return exe; };
        return [py = app.py_ui(), dir, top = app.py_top(dir)] {
            PyFound f;
            App::py_wait(py, dir, top, &f);
            return !f.exe.empty() && f.from != "uv" ? f.exe : std::string("python3");
        };
    }
    void open_picture(const std::string& full) override { app.image_open(full, true); }
    void query_buffer(const std::string& db) override { app.sql_buffer_open(db); }
    void retitle(u64 doc, const std::string& title) override {
        if (Doc* d = app.find_doc(doc)) d->title = title;
        app.dirty_ = true;
    }
    void chart_inks(float (*ink)[3]) override {
        const TabLooks lk = app.tab_looks();
        md_ink_colours(*lk.colours, lk.theme->bg, ink);
    }
    void show_text(const std::string& title, const std::string& text) override {
        Doc* d = app.add_doc(app.pane_->tab + 1);
        d->title = title;
        d->read_only = true;
        d->ed.open_bytes({}, text);
        d->ed.mark_saved();
        app.tab_show(app.pane_->tab + 1);
    }
};

// The views open, in their tabs' order (`front`: only those in front of their splits).
std::vector<TableView*> App::table_views(bool front) const {
    std::vector<TableView*> out;
    for (const std::unique_ptr<Pane>& pane : panes_) {
        if (front) {
            if (pane->doc && pane->doc->table) out.push_back(pane->doc->table.get());
            continue;
        }
        for (const std::shared_ptr<Doc>& d : pane->docs)
            if (d->table) out.push_back(d->table.get());
    }
    return out;
}

// A CSV or TSV file as a table in a tab of its own, or a database's tables
// (open_path() sends them here; another machine's CSV comes as text first, and its bytes are given
// here once they are there and it is not a capture: appremote.cpp).
bool App::table_open(const std::string& full, Pane* in, size_t in_at, std::string* bytes) {
    if (!tables_) tables_ = std::make_shared<Tables>(*this);
    auto fresh = std::make_shared<Doc>();
    fresh->ed.path = full;
    fresh->read_only = true;
    fresh->id = next_doc_id_++;
    if (!is_remote(full)) recent_add(full, false);
    fresh->table = tables_->tabs.open(full, fresh->id, bytes);
    if (in && in_at < in->docs.size()) return doc_in_place(in, in_at, std::move(fresh));
    const bool reuse = pane_->doc->ed.path.empty() && !pane_->doc->ed.modified() && pane_->doc->ed.buf.size() == 0 && !pane_->doc->read_only;
    size_t at = pane_->tab + 1;
    if (reuse) {
        stop_lsp();
        forget_doc(pane_->doc);  // (the empty file it takes the place of: nothing may still point at it)
        at = pane_->tab;
        pane_->docs[pane_->tab] = std::move(fresh);
        pane_->doc = pane_->docs[at].get();
        pane_->tab = at;
        pane_->scroll_x = pane_->scroll_y = pane_->target_x = pane_->target_y = 0;
        pane_->cache_rev = ~0ull;
    } else {
        pane_->docs.insert(pane_->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(fresh));
    }
    tab_show(at);
    pick_theme();
    dirty_ = true;
    return true;
}

// "Open TensorBoard's logs…": a folder asked for (the project's runs/ or
// logs/ offered, where it has one).
void App::tensorboard_pick() {
    std::string root = build_root();
    while (root.size() > 1 && root.back() == '/') root.pop_back();
    std::string typed = root + "/";
    for (const char* d : {"runs", "logs", "lightning_logs", "tb_logs"})
        if (fs_kind(root + "/" + d) == 2) {
            typed = root + "/" + d + "/";
            break;
        }
    find_choose(kFindFolder, "TensorBoard's logs in", typed, [this](const std::string& chose) {
        if (!chose.empty()) tensorboard_open(chose);
    });
}

// The events files under the folder (its runs: the folders they are in),
// read on a thread, their scalars written as a CSV in blit's cache and
// opened as a table. Opened again, read again (a run still going: its
// steps so far).
void App::tensorboard_open(const std::string& chosen) {
    std::string dir = chosen;
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    notify("Reading TensorBoard's logs in " + dir + "\xE2\x80\xA6");
    ++copies_;  // (busy until it is opened: remote_busy())
    copy_thread([this, dir](std::stop_token stop) {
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
        const std::string out = cache_dir() + "/tensorboard/" + (name.empty() ? std::string("logs") : name) + ".csv";
        bool wrote = false;
        if (!runs.empty()) {
            csv = tf_table_csv(runs);
            wrote = fs_mkdirs(parent_of(out), &err) && fs_write(out, csv, &err);
        }
        std::lock_guard lock(later_mu_);
        later_.push_back([this, dir, out, files, runs = runs.size(), wrote, why, err] {
            --copies_;
            if (!files) return notify("No TensorBoard events files in " + dir, 1);
            if (!runs) return notify("No scalars in TensorBoard's logs in " + dir + (why.empty() ? std::string() : " (" + why + ")"), 1);
            if (!wrote) return notify("Cannot write the table: " + err, 2);
            for (const std::unique_ptr<Pane>& p : panes_)  // (opened before: read again, in its place)
                for (size_t i = 0; i < p->docs.size(); ++i)
                    if (p->docs[i]->table && p->docs[i]->ed.path == out) return (void)table_open(out, p.get(), i);
            table_open(out);
            notify(std::to_string(runs) + (runs == 1 ? " run" : " runs") + " read: p plots a column, a Ctrl+V block several");
        });
        post_wake(Wake::kRemote);
    });
}

// Rows from elsewhere (a notebook kernel's DataFrame: kerneltable.hpp) as a
// table in a tab of its own, named `name`.
bool App::table_open_source(const std::string& name, std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)> make, std::function<void(const std::string&)> enter, u64 in_doc) {
    if (!tables_) tables_ = std::make_shared<Tables>(*this);
    if (Doc* there = in_doc ? find_doc(in_doc) : nullptr; there && there->table) {  // (that tab's rows, again)
        there->title = name;
        there->table = tables_->tabs.open_source(name, there->id, std::move(make), std::move(enter));
        dirty_ = true;
        return true;
    }
    auto fresh = std::make_shared<Doc>();
    fresh->read_only = true;
    fresh->title = name;
    fresh->id = next_doc_id_++;
    fresh->table = tables_->tabs.open_source(name, fresh->id, std::move(make), std::move(enter));
    const size_t at = pane_->tab + 1;
    pane_->docs.insert(pane_->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(fresh));
    tab_show(at);
    pick_theme();
    dirty_ = true;
    return true;
}

// A query buffer's statement (appsql.cpp) asked of its database: in the
// database's table tab, wherever it is; made under the split with the
// keyboard if it is not open. The keyboard stays where it is.
void App::table_query(const std::string& db, const std::string& sql) {
    if (!tables_) tables_ = std::make_shared<Tables>(*this);
    Pane* const editing = pane_;
    Doc* tab = nullptr;
    Pane* where = nullptr;
    size_t at = 0;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size() && !tab; ++i)
            if (p->docs[i]->table && p->docs[i]->ed.path == db) tab = p->docs[i].get(), where = p.get(), at = i;
    if (!tab) {
        Pane* into = split_pane(editing, kEdgeBottom);
        if (!into) into = editing;
        pane_ = into;
        tab = add_doc(pane_->tab + 1);
        tab->ed.path = db;
        tab->read_only = true;
        tab->table = tables_->tabs.open(db, tab->id);
        where = pane_;
        for (size_t i = 0; i < pane_->docs.size(); ++i)
            if (pane_->docs[i].get() == tab) at = i;
        pick_theme();
    }
    pane_ = where;
    tab_show(at);
    pane_ = editing;
    focus_pane(editing);
    tables_->tabs.query(*tab->table, sql);
    dirty_ = true;
}

// Rows made here (a JSON array's: appjson.cpp) in a table tab of their own, beside the one in front.
void App::table_show_source(const std::string& title, std::unique_ptr<TableSource> src) {
    if (!tables_) tables_ = std::make_shared<Tables>(*this);
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = true;
    d->table = tables_->tabs.open_source(title, std::move(src), d->id);
    tab_show(pane_->tab + 1);
    pick_theme();
    dirty_ = true;
}

void App::table_cell_inks(u64 doc, const std::vector<std::array<u64, 3>>& inks) {
    Doc* d = find_doc(doc);
    if (!d || !d->table || !tables_) return;
    std::vector<TableTabs::CellInk> list;
    list.reserve(inks.size());
    for (const auto& [row, col, ink] : inks) list.push_back({row, static_cast<u32>(col), static_cast<u32>(ink)});
    tables_->tabs.cell_inks(*d->table, list);
}

// The table in front as its text, or the CSV or TSV file in front as a table.
void App::table_toggle() {
    Doc& d = *pane_->doc;
    if (d.ed.path.empty() || !TableTabs::is_table_path(d.ed.path)) return notify("Not a CSV or TSV file");
    const std::string path = d.ed.path;
    const bool to_text = d.table != nullptr;
    // One open already, as the other: brought to the front.
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->ed.path == path && (p->docs[i]->table != nullptr) != to_text) {
                focus_pane(p.get());
                tab_show(i);
                return;
            }
    if (!to_text) {
        table_open(path);
        return;
    }
    text_open_ = true;  // (open_path: this once, the file's text, though its table is open)
    open_path(path.c_str());
    text_open_ = false;
}

void App::table_sync() {
    if (tables_) tables_->tabs.sync(table_views(false));
}

void App::table_layout(FrameDesc& fd) {
    if (!tables_) return;
    std::vector<TableTabs::Placed> on_show;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->table) on_show.push_back({pane->doc->table.get(), pane->x0, pane->text_y, pane->x1 - pane->x0, pane->y1 - pane->text_y});
    tables_->tabs.layout(on_show, fd);
}

bool App::table_hit(int px, int py, Pane** pane) {
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->table || !TableTabs::hit(*p->doc->table, px, py)) continue;
        *pane = p.get();
        return true;
    }
    return false;
}

bool App::table_key(const SDL_KeyboardEvent& k) {
    if (!pane_->doc->table || find_open_ || panel_has_keyboard()) return false;
    if (tables_->tabs.key(*pane_->doc->table, k) == TableTabs::Key::kNotMine) return false;
    term_drop_text_ = true;
    dirty_ = true;
    return true;
}

bool App::table_wheel(const SDL_MouseWheelEvent& w) {
    Pane* pane = nullptr;
    const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
    if (!table_hit(static_cast<int>(mx), static_cast<int>(my), &pane)) return false;
    tables_->tabs.wheel(*pane->doc->table, w, SDL_GetModState(), my);
    dirty_ = true;
    return true;
}

// A click gives the tab the keyboard, and the tab the click.
bool App::table_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    const float px = b.x * density_, py = b.y * density_;
    if (!table_hit(static_cast<int>(px), static_cast<int>(py), &pane)) return false;
    focus_pane(pane);
    dirty_ = true;
    tables_->tabs.mouse_down(*pane->doc->table, b, px, py);
    return true;
}

// Over a plot: what is under the pointer, read out.
bool App::table_mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!tables_ || dragging_ || dragging_thumb_) return false;
    Pane* pane = nullptr;
    const float px = m.x * density_, py = m.y * density_;
    if (!table_hit(static_cast<int>(px), static_cast<int>(py), &pane)) return false;
    tables_->tabs.mouse_motion(*pane->doc->table, px, py);
    return false;  // (the pointer's shape and the rest still follow it)
}

bool App::tables_busy() const { return tables_ && tables_->tabs.busy(table_views(false)); }

// (The tests: the first table tab in front, else the first behind.)
std::string App::table_dump(std::string_view what) {
    std::vector<TableView*> front = table_views(true);
    if (front.empty()) front = table_views(false);  // (one behind another tab: what Enter opened came to the front)
    if (!tables_ || front.empty()) return "no table tab";
    return what.empty() ? tables_->tabs.dump(*front.front()) : tables_->tabs.dump_more(front.front(), what);
}

// Waits until the tables are read and their workers done (20 s at most).
void App::table_wait() {
    settle_until([&] { return !tables_busy(); }, 20'000);
    frame();
}

// ---------------------------------------------------------------- compared

struct App::CompareUi {
    struct Done {
        u64 doc = 0;
        std::string host, prefix, dir, self;     // where the database is, and its own workload's folder
        std::shared_ptr<const ComputeModel> m;
        bool listed = false;                      // (else compared)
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
        std::string l;
        for (size_t k = at; k < nl; ++k) {
            if (text[k] == '\x1b') {
                while (k < nl && !std::isalpha(static_cast<unsigned char>(text[k]))) ++k;
                continue;
            }
            if (text[k] != '\r') l += text[k];
        }
        at = nl + 1;
        const size_t a = l.find_first_not_of(" \t");
        if (a == std::string::npos) continue;
        l = l.substr(a);
        last = l;
        if (l.starts_with("ERROR ")) out += (out.empty() ? "" : "; ") + l.substr(6);
    }
    return out.empty() ? last : out;
}

std::string base_of(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// A workload folder's name: its parent's (".../saxpy-2026-12-01-142233/workload").
std::string workload_name(const std::string& folder) {
    const std::string parent = folder.substr(0, folder.rfind('/'));
    return base_of(parent);
}

}  // namespace

void App::compute_compare(u64 doc, const std::string& full, std::shared_ptr<const ComputeModel> m) {
    if (!m) return;
    if (!compare_) compare_ = std::make_shared<CompareUi>();
    std::string host, path = full;
    if (is_remote(full)) split_remote(full, &host, &path);
    CompareUi::Done d;
    d.doc = doc, d.host = host, d.prefix = host.empty() ? std::string() : remote_prefix(host), d.m = m, d.listed = true;
    d.dir = path.substr(0, path.rfind('/'));
    d.self = d.dir + "/" + m->workload + "/workload";
    // The workload folders beside it (as the GPU counters kind keeps them), each with its GPU's arch.
    EngineSpec spec;
    spec.host = host;
    spec.argv = {"/bin/sh", "-c",
                 "for d in \"$1\"/*/workload; do [ -f \"$d/sysinfo.csv\" ] || continue; "
                 "a=$(awk -F, 'NR==1 {for (i = 1; i <= NF; i++) {f = $i; gsub(/\"/, \"\", f); if (f == \"gpu_arch\") c = i}} NR==2 && c {v = $c; gsub(/\"/, \"\", v); print v}' \"$d/sysinfo.csv\" 2>/dev/null); "
                 "echo \"$d|$a\"; done; true",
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
                for (const std::string& l : *lines)
                    if (const size_t bar = l.rfind('|'); bar != std::string::npos) d.folders.push_back({l.substr(0, bar), l.substr(bar + 1)});
            }
            {
                std::lock_guard lock(keep->mu);
                keep->done.push_back(std::move(d));
            }
            post_wake(Wake::kCompare);
        }));
}

bool App::compare_idle() const {
    if (!compare_) return true;
    std::lock_guard lock(compare_->mu);
    if (!compare_->done.empty()) return false;
    return std::ranges::none_of(compare_->runs, [](const std::shared_ptr<Engine>& e) { return e->running(); });
}

void App::compute_compare_done() {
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
                notify(d.why, 2);
                continue;
            }
            table_open(d.prefix + d.db);
            continue;
        }
        const ComputeModel& m = *d.m;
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
            notify("No workload to compare " + m.workload + " with: none other in its database, and no workload folder beside it in " + d.dir + (d.host.empty() ? "" : " on " + d.host), 1);
            continue;
        }
        auto ctx = std::make_shared<CompareUi::Done>(std::move(d));
        find_choose_item("Compare " + m.workload + " with", std::move(items), [this, ctx, choices, self_there](int i) {
            if (i < 0 || static_cast<size_t>(i) >= choices.size()) return;
            const Choice& c = choices[static_cast<size_t>(i)];
            Doc* doc = find_doc(ctx->doc);
            if (c.row != -2) {
                if (doc && doc->table && tables_) tables_->tabs.compute_reload(*doc->table, ctx->m->shown_row, c.row);
                return;
            }
            if (!self_there)
                return notify("This database's own workload folder is not beside it (" + ctx->self + "), and rocprof-compute compares workload folders", 1);
            // rocprof-compute's analyze -p BASE -p THIS, there, into a database beside them.
            std::string name = ctx->m->workload + "-vs-" + workload_name(c.folder);
            for (char& ch : name)
                if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '_' && ch != '-') ch = '_';
            std::vector<std::string> argv{"/bin/sh", "-c", rocm_tool_shell(true), "sh"};
            const auto engines = script_gpu_engines(ctx->host.empty() ? "here" : ctx->host);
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
            notify("Comparing " + ctx->m->workload + " with " + workload_name(c.folder) + ": rocprof-compute on " + machine_name(ctx->host) + "\xE2\x80\xA6");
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
                        r.why = "rocprof-compute could not compare them" + (r.host.empty() ? std::string() : " on " + r.host) + (why.empty() ? "" : ": " + why);
                    }
                    {
                        std::lock_guard lock(keep->mu);
                        keep->done.push_back(std::move(r));
                    }
                    post_wake(Wake::kCompare);
                }));
        });
        find_ask_footer(self_there || d.folders.empty() ? std::string() : "This database's own workload folder is not beside it");
    }
    dirty_ = true;
}

}  // namespace blit
