// Verilog and SystemVerilog projects in the app (filelist.hpp): a file
// list's own problems (a file or folder it names that is not there, a list
// that includes itself) in the Problems tab under the list's name, found
// as it is opened and each time it is saved.
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include <SDL3/SDL.h>

#include "accepted.hpp"
#include "appaccepted.hpp"
#include "apphdl.hpp"
#include "jobqueue.hpp"
#include "appsv.hpp"
#include "apppins.hpp"
#include "apppio.hpp"
#include "builds.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "flash.hpp"
#include "buildscan.hpp"
#include "constraints.hpp"
#include "filelist.hpp"
#include "hdlgen.hpp"
#include "hdlindex.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "lsp.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "wake.hpp"
#include "wavetabs.hpp"

namespace blit {

// A row of the design hierarchy as shown.
struct HdlHierRow {
    u32 depth = 0;
    std::string name, module;  // u_cnt, counter (a generate block: g[0], "")
    std::string path;          // top.u_cnt, as slang-server names it
    HdlPlace at;
    bool open = false;
    bool leaf = false;         // known to have nothing under it
    bool tried = false;        // (a top: its level asked for as the box opened)
    // Its parameters' values (the instance's where it sets them, else its
    // module's defaults), by name, and as shown: #(.W(16), N=4).
    std::map<std::string, std::string> values;
    std::string params;
};

struct HdlFeature::HdlUi {
    std::map<std::string, u64> list_ids;  // each list's problems' heading, by its path
    // A folder's file list, as last read, and each list's change time then:
    // the working folder's, and each folder's added beside it in the session.
    struct ListRead {
        std::string root, list, want;
        std::vector<std::pair<std::string, i64>> stamps;
        std::shared_ptr<const FileList> fl;
        i64 root_stamp = -1;
    };
    ListRead open;
    std::map<std::string, ListRead> beside;
    // The hierarchy index, of the sources `index_files`; and what each
    // source declares, as of its change time (an open one's: its tab's
    // revision), kept while it is unchanged, so that a save reads the one
    // file again. A large design's is put together again on a worker, the
    // index before it served meanwhile.
    struct Part {
        i64 stamp = 0;
        u64 rev = 0;
        bool open = false;
        std::shared_ptr<const HdlFileIndex> part;
    };
    std::shared_ptr<const HdlIndex> index;
    std::vector<std::string> index_files;
    std::map<std::string, Part> parts;
    bool index_busy = false;  // (main thread) a worker making it
    std::map<std::string, Part> index_new;           // (under mu: the worker's, as it left them)
    std::shared_ptr<const HdlIndex> index_new_ix;    // (under mu)
    std::vector<std::string> index_new_files;        // (under mu)
    std::vector<std::function<void()>> index_then;   // (main thread) what waits for the first (hdl_wait_far)
    // "Show the design hierarchy": its rows as shown, each instance's level
    // made when it is opened (from slang-server's elaborated scopes where it
    // runs for the file, else from the index).
    using Row = HdlHierRow;
    std::vector<Row> rows;
    std::shared_ptr<const HdlIndex> rows_ix;
    bool slang = false;   // its levels slang-server's
    int asking = -1;      // the row whose level slang-server is asked for
    // Another machine's design (its working folder ssh://host/...): the file
    // list and the sources read there on a worker, their texts kept; what
    // waited for them run once they have come.
    struct Far {
        std::string root;  // the folder it is of
        std::string list;  // its list (ssh://host/...), "" none
        std::shared_ptr<const FileList> fl;  // its paths as this machine names them (ssh://host/...)
        std::shared_ptr<const HdlIndex> index;
        std::shared_ptr<const std::map<std::string, std::string>> texts;  // each source's text, by path (and each original's, where it was made from others)
        std::shared_ptr<const HdlOrigins> from;  // where it came from, for one that other sources made (hdlgen.hpp)
        std::vector<std::pair<std::string, i64>> stamps;  // (each source's time there)
        std::string why;   // why it could not be read
        u64 at_ns = 0;     // when it was last read
    };
    std::mutex mu;
    Far far;                // (under mu: as the worker last left it)
    bool far_busy = false;  // (main thread) a worker reading it
    std::vector<std::function<void()>> far_then;
    // The two made on the job queue, each on a lane of its own. (A job
    // holds the HdlUi, and may be the last to: then the lanes close on its
    // thread, which does not wait for itself.)
    JobLane index_lane{"hdl:index"}, far_lane{"hdl:far"};
};

namespace {

constexpr const char* kReadingDesign = "Reading the design\xE2\x80\xA6";

i64 stamp_of(const std::string& path, u64* size = nullptr) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path.c_str(), &info)) return 0;
    if (size) *size = info.size;
    return static_cast<i64>(info.modify_time);
}

FileListIo local_io() {
    FileListIo io;
    io.read = [](const std::string& p, std::string* t) { return fs_read(p, t); };
    io.exists = [](const std::string& p, bool dir) { return fs_kind(p) == (dir ? 2 : 1); };
    io.env = [](const std::string& n) {
        const char* v = SDL_getenv(n.c_str());
        return std::string(v ? v : "");
    };
    return io;
}

}  // namespace

bool is_file_list_path(std::string_view path) { return path.ends_with(".f") || path.ends_with("/verible.filelist") || path == "verible.filelist"; }

// An accepted findings' file opened or saved (accepted.hpp).
void HdlFeature::accepted_changed(const std::string& path) {
    const std::string full = full_path(path);
    if (is_remote(full)) return;
    std::string root;
    if (accepted_file(full)) root = full.substr(0, full.rfind("/.blit/"));
    for (const std::string& one : accepted_looks().roots())  // (a person's own: of the project it is for)
        if (root.empty() && accepted_mine(one) == full) root = one;
    if (root.empty()) return;
    accepted_looks().changed(root);
    if (full.ends_with("/.blit/cdc-waivers.txt") && !cdc_) cdc_look(true, {});
    accepted_tell(panels_);
}

