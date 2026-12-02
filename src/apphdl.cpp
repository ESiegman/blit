// Verilog and SystemVerilog projects in the app (filelist.hpp): a file
// list's own problems (a file or folder it names that is not there, a list
// that includes itself) in the Problems tab under the list's name, found
// as it is opened and each time it is saved.
#include <functional>
#include <map>
#include <memory>

#include "app.hpp"
#include "buildscan.hpp"
#include "filelist.hpp"
#include "hdlindex.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "lsp.hpp"

namespace blit {

struct App::HdlUi {
    std::map<std::string, u64> list_ids;  // each list's problems' heading, by its path
    // The working folder's file list, as last read, and each list's change time then.
    std::string root, list;
    std::vector<std::pair<std::string, i64>> stamps;
    std::shared_ptr<const FileList> fl;
    i64 root_stamp = -1;
    // The hierarchy index, and each source's change time when it was made.
    std::shared_ptr<const HdlIndex> index;
    std::vector<std::pair<std::string, i64>> index_stamps;
};

namespace {

i64 stamp_of(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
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

void App::hdl_list_check(const std::string& path) {
    if (!is_file_list_path(path) || is_remote(path)) return;
    if (!hdl_) hdl_ = std::make_shared<HdlUi>();
    const std::string full = full_path(path);
    u64& id = hdl_->list_ids[full];
    if (!id) id = next_doc_id_++;
    const FileList fl = filelist_read(full, local_io());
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
    build_forget(id);  // (what it said before goes)
    const size_t slash = full.rfind('/');
    build_crashes(id, "File list " + full.substr(slash == std::string::npos ? 0 : slash + 1), std::move(found));
}

// The working folder's file list (filelist_candidates: files.f, rtl.f, ...),
// read again when it or a list it includes has changed; null when there is
// none (or the folder is another machine's: not yet).
std::shared_ptr<const FileList> App::hdl_project_list(std::string* path) {
    const std::string* root = panel_root();
    if (!root || is_remote(*root)) return nullptr;
    if (!hdl_) hdl_ = std::make_shared<HdlUi>();
    HdlUi& h = *hdl_;
    const i64 rs = stamp_of(*root);
    bool fresh = h.root == *root && h.root_stamp == rs;
    for (const auto& [p, st] : h.stamps) fresh = fresh && stamp_of(p) == st;
    if (!fresh) {
        h.root = *root, h.root_stamp = rs, h.list.clear(), h.fl = nullptr, h.stamps.clear();
        std::vector<std::string> names;
        for (const FsEntry& e : fs_list(*root))
            if (!e.dir) names.push_back(e.name);
        const std::vector<std::string> lists = filelist_candidates(names, {});
        if (!lists.empty()) {
            h.list = *root + "/" + lists[0];
            auto fl = std::make_shared<FileList>(filelist_read(h.list, local_io()));
            for (const std::string& l : fl->lists) h.stamps.push_back({l, stamp_of(l)});
            h.fl = std::move(fl);
        }
    }
    if (path) *path = h.list;
    return h.fl;
}

// A server's command with what the project's file list says, where the
// server takes it: verible (--file_list_path, its own kind of list, which
// has no -f: written flat into blit's cache, sources, +incdir+ and
// +define+). (slang-server: milestone 10.)
void App::hdl_server_args(LspServer* s) {
    if ((s->name != "verible" && s->name != "slang-server") || s->command.empty()) return;
    for (const std::string& w : s->command)
        if (w.starts_with("--file_list_path")) return;  // (set by its settings)
    std::string list;
    const std::shared_ptr<const FileList> fl = hdl_project_list(&list);
    if (!fl) return;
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
        if (!fs_read(out, &had) || had != text) fs_write(out, text, &err);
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
    if (!fs_read(out, &had) || had != text) fs_write(out, text, &err);
    s->command.push_back("--file_list_path=" + out);
}

// The design's sources' hierarchy, made again when one of them changed.
std::shared_ptr<const HdlIndex> App::hdl_index_now() {
    if (!hdl_) hdl_ = std::make_shared<HdlUi>();
    HdlUi& h = *hdl_;
    std::vector<std::string> files;
    if (const std::shared_ptr<const FileList> fl = hdl_project_list(); fl && !fl->files.empty()) {
        files = fl->files;
    } else {
        const std::string here = full_path(pane_->doc->ed.path);
        if (here.empty() || is_remote(here)) return nullptr;
        const std::string dir = here.substr(0, here.rfind('/'));
        for (const FsEntry& e : fs_list(dir))
            if (!e.dir && (e.name.ends_with(".sv") || e.name.ends_with(".v") || e.name.ends_with(".svh") || e.name.ends_with(".vh"))) files.push_back(dir + "/" + e.name);
    }
    if (files.empty()) return nullptr;
    bool fresh = h.index && h.index_stamps.size() == files.size();
    for (size_t i = 0; fresh && i < files.size(); ++i) fresh = h.index_stamps[i].first == files[i] && h.index_stamps[i].second == stamp_of(files[i]);
    if (fresh) return h.index;
    std::vector<std::pair<std::string, std::string>> texts;
    h.index_stamps.clear();
    for (const std::string& f : files) {
        std::string text;
        // (an open file's text as it is in its tab: what is not saved yet too)
        bool open = false;
        for (Doc* d : open_docs())
            if (d->ed.path == f && !d->loading) {
                text = d->ed.buf.text(0, d->ed.buf.size());
                open = true;
                break;
            }
        if (!open && !fs_read(f, &text, 16u << 20)) continue;
        texts.push_back({f, std::move(text)});
        h.index_stamps.push_back({f, stamp_of(f)});
    }
    h.index = std::make_shared<const HdlIndex>(hdl_index(texts));
    return h.index;
}

void App::hdl_hierarchy() {
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix || ix->modules.empty()) return notify("No Verilog modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    const std::vector<HdlRow> rows = hdl_tree(*ix);
    std::vector<std::string> items;
    for (const HdlRow& r : rows) items.push_back(std::string(r.depth * 2, ' ') + r.name + (r.name == r.module ? std::string() : " : " + r.module));
    find_choose_item("Design hierarchy", std::move(items), [this, rows](int i) {
        if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
        const HdlPlace& at = rows[static_cast<size_t>(i)].at;
        go_to_place(at.file, at.line, at.col);
    });
}

void App::hdl_go_path(const std::string& path) {
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    HdlPlace at;
    std::string what;
    if (!ix || !hdl_path_place(*ix, path, &at, &what)) return notify("No source declares " + path + (ix ? std::string() : ": no Verilog sources found (a file list, files.f, in the working folder)"), 1);
    go_to_place(at.file, at.line, at.col);
    if (what.find("not declared") != std::string::npos) notify(what, 1);
}

}  // namespace blit
