// The commands that make, update, show and debug the software of an FPGA
// design's processor. What is made is softproj.cpp's, worked out on a
// worker (a handoff has its bitstream in it: megabytes) and written as one
// change ("Undo the last change to files" takes it back), but for the
// bitstream, which is copied. What the hardware took away and the user's
// own code still names is a problem in the Problems tab, at its line.
#include "apphandoff.hpp"

#include <algorithm>
#include <cctype>
#include <utility>
#include <vector>

#include "build.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "handoff.hpp"
#include "json.hpp"
#include "project.hpp"
#include "softcore.hpp"
#include "softproj.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostBytes = 512ull << 20;  // (a handoff's: a large device's bitstream is some tens of MB)

// A path as another says it: from `dir` ("../design.xsa"), or whole when they have nothing in common.
std::string from_dir(const std::string& dir, const std::string& path) {
    const auto parts = [](const std::string& p) {
        std::vector<std::string> out;
        for (size_t at = 0; at <= p.size();) {
            const size_t end = std::min(p.find('/', at), p.size());
            if (end > at) out.push_back(p.substr(at, end - at));
            at = end + 1;
        }
        return out;
    };
    const std::vector<std::string> a = parts(dir), b = parts(path);
    size_t same = 0;
    while (same < a.size() && same + 1 < b.size() && a[same] == b[same]) ++same;
    if (same < 2) return path;
    std::string out;
    for (size_t k = same; k < a.size(); ++k) out += "../";
    for (size_t k = same; k < b.size(); ++k) out += (k > same ? "/" : "") + b[k];
    return out;
}

// openFPGALoader's name for the board the handoff names (project.hpp has the boards blit knows).
std::string loader_board(const Handoff& h) {
    const auto plain = [](std::string_view s) {
        std::string out;
        for (const char c : s)
            if (std::isalnum(static_cast<unsigned char>(c))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    };
    const std::string board = plain(h.board);
    std::string best;
    for (const FpgaBoard& b : fpga_boards())
        if (const std::string n = plain(b.ofl); n.size() > plain(best).size() && board.find(n) != std::string::npos) best = b.ofl;
    return best;
}

// The handoffs under a folder: by their endings, and by how they start.
std::vector<std::string> handoffs(const std::string& root) {
    std::vector<std::string> out;
    for (const std::string& p : files_under(root, {".xsa", ".hdf", ".json"}, 6, 4000)) {
        std::string head;
        if (p.ends_with(".json") && !p.ends_with("csr.json")) continue;
        if (fs_read(p, &head, 1u << 20) && handoff_kind(p, head)) out.push_back(p);
    }
    return out;
}

bool handoff_from(const std::string& path, Handoff* h, std::string* why) {
    std::string bytes;
    if (!fs_read_whole(path, &bytes, why, kMostBytes, {})) return *why = "Cannot read " + path + (why->empty() ? "" : ": " + *why), false;
    std::vector<std::string> near;
    const std::string dir = parent_of(path);
    for (const std::string& p : files_under(dir, {".bit", ".bin", ".svf"}, 3, 200)) near.push_back(p.substr(dir.size() + 1));
    if (!handoff_read(path, std::move(bytes), near, h, why)) return *why = std::string(path_base(path)) + ": " + *why, false;
    for (HandoffFile& f : h->files)
        if (!f.beside.empty() && !fs_read_whole(dir + "/" + f.beside, &f.bytes, why, kMostBytes, {})) return *why = "Cannot read " + dir + "/" + f.beside + (why->empty() ? "" : ": " + *why), false;
    return true;
}

// The steps that make a file's text this one (none: it is so already), and the folders it needs.
void write_steps(const std::string& path, const std::string& text, FileTx* tx) {
    if (fs_kind(path) == 1) {
        std::string was;
        if (fs_read(path, &was, 16u << 20) && was == text) return;
        tx->steps.push_back({FileStep::kText, path, {}, was, text});
        return;
    }
    std::vector<std::string> dirs;
    for (std::string dir(parent_of(path)); !dir.empty() && fs_kind(dir) == 0; dir = parent_of(dir)) dirs.push_back(dir);
    for (auto it = dirs.rbegin(); it != dirs.rend(); ++it)
        if (std::ranges::none_of(tx->steps, [&](const FileStep& s) { return s.kind == FileStep::kMakeDir && s.path == *it; })) tx->steps.push_back({FileStep::kMakeDir, *it, {}, {}, {}});
    tx->steps.push_back({FileStep::kMake, path, {}, {}, text});
}

// The entries a file of .blit's list does not have yet, by their names, put in it.
bool list_steps(const std::string& path, std::string_view list, std::string_view name, const std::vector<std::pair<std::string, std::string>>& entries, FileTx* tx, std::string* why) {
    std::string text;
    (void)fs_read(path, &text, 4u << 20);
    json::Doc d;
    const bool read = d.parse(text);
    if (!read && text.find_first_not_of(" \t\r\n") != std::string::npos) return *why = path + " is not JSON: " + d.error_where(), false;
    const json::Value all = read && d.root().is_array() ? d.root() : d.root()[list];
    for (const auto& [n, entry] : entries) {
        bool there = false;
        for (const json::Value x : all) there = there || x[name].str() == n;
        if (!there && !json_list_add(&text, list, entry, why)) return *why = path + ": " + *why, false;
    }
    write_steps(path, text, tx);
    return true;
}

// The first way to reach the board whose programs are on the machine the
// folder is on (none: the first, whose missing program is then named). Not
// QEMU, which has no FPGA to program: that one is chosen by hand.
std::string config_here(const std::string& root, const SoftProject& p) {
    for (const auto& [name, text] : p.configs) {
        json::Doc d;
        if (!d.parse(text)) continue;
        const json::Value board = d.root()["board"];
        const std::string tool(board["flash"]["tool"].str()), preset(board["debug"]["preset"].str());
        if (tool.empty()) continue;
        std::string programs = tool == "openfpgaloader" ? "openFPGALoader" : tool, out;
        if (preset == "openocd" || preset == "hw_server") programs += " " + preset;
        if (fs_run(root, "for p in " + programs + "; do command -v $p >/dev/null || exit 1; done", &out, 5000)) return name;
    }
    return p.configs.empty() ? std::string() : p.configs[0].first;
}

}  // namespace