void HdlFeature::hdl_list_check(const std::string& path) {
    if (path.ends_with(".sv") || path.ends_with(".v") || vhdl_source_name(path)) return hdl_source_check(path);  // (a source: apphdlcheck.cpp)
    if (path.ends_with(".pio")) return board_.pio_check(path);  // (an RP2040's PIO program: pioasm's check, apppio.cpp)
    if (constraint_file(path)) return board_.pins_saved(path);  // (constraints: the pins' checks, apppins.cpp)
    if (path.ends_with(".vlt")) return hdl_waivers_saved(path);  // (Verilator's waivers: apphdlcheck.cpp)
    if (accepted_file(path) || path.ends_with("/mine.txt")) return accepted_changed(path);  // (what the project accepts: every checker's problems told again)
    if (!is_file_list_path(path)) return;
    if (!hdl_) hdl_ = std::make_shared<HdlUi>();
    const std::string full = full_path(path);
    if (is_remote(full)) {  // (another machine's: read there with its design, if it is that design's list)
        hdl_far(full.substr(0, full.rfind('/')), [this, full] {
            std::shared_ptr<const FileList> fl;
            {
                std::lock_guard l(hdl_->mu);
                if (hdl_->far.list == full) fl = hdl_->far.fl;
            }
            if (fl) hdl_list_problems(full, *fl);
        }, true);
        return;
    }
    if (!file_stamp(full)) return file_gone(full);  // (a new one, not saved yet: nothing to say of it)
    hdl_list_problems(full, filelist_read(full, local_io()));
}

// A file moved or deleted by another program: a file list's problems go
// with it (they were of a file that is not there now).
void HdlFeature::file_gone(const std::string& path) {
    if (!hdl_) return;
    const auto it = hdl_->list_ids.find(full_path(path));
    if (it == hdl_->list_ids.end()) return;
    build_.forget_problems(it->second);
    hdl_->list_ids.erase(it);
}

// A list's problems in the Problems tab, under its name (those it had gone).
void HdlFeature::hdl_list_problems(const std::string& full, const FileList& fl) {
    u64& id = hdl_->list_ids[full];
    if (!id) id = layout_.new_id();
    std::vector<BuildProblem> found;
    for (const FileListProblem& p : fl.problems) {
        BuildProblem b;
        b.path = p.list;
        b.line = std::max<u32>(p.line, 1);
        b.col = p.col;
        b.severity = p.warning ? 2 : 1;
        b.message = p.message;
        found.push_back(std::move(b));
    }
    build_.forget_problems(id);  // (what it said before goes)
    const size_t slash = full.rfind('/');
    build_.build_crashes(id, "File list " + full.substr(slash == std::string::npos ? 0 : slash + 1), std::move(found));
}

// The working folder's file list: the one blit.opt.hdl.filelist names (a
// path, or a name in the working folder), else the likely one there
// (filelist_candidates: files.f, rtl.f, ...); read again when it or a list
// it includes has changed; null when there is none. Another machine's is
// read on a worker (hdl_far): null until it has come. `folder`: a folder
// added beside the working folder in the session, found the same way in
// it ("" or the working folder's own: the working folder's; another
// machine's added folder: none).
std::shared_ptr<const FileList> HdlFeature::hdl_project_list(std::string* path, const std::string& folder) {
    const std::string* open = workspace_.open_folder();
    const bool added = !folder.empty() && (!open || folder != *open);
    const std::string* root = added ? &folder : open;
    if (!root) return nullptr;
    if (!hdl_) hdl_ = std::make_shared<HdlUi>();
    HdlUi& u = *hdl_;
    if (is_remote(*root)) {
        if (added) return nullptr;
        hdl_far(*root);
        std::lock_guard l(u.mu);
        if (u.far.root != *root) return nullptr;
        if (path) *path = u.far.list;
        return u.far.fl;
    }
    // (a simulation configuration's lists, the active one's, where the project has them: .blit/sim.json)
    if (std::shared_ptr<const FileList> sim = hdl_tools_.sim_project_list(*root, path)) return sim;
    HdlUi::ListRead& h = added ? u.beside[folder] : u.open;
    const i64 rs = file_stamp(*root);
    bool fresh = h.root == *root && h.root_stamp == rs && h.want == workspace_.config().hdl_filelist;
    for (const auto& [p, st] : h.stamps) fresh = fresh && file_stamp(p) == st;
    if (!fresh) {
        h.root = *root, h.root_stamp = rs, h.want = workspace_.config().hdl_filelist, h.list.clear(), h.fl = nullptr, h.stamps.clear();
        std::string found;
        if (!h.want.empty()) {  // (the one named: a path, ~/..., or a name in the working folder)
            std::string want = from_tilde(h.want);
            if (want[0] != '/') want = *root + "/" + want;
            if (fs_kind(want) == 1) found = want;
            else status_.notify("blit.opt.hdl.filelist names " + h.want + ", which is not there", 1);
        }
        if (found.empty()) {
            std::vector<std::string> names;
            for (const FsEntry& e : fs_list(*root))
                if (!e.dir) names.push_back(e.name);
            const std::vector<std::string> lists = filelist_candidates(names, {});
            if (!lists.empty()) found = *root + "/" + lists[0];
        }
        if (!found.empty()) {
            h.list = found;
            auto fl = std::make_shared<FileList>(filelist_read(h.list, local_io()));
            for (const std::string& l : fl->lists) h.stamps.push_back({l, file_stamp(l)});
            h.fl = std::move(fl);
        }
    }
    if (path) *path = h.list;
    return h.fl;
}