// What one making or bringing up to date works from and comes to: filled in
// on the worker, written and said on the main thread.
struct HandoffFeature::Work {
    std::string root, dir, handoff, core;
    bool quiet = false;  // (nothing said when nothing has changed)
    // The outcome.
    std::string why;
    bool fresh = false;  // a project newly made
    SoftProject project;
    SoftUpdate changed;
    FileTx tx;
    std::string bitstream;  // its bytes, when they are not the ones there
    std::vector<BuildProblem> problems;
    std::string config;  // the run configuration whose tools are here
};

// A worker's work, counted until what it gives back has run (busy()).
void HandoffFeature::job(std::function<std::function<void()>()> work) {
    ++busy_;
    tasks_.job([this, work = std::move(work)](std::stop_token) -> std::function<void()> {
        return [this, then = work()] {
            --busy_;
            then();
        };
    });
}

void HandoffFeature::pick(const std::string& what, std::function<void(const std::string& path)> then) {
    const std::string root = workspace_.work_root();
    if (root.empty()) return status_.ask_file(what, "", std::move(then));
    // (The file in front, when it is one.)
    job([this, root, what, then = std::move(then)]() -> std::function<void()> {
        std::vector<std::string> found = handoffs(root);
        return [this, root, what, then, found = std::move(found)] {
            if (found.empty()) return status_.ask_file(what + ": an .xsa, or LiteX's csr.json", root + "/", then);
            std::vector<std::string> items;
            for (const std::string& p : found) items.push_back(p.substr(root.size() + 1));
            items.emplace_back("Another file\xE2\x80\xA6");
            status_.choose(what, std::move(items), [this, root, what, then, found](int k) {
                if (k < 0) return;
                if (static_cast<size_t>(k) < found.size()) return then(found[static_cast<size_t>(k)]);
                status_.ask_file(what, root + "/", then);
            });
        };
    });
}

void HandoffFeature::project(std::function<void(const std::string& dir)> then) {
    const std::string root = workspace_.work_root();
    if (root.empty()) return status_.notify("Open the design's folder first", 1);
    const std::string mark = "/" + std::string(kSoftManifest);
    if (const Doc* d = docs_.front_doc())
        for (std::string dir = parent_of(d->ed.path); dir.size() >= root.size() && dir.starts_with(root); dir = parent_of(dir))
            if (fs_kind(dir + mark) == 1) return then(dir);
    job([this, root, mark, then = std::move(then)]() -> std::function<void()> {
        std::vector<std::string> found;
        if (fs_kind(root + mark) == 1) found.push_back(root);
        for (const std::string& p : files_under(root, {"handoff.json"}, 5, 100))
            if (p.ends_with(mark) && p != root + mark) found.push_back(p.substr(0, p.size() - mark.size()));
        return [this, root, then, found = std::move(found)] {
            if (found.empty()) return status_.notify("There is no software made from a hardware handoff here yet: Make software for a hardware handoff\xE2\x80\xA6", 1);
            if (found.size() == 1) return then(found[0]);
            std::vector<std::string> items;
            for (const std::string& p : found) items.push_back(p == root ? "." : p.substr(root.size() + 1));
            status_.choose("Which software", std::move(items), [then, found](int k) {
                if (k >= 0 && static_cast<size_t>(k) < found.size()) then(found[static_cast<size_t>(k)]);
            });
        };
    });
}