// Another machine's design (`root`, ssh://host/...): its list and sources
// read there on a worker, again when it was last read more than a second
// ago; the texts of its files open here taken as they are in their tabs.
// `then` runs once it has come (now, if it is fresh). False while it is
// still to come.
bool HdlFeature::hdl_far(const std::string& root, std::function<void()> then, bool again) {
    if (!hdl_) hdl_ = std::make_shared<HdlUi>();
    HdlUi& h = *hdl_;
    bool have = false;
    u64 at = 0;
    {
        std::lock_guard l(h.mu);
        have = h.far.root == root && (h.far.index || !h.far.why.empty());
        at = h.far.at_ns;
    }
    if (have && then && !h.far_busy && !again) then();
    else if (then) h.far_then.push_back(std::move(then));
    if (h.far_busy || (have && !again && SDL_GetTicksNS() - at < 1'000'000'000)) return have;
    // (the texts of its sources open here: as they are in their tabs)
    std::map<std::string, std::string> open;
    for (Doc* d : docs_.open_docs())
        if (!d->loading && d->ed.path.starts_with(root) && hdl_source_name(d->ed.path)) open[d->ed.path] = d->ed.buf.text(0, d->ed.buf.size());
    std::string want = workspace_.config().hdl_filelist;
    std::string front;
    if (docs_.front_doc() && is_remote(docs_.front_doc()->ed.path)) front = docs_.front_doc()->ed.path;
    HdlUi::Far had;
    {
        std::lock_guard l(h.mu);
        if (h.far.root == root) had = h.far;
    }
    h.far_busy = true;
    std::shared_ptr<HdlUi> keep = hdl_;
    h.far_lane.post([keep, root, want, front, open = std::move(open), had = std::move(had)](const CancelToken& tok) mutable {
        const std::stop_token stop = tok.stop();
        HdlUi::Far f;
        f.root = root;
        f.at_ns = SDL_GetTicksNS();
        std::string host, there_root;
        split_remote(root, &host, &there_root);
        const std::string prefix = remote_prefix(host);
        std::string there;
        std::shared_ptr<Remote> r;
        for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(root, &there, 200);
        if (!r) {
            f.why = remote_error(root);
        } else {
            FileListIo io;
            // (the sources it was made from, in a project of a language that writes Verilog)
            HdlGenFiles gen;
            std::vector<const HdlFrontend*> langs;
            {
                std::vector<RemoteEntry> entries;
                std::vector<std::string> names;
                if (r->list(there, &entries))
                    for (const RemoteEntry& e : entries)
                        if (!e.dir) names.push_back(e.name);
                langs = hdl_frontends_in(names, [&](const std::string& n) {
                    std::string t;
                    r->read(there + "/" + n, 1u << 20, &t);
                    return t;
                });
                if (!langs.empty())
                    gen = hdl_gen_files(there, langs, [&](const std::string& dir) {
                        std::vector<std::pair<std::string, bool>> out;
                        std::vector<RemoteEntry> in;
                        if (!stop.stop_requested() && r->list(dir, &in))
                            for (const RemoteEntry& e : in) out.emplace_back(e.name, e.dir);
                        return out;
                    });
            }
            io.read = [&](const std::string& p, std::string* t) { return r->read(p, 16u << 20, t) == 0; };
            io.exists = [&](const std::string& p, bool dir) {
                RemoteStat st;
                return r->stat(p, &st) && st.kind == (dir ? 2 : 1);
            };
            io.env = [&](const std::string& n) { return n == "HOME" ? r->home() : std::string(); };  // (of its variables, the one known here)
            // (its list: the one named, else the likely one in the folder)
            std::string list;
            if (!want.empty()) {
                std::string w = want;
                if (w.starts_with("~/")) w = r->home() + w.substr(1);
                if (w[0] != '/') w = there + "/" + w;
                if (io.exists(w, false)) list = w;
            }
            std::vector<RemoteEntry> entries;
            if (list.empty() && r->list(there, &entries)) {
                std::vector<std::string> names;
                for (const RemoteEntry& e : entries)
                    if (!e.dir) names.push_back(e.name);
                const std::vector<std::string> lists = filelist_candidates(names, {});
                if (!lists.empty()) list = there + "/" + lists[0];
            }
            std::vector<std::string> files;  // (there)
            if (!list.empty()) {
                FileList fl = filelist_read(list, io);
                files = fl.files;
                auto mark = [&](std::vector<std::string>& v) {
                    for (std::string& x : v) x = prefix + x;
                };
                mark(fl.files), mark(fl.incdirs), mark(fl.libdirs), mark(fl.libfiles), mark(fl.lists);
                for (FileListRead& rd : fl.reads) {
                    if (rd.kind != FileListRead::kDefine) rd.what = prefix + rd.what;
                    if (!rd.list.empty()) rd.list = prefix + rd.list;
                }
                for (FileListProblem& pr : fl.problems) {
                    pr.list = prefix + pr.list;
                    if (const size_t colon = pr.message.find(": /"); colon != std::string::npos) pr.message.insert(colon + 2, prefix);  // ("no such file: ssh://host/...")
                }
                f.list = prefix + list;
                f.fl = std::make_shared<const FileList>(std::move(fl));
            } else {  // (no list: the sources beside the file in front, and in the folder's src/, rtl/, hdl/ and itself)
                std::vector<std::string> dirs;
                if (std::string fh, ft; !front.empty() && split_remote(front, &fh, &ft) && fh == host) dirs.push_back(ft.substr(0, ft.rfind('/')));
                for (const char* sub : {"", "/src", "/rtl", "/hdl"})
                    if (std::ranges::find(dirs, there + sub) == dirs.end()) dirs.push_back(there + sub);
                for (const std::string& dir : dirs) {
                    std::vector<RemoteEntry> in;
                    if (r->list(dir, &in))
                        for (const RemoteEntry& e : in)
                            if (!e.dir && hdl_source_name(e.name)) files.push_back(dir + "/" + e.name);
                }
                for (const std::string& f2 : gen.verilog) {  // (and those made elsewhere in it)
                    std::string text;
                    if (std::ranges::find(files, f2) == files.end() && r->read(f2, 16u << 20, &text) == 0 && hdl_frontend_wrote(text)) files.push_back(f2);
                }
            }
            const size_t verilog = files.size();
            files.insert(files.end(), gen.originals.begin(), gen.originals.end());
            // (each source's time there: those unchanged since the last reading kept)
            bool same = had.index && had.texts && had.stamps.size() == files.size();
            for (const std::string& x : files) {
                RemoteStat st;
                const i64 t = r->stat(x, &st) ? st.modified_ns : 0;
                f.stamps.push_back({prefix + x, t});
            }
            for (size_t i = 0; same && i < files.size(); ++i) same = had.stamps[i] == f.stamps[i];
            for (const std::string& x : files) {  // (those of them open here: as they were in their tabs)
                if (!same) break;
                const auto now = open.find(prefix + x);
                if (now == open.end()) continue;
                const auto was = had.texts->find(prefix + x);
                same = was != had.texts->end() && was->second == now->second;
            }
            if (same) {
                f.index = had.index, f.texts = had.texts, f.from = had.from;
            } else {
                auto texts = std::make_shared<std::map<std::string, std::string>>();
                std::vector<std::pair<std::string, std::string>> all;
                auto originals = std::make_shared<HdlTexts>();
                std::vector<HdlMadeFile> made;
                for (size_t i = 0; i < files.size(); ++i) {
                    const std::string& x = files[i];
                    if (stop.stop_requested()) return;
                    std::string text;
                    if (const auto it = open.find(prefix + x); it != open.end()) text = it->second;
                    else if (r->read(x, 16u << 20, &text) != 0) continue;
                    if (i >= verilog) {
                        (*originals)[prefix + x] = text;
                    } else {
                        if (!langs.empty() && hdl_frontend_wrote(text)) {
                            HdlMadeFile m{prefix + x, text, hdl_map_path(prefix + x, text), {}};
                            if (std::string mh, mt; split_remote(m.map_path, &mh, &mt)) r->read(mt, 64u << 20, &m.map);
                            made.push_back(std::move(m));
                        }
                        all.push_back({prefix + x, text});
                    }
                    (*texts)[prefix + x] = std::move(text);
                }
                f.index = std::make_shared<const HdlIndex>(hdl_index(all));
                if (!langs.empty()) f.from = std::make_shared<const HdlOrigins>(f.index, made, originals);
                f.texts = std::move(texts);
            }
        }
        {
            std::lock_guard l(keep->mu);
            keep->far = std::move(f);
        }
        post_wake(Wake::kHdl);
    }, {.priority = Priority::kNormal});
    return have;
}

// (Wake::kHdl) a design's index made again on a worker (this machine's), or
// another machine's design read: what waited for it.
void HdlFeature::hdl_far_done() {
    if (!hdl_) return;
    HdlUi& h = *hdl_;
    bool came = false;
    {  // (or this machine's design's index made again, on a worker)
        std::lock_guard l(h.mu);
        if (h.index_new_ix) {
            h.parts = std::move(h.index_new);
            h.index = std::move(h.index_new_ix);
            h.index_files = std::move(h.index_new_files);
            h.index_new_ix = nullptr;
            h.index_busy = false;
            status_.redraw();
            came = true;
        }
    }
    if (came) {
        hdl_tools_.wave_names_again();  // (a state machine new in it: its waves' states named)
        if (!h.index_then.empty()) status_.unnotify(kReadingDesign);
        for (auto& f : std::exchange(h.index_then, {})) f();
    }
    if (!h.far_busy) return;
    h.far_busy = false;
    std::string why;
    {
        std::lock_guard l(h.mu);
        why = h.far.why;
    }
    if (!why.empty() && !h.far_then.empty()) status_.notify(why, 1);
    std::vector<std::function<void()>> then = std::exchange(h.far_then, {});
    if (why.empty())
        for (auto& f : then) f();
    // (Waves opened before the design was read there: their enum states named now.)
    if (why.empty()) hdl_tools_.wave_names_again();
    status_.redraw();
}

bool HdlFeature::hdl_far_busy() const { return hdl_ && hdl_->far_busy; }

// Another machine's design with where it came from, for the index it is (false: another's).
bool HdlFeature::hdl_far_view(HdlView* v) {
    if (!hdl_ || !v->ix) return false;
    std::lock_guard l(hdl_->mu);
    if (v->ix != hdl_->far.index) return false;
    if ((v->from = hdl_->far.from)) v->ix = v->from->index();
    return true;
}

// A source's text: as it is in its tab, else as another machine's design
// last read it, else from the disk here.
bool HdlFeature::hdl_text(const std::string& file, std::string* text) {
    for (Doc* d : docs_.open_docs())
        if (!d->loading && (d->ed.path == file || full_path(d->ed.path) == file)) return *text = d->ed.buf.text(0, d->ed.buf.size()), true;
    if (is_remote(file)) {
        if (!hdl_) return false;
        std::lock_guard l(hdl_->mu);
        if (!hdl_->far.texts) return false;
        const auto it = hdl_->far.texts->find(file);
        if (it == hdl_->far.texts->end()) return false;
        *text = it->second;
        return true;
    }
    return fs_read(file, text, 16u << 20);
}

std::vector<std::string> HdlFeature::hdl_far_files() {
    std::vector<std::string> out;
    if (!hdl_) return out;
    std::lock_guard l(hdl_->mu);
    if (hdl_->far.texts)
        for (const auto& [f, t] : *hdl_->far.texts)
            if (hdl_source_name(f)) out.push_back(f);  // (not the sources it was made from)
    return out;
}

bool HdlFeature::hdl_index_coming() const { return hdl_ && hdl_->index_busy; }

std::vector<std::pair<std::string, std::shared_ptr<const HdlFileIndex>>> HdlFeature::hdl_design_files() {
    std::vector<std::pair<std::string, std::shared_ptr<const HdlFileIndex>>> out;
    if (!hdl_) return out;
    const Doc* d = docs_.front_doc();
    const std::string* root = workspace_.open_folder();
    if ((root && is_remote(*root)) || (d && is_remote(d->ed.path))) {
        for (std::string& f : hdl_far_files()) out.push_back({std::move(f), nullptr});
        return out;
    }
    for (const std::string& f : hdl_->index_files)
        if (const auto p = hdl_->parts.find(f); p != hdl_->parts.end() && p->second.part) out.push_back({f, p->second.part});
    return out;
}

// What waits for the design to be read: true (and `then` kept for when it
// has been, which is said) when the design in front is another machine's and
// is still to come, or is a large one here whose first index is being made.
bool HdlFeature::hdl_wait_far(std::function<void()> then) {
    const std::string* root = workspace_.open_folder();
    std::string r = root && is_remote(*root) ? *root : std::string();
    if (r.empty() && docs_.front_doc() && is_remote(docs_.front_doc()->ed.path)) r = docs_.front_doc()->ed.path.substr(0, docs_.front_doc()->ed.path.rfind('/'));
    if (r.empty()) {
        if (hdl_index_now() || !hdl_->index_busy) return false;
        hdl_->index_then.push_back(std::move(then));
        status_.notify(kReadingDesign);
        return true;
    }
    if (hdl_far(r)) return false;
    hdl_far(r, std::move(then));
    std::string host, there;
    split_remote(r, &host, &there);
    status_.notify("Reading the design on " + host + "\xE2\x80\xA6");
    return true;
}

// A server's command with what the project's file list says, where the
// server takes it: verible (--file_list_path, its own kind of list, which
// has no -f: written flat into blit's cache, sources, +incdir+ and
// +define+). (slang-server: milestone 10.)
void HdlFeature::hdl_server_args(LspServer* s, const std::string& folder) {
    if (s->name == "vhdl_ls") {
        // (Its libraries: where the project has no vhdl_ls.toml, a file of
        // blit's that puts every .vhd and .vhdl under the folder in one
        // library; the project's own, read after it, wins where it says.
        // Not named work, which in VHDL is whichever library a file is in,
        // and which a recent vhdl_ls (0.80, 0.88) refuses the whole file for; defaultlib is
        // the name it suggests, and older ones take any.
        // Xilinx's UNISIM, where Vivado's sources of it are here, as a
        // library of a third party's: no warnings in it.)
        const std::string* root = folder.empty() ? workspace_.open_folder() : &folder;
        if (!root || is_remote(*root)) return;
        std::string text = "# written by blit for " + *root + "\n[libraries]\ndefaultlib.files = [\n  " + toml_quote(*root + "/**/*.vhd") + ",\n  " + toml_quote(*root + "/**/*.vhdl") + ",\n]\n";
        static const std::string unisim = [] {  // (Vivado's, once: data/vhdl/src/unisims beside its bin)
            const std::string v = vivado_installed("");
            if (v.size() < 10) return std::string();
            const std::string d = v.substr(0, v.size() - 10) + "data/vhdl/src/unisims";
            return fs_kind(d + "/unisim_VCOMP.vhd") == 1 ? d : std::string();
        }();
        if (!unisim.empty())
            text += "unisim.files = [\n  " + toml_quote(unisim + "/unisim_VCOMP.vhd") + ",\n  " + toml_quote(unisim + "/unisim_VPKG.vhd") + ",\n  " + toml_quote(unisim + "/primitive/*.vhd") + ",\n  " +
                    toml_quote(unisim + "/retarget/*.vhd") + ",\n]\nunisim.is_third_party = true\n";
        const std::string dir = cache_dir() + "/hdl";
        std::string err;
        if (!fs_mkdirs(dir, &err)) return;
        const std::string out = dir + "/vhdl_ls-" + std::to_string(std::hash<std::string>{}(*root)) + ".toml";
        std::string had;
        if ((!fs_read(out, &had) || had != text) && !fs_write(out, text, &err)) status_.notify("Cannot write " + out + ": " + err, 1);
        s->env.push_back("VHDL_LS_CONFIG=" + out);
        // (It looks for the project's own file all the same, and warns of a
        // pattern no file has: a project of .vhd files alone has no .vhdl.)
        for (const std::string& m : {std::string("Library mapping is unknown due to missing vhdl_ls.toml"), std::string("Without library mapping semantic analysis might be incorrect"),
                                     "Pattern '" + *root + "/**/*.vhd' did not match", "Pattern '" + *root + "/**/*.vhdl' did not match"})
            s->not_said.push_back(m);
        return;
    }
    if ((s->name != "verible" && s->name != "slang-server") || s->command.empty()) return;
    for (const std::string& w : s->command)
        if (w.starts_with("--file_list_path")) return;  // (set by its settings)
    std::string list;
    const std::shared_ptr<const FileList> fl = hdl_project_list(&list, folder);  // (the folder's own: a folder added beside the first has its own list)
    if (!fl || is_remote(list)) return;  // (another machine's list: its servers there find their own)
    if (s->name == "slang-server") {  // (the list flat, as a .f slang reads, given with slang.setBuildFile once it is up)
        std::string text;
        for (const std::string& d : fl->incdirs) text += "+incdir+" + d + "\n";
        for (const std::string& d : fl->defines) text += "+define+" + d + "\n";
        for (const std::string& f : fl->files) text += f + "\n";
        const std::string dir = cache_dir() + "/hdl";
        std::string err;
        if (!fs_mkdirs(dir, &err)) return;
        const std::string out = dir + "/slang-" + std::to_string(std::hash<std::string>{}(list)) + ".f";
        std::string had;
        if ((!fs_read(out, &had) || had != text) && !fs_write(out, text, &err)) status_.notify("Cannot write " + out + ": " + err, 1);
        std::string cmd = R"({"command":"slang.setBuildFile","arguments":[)";
        json::quote(cmd, out);
        s->start_commands.push_back(cmd + "]}");
        return;
    }
    if (list.ends_with("/verible.filelist")) return;  // (verible reads that one itself)
    std::string text = "# written by blit from " + list + "\n";
    for (const std::string& d : fl->incdirs) text += "+incdir+" + d + "\n";
    for (const std::string& d : fl->defines) text += "+define+" + d + "\n";
    for (const std::string& f : fl->files) text += f + "\n";
    const std::string dir = cache_dir() + "/hdl";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return;
    const std::string out = dir + "/verible-" + std::to_string(std::hash<std::string>{}(list)) + ".filelist";
    std::string had;
    if ((!fs_read(out, &had) || had != text) && !fs_write(out, text, &err)) status_.notify("Cannot write " + out + ": " + err, 1);
    s->command.push_back("--file_list_path=" + out);
}

// The design's sources' hierarchy, made again when one of them changed.
std::shared_ptr<const HdlIndex> HdlFeature::hdl_index_now() {
    if (!hdl_) hdl_ = std::make_shared<HdlUi>();
    HdlUi& h = *hdl_;
    {  // (another machine's design: as last read there, read again on a worker if it is not fresh)
        const std::string* root = workspace_.open_folder();
        std::string r = root && is_remote(*root) ? *root : std::string();
        if (r.empty() && docs_.front_doc() && is_remote(docs_.front_doc()->ed.path)) r = docs_.front_doc()->ed.path.substr(0, docs_.front_doc()->ed.path.rfind('/'));
        if (!r.empty()) {
            hdl_far(r);
            std::lock_guard l(h.mu);
            return h.far.root == r ? h.far.index : nullptr;
        }
    }
    std::vector<std::string> files;
    if (const std::shared_ptr<const FileList> fl = hdl_project_list(); fl && !fl->files.empty()) {
        files = fl->files;
    } else {
        // (No list: the sources beside the file in front, and those in the
        // folder's usual places for them, so that the Pins and Timing views
        // find the design with its .xdc or a report in front, as the
        // FPGA template lays it out: src/, rtl/, hdl/.)
        const std::string here = docs_.front_doc() ? full_path(docs_.front_doc()->ed.path) : std::string();
        std::vector<std::string> dirs;
        if (!here.empty() && !is_remote(here)) dirs.push_back(here.substr(0, here.rfind('/')));
        if (const std::string* root = workspace_.open_folder(); root && !is_remote(*root))
            for (const char* sub : {"", "/src", "/rtl", "/hdl"})
                if (std::ranges::find(dirs, *root + sub) == dirs.end()) dirs.push_back(*root + sub);
        for (const std::string& dir : dirs)
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && hdl_source_name(e.name)) files.push_back(dir + "/" + e.name);
        for (std::string& f : hdl_generated())  // (what a language that writes Verilog made, wherever it put it)
            if (std::ranges::find(files, f) == files.end()) files.push_back(std::move(f));
    }
    if (files.empty()) return nullptr;
    if (h.index_busy) return h.index;  // (being made again: the one before it meanwhile)
    // (Another design than the one indexed, or that and much more, as when the
    // folder of a file opened by itself is: its first index is still to be made.)
    if (h.index && static_cast<size_t>(std::ranges::count_if(files, [&](const std::string& f) { return h.parts.contains(f); })) * 2 < files.size()) h.index = nullptr;
    // Each source as it is now: an open one's text as it is in its tab
    // (what is not saved yet too), by its revision; the others' by their
    // change time.
    std::map<std::string, const Doc*> open;
    for (Doc* d : docs_.open_docs())
        if (!d->loading && !d->ed.path.empty()) open.try_emplace(d->ed.path, d);
    struct Again {  // (one to read again: its text, if it is open here; else the file's, read where the index is made)
        std::string file, text;
        bool open = false;
    };
    std::vector<Again> texts;
    std::map<std::string, HdlUi::Part> now;
    u64 bytes = 0;
    const auto opens = [](const std::string& f) {
        std::FILE* const x = std::fopen(f.c_str(), "rb");
        return x && std::fclose(x) == 0;
    };
    for (const std::string& f : files) {
        HdlUi::Part p;
        u64 size = 0;
        const auto d = open.find(f);
        p.open = d != open.end();
        if (p.open) p.rev = d->second->ed.revision();
        else p.stamp = stamp_of(f, &size);
        const auto had = h.parts.find(f);
        if (had != h.parts.end() && had->second.open == p.open && had->second.rev == p.rev && had->second.stamp == p.stamp && (had->second.part || !opens(f))) {
            p.part = had->second.part;  // (none: it could not be read, and still cannot)
        } else if (!now.contains(f)) {
            Again a{f, {}, p.open};
            if (p.open) a.text = d->second->ed.buf.text(0, d->second->ed.buf.size()), size = a.text.size();
            bytes += size;
            texts.push_back(std::move(a));
        }
        now.try_emplace(f, std::move(p));
    }
    if (h.index && texts.empty() && files == h.index_files) return h.index;
    // (The parts read again, and the index from all of them.)
    auto make = [](std::map<std::string, HdlUi::Part> got, std::vector<Again> read, const std::vector<std::string>& order, std::stop_token stop) {
        for (Again& a : read) {
            if (stop.stop_requested()) return std::pair{std::move(got), std::shared_ptr<const HdlIndex>()};
            if (a.open || fs_read(a.file, &a.text, 16u << 20)) got[a.file].part = std::make_shared<const HdlFileIndex>(hdl_index_file(a.file, a.text));
            a.text = {};
        }
        std::vector<const HdlFileIndex*> all;
        for (const std::string& f : order)
            if (const auto p = got.find(f); p != got.end() && p->second.part) all.push_back(p->second.part.get());
        auto ix = std::make_shared<const HdlIndex>(hdl_index_merge(all));
        return std::pair{std::move(got), ix};
    };
    // A small change, or a small design's first index: made here. A large
    // design's: on a worker, the index before it served till it is done (the
    // first: none is, and hdl_wait_far waits for it).
    if (bytes < (1u << 20) && now.size() < 200) {
        auto [parts, ix] = make(std::move(now), std::move(texts), files, {});
        h.parts = std::move(parts);
        h.index = std::move(ix);
        h.index_files = std::move(files);
        return h.index;
    }
    h.index_busy = true;
    std::shared_ptr<HdlUi> keep = hdl_;
    h.index_lane.post([keep, make, got = std::move(now), read = std::move(texts), order = std::move(files)](const CancelToken& tok) mutable {
        auto [parts, ix] = make(std::move(got), std::move(read), order, tok.stop());
        if (tok.cancelled()) return;
        if (!ix) return;
        {
            std::lock_guard l(keep->mu);
            keep->index_new = std::move(parts);
            keep->index_new_ix = std::move(ix);
            keep->index_new_files = std::move(order);
        }
        post_wake(Wake::kHdl);
    }, {.priority = Priority::kBackground});
    return h.index;
}

namespace {

std::string hier_text(const HdlHierRow& r) {
    std::string t(2 * std::min<u32>(r.depth, 16), ' ');
    t += r.open ? "\xE2\x96\xBE " : r.leaf ? "  " : "\xE2\x96\xB8 ";  // ▾ open, ▸ not yet
    t += r.name;
    if (!r.module.empty() && r.module != r.name) t += " : " + r.module.substr(r.module.starts_with('\\') ? 1 : 0);
    if (!r.params.empty()) t += " " + r.params;
    return t;
}

// A row's parameters from the index: its instance in the module of the
// nearest row above it that is a module's (`outer`: that row), worked out
// from that row's values.
void row_params(const HdlIndex& ix, const HdlHierRow* outer, HdlHierRow* r) {
    const auto m = ix.modules.find(r->module);
    if (m == ix.modules.end() || m->second.params.empty()) return;
    const HdlInstance* in = nullptr;
    if (outer)
        if (const auto om = ix.modules.find(outer->module); om != ix.modules.end()) {
            std::string name = r->name.substr(r->name.rfind('.') == std::string::npos ? 0 : r->name.rfind('.') + 1);
            if (const size_t b = name.find('['); b != std::string::npos) name.resize(b);
            for (const HdlInstance& x : om->second.instances)
                if (x.name == name) in = &x;
        }
    const std::vector<HdlParamValue> values = hdl_param_values(m->second, in, outer ? outer->values : std::map<std::string, std::string>{});
    std::string shown;
    for (const HdlParamValue& v : values) {
        r->values[v.name] = v.value;
        shown += (shown.empty() ? "" : ", ") + (v.given ? "." + v.name + "(" + v.value + ")" : v.name + "=" + v.value);
    }
    if (!shown.empty()) r->params = "#(" + shown + ")";
}

// The level under a row, from the index: its module's instances (in their generate blocks).
std::vector<HdlHierRow> index_level(const HdlIndex& ix, const HdlHierRow& r) {
    std::vector<HdlHierRow> out;
    const auto m = ix.modules.find(r.module);
    if (m == ix.modules.end()) return out;
    for (const HdlInstance& in : m->second.instances) {
        HdlHierRow c;
        c.depth = r.depth + 1;
        c.name = (in.scope.empty() ? "" : in.scope + ".") + in.name;
        c.module = in.module;
        c.path = r.path + "." + c.name;
        c.at = in.at;
        const auto sub = ix.modules.find(in.module);
        c.leaf = sub == ix.modules.end() || sub->second.instances.empty() || in.module == r.module;
        row_params(ix, &r, &c);
        out.push_back(std::move(c));
    }
    return out;
}

// The level under a row, from slang-server's slang.getScope answer: its
// instances, and its generate blocks (an array's elements each a row, g[0]).
std::vector<HdlHierRow> slang_level(json::Value list, const HdlHierRow& r) {
    std::vector<HdlHierRow> out;
    auto place = [](json::Value loc) {
        HdlPlace at;
        at.file = Lsp::uri_path(loc["uri"].str());
        at.line = static_cast<u32>(loc["range"]["start"]["line"].integer()) + 1;
        at.col = static_cast<u32>(loc["range"]["start"]["character"].integer()) + 1;
        return at;
    };
    for (json::Value x : list) {
        const std::string kind(x["kind"].str()), name(x["instName"].str());
        auto add = [&](const std::string& shown, json::Value item, bool leaf) {
            HdlHierRow c;
            c.depth = r.depth + 1;
            c.name = shown;
            c.module = std::string(item["declName"].str());
            c.path = r.path + "." + shown;
            c.at = place(item["instLoc"]);
            c.leaf = leaf;
            out.push_back(std::move(c));
        };
        if (kind == "Instance") {
            add(name, x, !x["hasChildren"].boolean(true));
        } else if (kind == "Scope") {
            add(name, x, false);
        } else if (kind == "ScopeArray") {
            for (json::Value e : x["children"]) add(name + std::string(e["instName"].str()), e, false);
        }
    }
    return out;
}

}  // namespace

void HdlFeature::hdl_hierarchy() {
    if (hdl_wait_far([this] { hdl_hierarchy(); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_view().ix;
    if (!ix || ix->modules.empty()) return status_.notify("No Verilog or VHDL modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    HdlUi& h = *hdl_;
    h.rows.clear();
    h.rows_ix = ix;
    h.asking = -1;
    h.slang = false;
    // (slang-server, where it runs for the file in front: the levels are its
    // elaborated ones, generate loops' blocks each a row; each top's first
    // level asked for in turn)
    if (code_.lsp_has_command("slang.getScope")) h.slang = true;
    for (const std::string& t : ix->tops) {
        HdlUi::Row r;
        r.name = r.module = r.path = t;
        r.at = ix->modules.at(t).at;
        row_params(*ix, nullptr, &r);
        h.rows.push_back(r);
        if (h.slang) continue;
        std::vector<HdlUi::Row> under = index_level(*ix, r);
        h.rows.back().open = !under.empty(), h.rows.back().leaf = under.empty();  // (each top's first level shown)
        h.rows.insert(h.rows.end(), under.begin(), under.end());
    }
    status_.choose("Design hierarchy", hdl_hier_texts(), [this](int i) {
        if (!hdl_ || i < 0 || static_cast<size_t>(i) >= hdl_->rows.size()) return;
        const HdlPlace at = hdl_->rows[static_cast<size_t>(i)].at;
        if (!at.file.empty()) hdl_go(at.file, at.line, at.col);
    });
    input_.find_on_side([this](int i, bool right) { return hdl_hier_side(i, right); });
    if (h.slang) hdl_hier_tops();
}

// (slang-server's levels: the next top not yet opened, asked for; each
// answer asks for the one after it)
void HdlFeature::hdl_hier_tops() {
    if (!hdl_ || !status_.find_open()) return;
    for (size_t i = 0; i < hdl_->rows.size(); ++i)
        if (hdl_->rows[i].depth == 0 && !hdl_->rows[i].open && !hdl_->rows[i].leaf && !hdl_->rows[i].tried) {
            hdl_->rows[i].tried = true;
            hdl_hier_side(static_cast<int>(i), true);
            return;
        }
}

std::vector<std::string> HdlFeature::hdl_hier_texts() {
    std::vector<std::string> out;
    for (const HdlUi::Row& r : hdl_->rows) out.push_back(hier_text(r));
    return out;
}

// Right on a row: its level made (asked of slang-server, or read from the
// index); Left: an open one closed, else the choice to the row it is under.
bool HdlFeature::hdl_hier_side(int index, bool right) {
    if (!hdl_ || index < 0 || static_cast<size_t>(index) >= hdl_->rows.size()) return false;
    HdlUi& h = *hdl_;
    const size_t i = static_cast<size_t>(index);
    HdlUi::Row& r = h.rows[i];
    auto put = [this](size_t at, std::vector<HdlUi::Row> under) {
        HdlUi& hh = *hdl_;
        if (at >= hh.rows.size()) return;
        hh.rows[at].open = !under.empty();
        hh.rows[at].leaf = under.empty();
        if (hh.rows_ix && hh.slang) {  // (slang-server's rows: their parameters from the index, by the module of the nearest row above that is one)
            const HdlHierRow* outer = nullptr;
            for (size_t k = at + 1; k-- > 0 && !outer;)
                if (hh.rows_ix->modules.contains(hh.rows[k].module) && hh.rows[k].depth <= hh.rows[at].depth) outer = &hh.rows[k];
            for (HdlHierRow& c : under) row_params(*hh.rows_ix, outer, &c);
        }
        hh.rows.insert(hh.rows.begin() + static_cast<std::ptrdiff_t>(at + 1), under.begin(), under.end());
        if (status_.find_open()) input_.find_set_rows(hdl_hier_texts(), at);
    };
    if (right) {
        if (r.open || r.leaf || h.asking >= 0) return true;
        r.tried = true;
        const HdlUi::Row asked = r;
        std::string args = "[";
        json::quote(args, r.path);
        args += "]";
        if (h.slang && code_.lsp_ask_command("slang.getScope", args, [this, i, asked, put](const std::string& result, bool failed) {
                if (!hdl_) return;
                hdl_->asking = -1;
                if (i >= hdl_->rows.size() || hdl_->rows[i].path != asked.path || hdl_->rows[i].open) return;
                json::Doc d;
                std::vector<HdlUi::Row> under;
                if (!failed && d.parse(result) && d.root().is_array()) under = slang_level(d.root(), asked);
                else if (hdl_->rows_ix) under = index_level(*hdl_->rows_ix, asked);  // (slang-server could not say: what the sources' text says)
                put(i, std::move(under));
                hdl_hier_tops();
            })) {
            h.asking = static_cast<int>(i);
            return true;
        }
        if (h.rows_ix) put(i, index_level(*h.rows_ix, r));
        hdl_hier_tops();
        return true;
    }
    if (r.open) {
        size_t end = i + 1;
        while (end < h.rows.size() && h.rows[end].depth > r.depth) ++end;
        h.rows.erase(h.rows.begin() + static_cast<std::ptrdiff_t>(i + 1), h.rows.begin() + static_cast<std::ptrdiff_t>(end));
        r.open = false;
        input_.find_set_rows(hdl_hier_texts(), i);
        return true;
    }
    for (size_t k = i; k-- > 0;)
        if (h.rows[k].depth < r.depth) {
            input_.find_set_rows(hdl_hier_texts(), k);
            break;
        }
    return true;
}

void HdlFeature::hdl_go_path(const std::string& path, const std::string& file, u32 line) {
    if (hdl_wait_far([this, path, file, line] { hdl_go_path(path, file, line); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_view().ix;
    HdlPlace at;
    std::string what;
    // (Not in the design's index, or no index: where the dump says, an FST's
    // source stem, its path as the simulator had it, else beside the dump
    // or the working folder.)
    if ((!ix || !hdl_path_place(*ix, path, &at, &what)) && !file.empty()) {
        std::string f = file;
        if (f[0] != '/') {
            const std::string* root = workspace_.open_folder();
            std::string dump;
            if (docs_.front_doc() && docs_.front_doc()->wave) dump = WaveTabs::path(*docs_.front_doc()->wave);
            for (const std::string& dir : {dump.substr(0, dump.rfind('/') == std::string::npos ? 0 : dump.rfind('/')), root ? *root : std::string()})
                if (!dir.empty() && fs_kind(dir + "/" + f) == 1) {
                    f = dir + "/" + f;
                    break;
                }
        }
        if (is_remote(f) || fs_kind(f) == 1) {
            hdl_go(f, std::max<u32>(line, 1), 0);
            return;
        }
        return status_.notify("No source declares " + path + " here: the dump says " + file + ":" + std::to_string(line) + ", which is not here", 1);
    }
    if (!ix || !hdl_path_place(*ix, path, &at, &what)) return status_.notify("No source declares " + path + (ix ? std::string() : ": no Verilog or VHDL sources found (a file list, files.f, in the working folder)"), 1);
    hdl_go(at.file, at.line, at.col);
    if (what.find("not declared") != std::string::npos) status_.notify(what, 1);
}

// "Show the block design…": a Vivado block design (.bd) drawn, its IP
// and its address map, in a diagram tab beside it (blockdesign.hpp,
// appdiagramview.cpp): the one in front, else one of the project's chosen.
void HdlFeature::bd_show() {
    if (docs_.front_doc() && docs_.front_doc()->ed.path.ends_with(".bd")) return panels_.diagram_beside();
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open the project's folder first", 1);
    const std::vector<std::string> found = files_under(*root, {".bd"}, 8, 200);
    if (found.empty()) return status_.notify("No block design (.bd) in " + *root, 1);
    auto show = [this](const std::string& path) {
        if (!docs_.open_file(path.c_str())) return;
        panels_.diagram_beside();
    };
    if (found.size() == 1) return show(found[0]);
    std::vector<std::string> items;
    for (const std::string& f : found) items.push_back(f.substr(root->size() + 1));
    status_.choose("Block designs", items, [show, found](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) show(found[static_cast<size_t>(i)]);
    });
}

}  // namespace blit