void HandoffFeature::make() {
    const std::string root = workspace_.work_root();
    if (root.empty()) return status_.notify("Open the design's folder first", 1);
    pick("Make software for the hardware handoff", [this, root](const std::string& path) {
        if (path.empty()) return;
        job([this, root, path]() -> std::function<void()> {
            auto h = std::make_shared<Handoff>();
            std::string why;
            const bool read = handoff_from(path, h.get(), &why);
            return [this, root, path, h, why, read] {
                if (!read) return status_.notify(why, 2);
                std::vector<std::string> names, items;
                for (const HandoffCore& c : h->cores)
                    if (const SoftCore* k = soft_core(c.type)) names.push_back(c.name), items.push_back(c.name + "  " + std::string(k->label));
                const auto where = [this, root, path](const std::string& core) {
                    status_.ask("Its folder", "software", [this, root, path, core](const std::string& typed) {
                        std::string dir = typed;
                        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
                        if (dir.empty()) return;
                        make_in(path, core, dir[0] == '/' ? dir : dir == "." ? root : root + "/" + dir);
                    });
                    status_.find_ask_footer("From the open folder. One made before is brought up to date, and your own code left as it is.");
                };
                if (names.size() < 2) return where(names.empty() ? "" : names[0]);
                status_.choose("Software for", std::move(items), [where, names](int k) {
                    if (k >= 0 && static_cast<size_t>(k) < names.size()) where(names[static_cast<size_t>(k)]);
                });
            };
        });
    });
}

void HandoffFeature::make_in(const std::string& handoff, const std::string& core, const std::string& dir) {
    auto w = std::make_shared<Work>();
    w->root = workspace_.work_root(), w->dir = dir, w->handoff = handoff, w->core = core;
    run(w, [this, w](bool) {
        if (!w->fresh || !w->why.empty()) return;
        (void)docs_.open_file(w->dir + "/src/main.c", true);
    });
}

void HandoffFeature::update() {
    project([this](const std::string& dir) {
        std::string text;
        SoftAsk ask;
        if (!fs_read(dir + "/" + std::string(kSoftManifest), &text) || !softproj_ask(text, &ask)) return status_.notify(dir + "/" + std::string(kSoftManifest) + " cannot be read: make the software again from its handoff", 2);
        const std::string path = ask.source[0] == '/' ? ask.source : full_path(dir + "/" + ask.source);
        const auto go = [this, dir](const std::string& from) {
            if (!from.empty()) make_in(from, "", dir);
        };
        if (fs_kind(path) == 1) return go(path);
        status_.notify("The handoff it was made from is no longer there: " + path, 1);
        pick("Update " + std::string(path_base(dir)) + " from", go);
    });
}

void HandoffFeature::run(std::shared_ptr<Work> w, std::function<void(bool)> then) {
    if (making_) return status_.notify("The software is being made already", 1);
    making_ = true;
    job([this, w, then = std::move(then)]() -> std::function<void()> {
        const auto worked = [&]() -> bool {
            Handoff h;
            if (!handoff_from(w->handoff, &h, &w->why)) return false;
            // (One made before keeps its name and its processor.)
            SoftAsk ask;
            std::string text;
            const std::string manifest = w->dir + "/" + std::string(kSoftManifest);
            const bool there = fs_read(manifest, &text) && softproj_ask(text, &ask);
            w->fresh = !there;
            if (!there) {
                ask.folder = w->dir == w->root ? "" : w->dir.starts_with(w->root + "/") ? w->dir.substr(w->root.size() + 1) : w->dir;
                ask.name = w->dir == w->root ? "app" : std::string(path_base(w->dir));
                for (char& c : ask.name)
                    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') c = '_';
                ask.core = w->core;
                if (fs_kind(w->dir + "/Makefile") == 1 || fs_kind(w->dir + "/hw") != 0) return w->why = w->dir + " has a Makefile or an hw folder already, which blit did not make: choose another folder", false;
            } else if (std::ranges::none_of(h.cores, [&](const HandoffCore& c) { return c.name == ask.core; }) && h.cores.size() == 1) {
                ask.core = h.cores[0].name;  // (the design's one processor, under another name)
            }
            ask.source = from_dir(w->dir, w->handoff);
            ask.board = loader_board(h);
            if (!softproj_make(h, ask, &w->project, &w->why)) return false;
            w->changed = softproj_update(w->project, [&](const std::string& path, std::string* t) { return fs_kind(w->dir + "/" + path) == 1 && fs_read(w->dir + "/" + path, t, 64u << 20); });
            w->tx.what = there ? "the new hardware handoff" : "the new software project";
            for (const auto& [path, t] : w->changed.write) write_steps(w->dir + "/" + path, t, &w->tx);
            for (const std::string& path : w->changed.remove) {
                std::string was;
                if (fs_read(w->dir + "/" + path, &was, 64u << 20)) w->tx.steps.push_back({FileStep::kDelete, w->dir + "/" + path, {}, was, {}});
            }
            if (!list_steps(w->root + "/" + kRunConfigs, "configurations", "name", w->project.configs, &w->tx, &w->why)) return false;
            if (!list_steps(w->root + "/" + kTasks, "tasks", "label", w->project.tasks, &w->tx, &w->why)) return false;
            if (!w->project.bitstream.empty()) {
                std::string was;
                const std::string& now = h.file(HandoffFile::kBitstream)->bytes;
                if (!fs_read(w->dir + "/" + w->project.bitstream, &was, kMostBytes) || was != now) w->bitstream = now;
                // (Its folder is made with it, outside the change: the change can then be undone.)
                std::erase_if(w->tx.steps, [&](const FileStep& f) { return f.kind == FileStep::kMakeDir && (w->dir + "/" + w->project.bitstream).starts_with(f.path + "/"); });
            }
            // The user's own sources that name what is gone.
            for (const std::string& p : files_under(w->dir, {".c", ".h", ".S", ".s", ".cpp", ".hpp", ".cc"}, 6, 5000)) {
                if (w->changed.gone.empty() || p.starts_with(w->dir + "/hw/")) continue;
                std::string source;
                if (!fs_read(p, &source, 4u << 20)) continue;
                for (const auto& [line, name] : softproj_uses(source, w->changed.gone)) {
                    BuildProblem b;
                    b.path = p, b.line = line, b.message = name + " is no longer in the hardware (" + std::string(path_base(w->handoff)) + ")";
                    w->problems.push_back(std::move(b));
                }
            }
            w->config = config_here(w->root, w->project);
            return true;
        };
        const bool well = worked();
        return [this, w, well, then] {
            making_ = false;
            if (!well) return status_.notify(w->why, 2), then(false);
            then(finish(*w));
        };
    });
}

bool HandoffFeature::finish(Work& w) {
    const std::string name(path_base(w.dir)), from(path_base(w.handoff));
    const bool nothing = w.tx.empty() && w.bitstream.empty();
    std::vector<std::string> failed;
    if (const std::string bits = w.dir + "/" + w.project.bitstream; !w.bitstream.empty() && !fs_mkdirs(parent_of(bits), &w.why)) return status_.notify("Cannot make " + std::string(parent_of(bits)) + ": " + w.why, 2), false;
    if (!w.tx.empty()) {
        if (!session_.files_do(w.tx, &failed)) return w.why = "Not written: " + session_.files_said(failed), status_.notify(w.why, 2), false;
        session_.files_undo_keep(FilesUndo{std::move(w.tx), {}, {}});
    }
    if (!w.bitstream.empty() && !fs_write(w.dir + "/" + w.project.bitstream, w.bitstream, &w.why)) return status_.notify("The bitstream was not copied: " + w.why, 2), false;
    if (!nothing) panels_.panel_refresh(), build_.build_changed();
    if (w.fresh) {
        const std::string config = w.config;
        build_.when_built([this, config] { (void)build_.run_config_choose(config); });
    }

    // What changed, as a page; what is left to do, as problems.
    const SoftUpdate& c = w.changed;
    std::string page = "# " + name + ", from " + from + "\n";
    const auto list = [&](const char* title, const std::vector<std::string>& lines) {
        if (lines.empty()) return;
        page += std::string("\n## ") + title + "\n\n";
        for (const std::string& l : lines) page += "- " + l + "\n";
    };
    if (!w.fresh) list("What the hardware changed", c.changes);
    std::vector<std::string> todo = c.notes;
    for (const std::string& k : c.kept) todo.push_back("You changed `" + k + "`, and the hardware did too: yours is kept, and the new one is `" + k + ".new`");
    for (const BuildProblem& p : w.problems) todo.push_back("`" + p.path.substr(std::min(p.path.size(), w.dir.size() + 1)) + "` line " + std::to_string(p.line) + ": " + p.message);
    list("For you to look at", todo);
    list("Notes", w.project.notes);
    for (const std::string& k : c.kept) {
        BuildProblem b;
        b.path = w.dir + "/" + k, b.severity = 2, b.message = "The new handoff changes this file, and so did you: the new one is " + std::string(path_base(k)) + ".new";
        w.problems.push_back(std::move(b));
    }
    const bool good = w.problems.empty();
    // (A project just made has none: the tab is left as it is.)
    if (!w.fresh && (!nothing || !w.quiet)) panels_.own_problems(from, "hardware handoff", std::move(w.problems));

    const auto show = [this, name, page] { panels_.open_page(name + ": what changed", page); };
    if (w.fresh) {
        std::string said = "Made " + name + " for " + w.project.core + ": build it, or " + "Program the FPGA, load the program and debug it";
        if (w.project.notes.empty()) status_.notify(said);
        else status_.notify_act(said, 1, "Show the notes", show);
    } else if (nothing) {
        if (!w.quiet) status_.notify(name + " is as " + from + " has it already");
    } else if (c.changes.empty() && todo.empty()) {
        status_.notify("Updated " + name + " from " + from + ": the same hardware, " + (w.bitstream.empty() ? "nothing of it changed" : "a new bitstream"));
    } else {
        status_.notify_act("Updated " + name + " from " + from + ": " + std::to_string(c.changes.size()) + (c.changes.size() == 1 ? " change" : " changes") + " in the hardware" + (todo.empty() ? "" : ", " + std::to_string(todo.size()) + " for you to look at"),
                           todo.empty() ? 0 : 1, "Show", show);
    }
    return good;
}

void HandoffFeature::show() {
    pick("Show the hardware handoff", [this](const std::string& path) {
        if (path.empty()) return;
        job([this, path]() -> std::function<void()> {
            Handoff h;
            std::string why, page;
            const bool read = handoff_from(path, &h, &why);
            if (read) page = handoff_page(h, std::string(path_base(path)));
            return [this, path, read, why, page] {
                if (!read) return status_.notify(why, 2);
                panels_.open_page(std::string(path_base(path)), page);
            };
        });
    });
}

void HandoffFeature::debug() {
    if (!status_.hardware_armed("program the FPGA and debug its processor")) return;
    project([this](const std::string& dir) {
        std::string text;
        SoftAsk ask;
        if (!fs_read(dir + "/" + std::string(kSoftManifest), &text) || !softproj_ask(text, &ask)) return status_.notify(dir + "/" + std::string(kSoftManifest) + " cannot be read: make the software again from its handoff", 2);
        // The run configuration chosen, when it is one of this project's; else the one whose tools are here.
        const auto start = [this, ask](const std::string& config) {
            build_.when_built([this, ask, config] {
                const BuildTask* c = build_.run_config();
                if ((!c || c->board.flash.empty() || !c->name.starts_with(ask.name + " (")) && !build_.run_config_choose(config))
                    return status_.notify("There is no run configuration " + config + " in " + std::string(kRunConfigs) + ": make the software again from its handoff", 1);
                input_.command_by_title("Start or continue debugging");
            });
        };
        const std::string path = ask.source[0] == '/' ? ask.source : full_path(dir + "/" + ask.source);
        auto w = std::make_shared<Work>();
        w->root = workspace_.work_root(), w->dir = dir, w->handoff = path, w->quiet = true;
        if (fs_kind(path) != 1) {
            // (Its handoff is gone: the project has all it needs.)
            const std::string name = ask.name;
            return build_.when_built([this, start, name] {
                for (const BuildTask& t : build_.build_tasks())
                    if (t.config && !t.board.flash.empty() && t.name.starts_with(name + " (")) return start(t.name);
                status_.notify("There is no run configuration for " + name, 1);
            });
        }
        // The hardware first: a newer handoff's, unless it leaves something for the user to look at.
        run(w, [w, start](bool good) {
            if (w->why.empty() && good) start(w->config);
        });
    });
}

}  // namespace blit
