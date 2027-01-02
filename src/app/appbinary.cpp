// The binary inspector's window side (appbinary.hpp): a document for each
// file inspected, its page put in it (bininspect.hpp makes it), the strip
// of sections and the treemap painted over the lines left for them, its
// keys and the mouse, and what the inspector asks of the window.
#include "appbinary.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>
#include <utility>

#include "amount.hpp"
#include "archive.hpp"
#include "bininspect.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "luma.hpp"
#include "table.hpp"
#include "doc.hpp"
#include "elf.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "hexrows.hpp"
#include "remote.hpp"
#include "treehost.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr u64 kMostFile = Elf::kMaxFile;
constexpr u32 kNone = ~0u;
constexpr u32 kBeside = 72;  // (columns a page has before its treemap is beside it)

std::string base_of(const std::string& p) { return std::string(path_base(p)); }

// Another machine's, which is not read here (a file in a commit or an image of this one is).
bool far(const std::string& path) { return is_remote(path) && !tree_here(path); }

std::string head_of(const std::string& path) {
    std::string head, why;
    if (far(path)) return head;
    if (!tree_address(path)) fs_read(path, &head, 4096);
    else if (!fs_read_range(path, 0, 4096, 4096, &head, &why, {})) head.clear();
    return head;
}

// What the readers may see of this machine.
BinSource disk_of() {
    return [](const std::string& path, std::string* bytes) {
        std::string why;
        return fs_kind(path) == 1 && fs_read_whole(path, bytes, &why, kMostFile, {});
    };
}

std::shared_ptr<const BinFile> read_file(const std::string& path, std::string* why, std::stop_token stop) {
    BinInput in;
    in.path = path, in.name = base_of(path), in.disk = disk_of(), in.any = true;
    std::string bytes;
    if (!fs_read_whole(path, &bytes, why, kMostFile, stop)) return nullptr;
    in.bytes = std::make_shared<const std::string>(std::move(bytes));
    return bin_read(std::move(in), why);
}

// How random a kilobyte is, as a colour: from dark, all the same, to
// bright, as random as packed or encrypted bytes (viridis, which is told
// apart in grey too; turned round on a light background).
void heat_colour(u8 heat, bool dark, float rgba[4]) {
    static constexpr float kStops[][3] = {{0.267f, 0.005f, 0.329f}, {0.230f, 0.322f, 0.546f}, {0.128f, 0.567f, 0.551f}, {0.369f, 0.789f, 0.383f}, {0.993f, 0.906f, 0.144f}};
    const float at = (dark ? static_cast<float>(heat) : 255.0f - static_cast<float>(heat)) / 255 * 4;
    const size_t i = std::min<size_t>(static_cast<size_t>(at), 3);
    for (size_t c = 0; c < 3; ++c) rgba[c] = std::lerp(kStops[i][c], kStops[i + 1][c], at - static_cast<float>(i));
    rgba[3] = 1;
}

}  // namespace

struct BinaryFeature::Tab : BinHost {
    explicit Tab(BinaryFeature& feature) : f(feature) {}
    ~Tab() override { stop.request_stop(); }

    BinaryFeature& f;
    u64 doc = 0;
    std::string path, name;
    std::unique_ptr<BinView> view;
    std::stop_source stop;        // (the view's jobs: another file read, they are let go)
    std::weak_ptr<Tab> self;
    std::shared_ptr<const BinFile> held;  // (a part's or a flash's: read again from nothing)
    // What was painted last, to be pressed (pixels).
    struct Hit {
        int x, y, w, h;
        u32 ref;
        bool box;       // (a treemap's, not the strip's)
        u32 block = 0;  // (the strip's: which of its blocks)
    };
    std::vector<Hit> hits;
    u32 over = kNone;        // (the treemap's node under the mouse)
    std::string strip_says;  // (what the strip says of the block under it)

    // ---- What the inspector asks (BinHost).

    void filled() override {
        if (!view || !f.panels_.tab_open(doc)) return;
        const BinPage& p = view->page();
        f.panels_.view_fill(doc, p.text, p.off, p.style, p.line, p.col);
        over = kNone, strip_says.clear();
        f.status_.redraw();
    }
    void say(const std::string& text, int level) override { f.status_.notify(text, level); }
    void ask(const std::string& prompt, const std::string& typed, AskTake answer) override {
        f.status_.ask(prompt, typed, [w = self, v = view.get(), answer = std::move(answer)](const std::string& s) {
            if (const auto t = w.lock(); t && t->view.get() == v) return answer(s);
            return std::string();
        });
    }
    AskRefuse ask_again() override { return f.status_.ask_again(); }
    void ask_file(const std::string& prompt, AskTake picked) override {
        f.status_.ask_file(prompt, path.empty() ? std::string() : parent_of(path) + "/", [w = self, v = view.get(), picked = std::move(picked)](const std::string& s) {
            const auto t = w.lock();
            if (t && t->view.get() == v && !s.empty()) return picked(s[0] == '/' ? s : t->f.workspace_.build_root() + "/" + s);
            return std::string();
        });
    }
    void choose(const std::string& prompt, std::vector<std::string> rows, std::function<void(int)> chosen) override {
        f.status_.choose(prompt, std::move(rows), [w = self, v = view.get(), chosen = std::move(chosen)](int i) {
            if (const auto t = w.lock(); t && t->view.get() == v) chosen(i);
        });
    }
    void work(std::function<std::function<void()>(std::stop_token)> job) override {
        f.job([w = self, mine = stop, job = std::move(job)](std::stop_token closing) mutable -> std::function<void()> {
            const std::stop_callback both(closing, [&] { mine.request_stop(); });
            std::function<void()> back = job(mine.get_token());
            return [w, mine, back = std::move(back)] {
                if (const auto t = w.lock(); t && !mine.stop_requested() && back) back();
            };
        });
    }
    // A path as the build had it, moved since or mapped: the file of that
    // name beside this one, else in the folder.
    bool source(const std::string& want, u32 line, const std::string& symbol) override {
        const std::string root = f.workspace_.build_root(), base = base_of(want);
        // (A relative path is from where it was compiled: looked for from the folder.)
        std::string p = want.starts_with('/') || is_remote(want) ? want : (root.empty() ? parent_of(path) : root) + "/" + std::string(want.starts_with("./") ? want.substr(2) : want);
        if (fs_kind(p) != 1 && !path.empty() && !is_remote(path)) {
            if (const std::string beside = parent_of(path) + "/" + base; fs_kind(beside) == 1) p = beside;
            else if (!root.empty() && !is_remote(root))
                for (const std::string& found : files_under(root, {base}, 5, 200))
                    if (base_of(found) == base) {
                        p = found;
                        break;
                    }
        }
        if (fs_kind(p) != 1 && !is_remote(p)) return false;
        if (!line && !symbol.empty() && !is_remote(p)) {  // (the symbol table says the file alone: where it is written, a definition's line first)
            std::string text;
            const std::string bare = symbol.substr(symbol.rfind(':') == std::string::npos ? 0 : symbol.rfind(':') + 1);
            if (fs_read(p, &text, 4u << 20)) {
                u32 at = 0;
                for (const std::string_view l : str_split(text, '\n')) {
                    ++at;
                    const size_t i = l.find(bare);
                    if (i == std::string_view::npos || (i && is_word(l[i - 1])) || (i + bare.size() < l.size() && is_word(l[i + bare.size()]))) continue;
                    if (!line) line = at;
                    if (const std::string_view end = str_trim_right(l); !l.starts_with(' ') && !l.starts_with('\t') && !end.ends_with(';')) {
                        line = at;
                        break;
                    }
                }
            }
        }
        return f.docs_.open_place(p, line, 0);
    }
    void open(const std::string& p) override { f.open(p); }
    void open_part(size_t part) override {
        std::string why;
        const std::shared_ptr<const BinFile> file = bin_part(*view->file, part, &why);
        if (!file) return f.status_.notify(view->file->parts[part].name + ": " + why, 1);
        f.open_read(name + "(" + view->file->parts[part].name + ")", file);
    }
    void edit_bytes(u64 offset) override { f.views_.hex_edit(path, offset); }
    void layout(const std::string& spec, std::function<void(const StructLayout* s, const std::string& why)> then) override {
        f.views_.struct_layout(spec, path.empty() ? std::string() : parent_of(path), struct_abi(view->file->bytes ? std::string_view(*view->file->bytes) : std::string_view()), [w = self, v = view.get(), then = std::move(then)](const StructLayout* s, const std::string& why) {
            if (const auto t = w.lock(); t && t->view.get() == v) then(s, why);
        });
    }
    void table(const std::string& title, std::string tsv) override {
        f.views_.open_table(title, [tsv = std::move(tsv)](std::stop_token closing, std::function<void()>, std::string* why) { return std::unique_ptr<TableSource>(CsvSource::from_bytes(tsv, "binary.tsv", closing, [](u64, u64) {}, why)); }, {});
    }
    std::string scratch() override {
        const std::string dir = cache_dir() + "/inspect";
        std::string why;
        (void)fs_mkdirs(dir, &why);  // (what is written in it says if this failed)
        return dir;
    }
    std::string root() override { return f.workspace_.build_root(); }
    void earlier(const std::string& tab, const std::string& prompt) override {
        if (!path.empty() && !is_remote(path)) return f.earlier(path, tab, prompt);
        // (Bytes that are no file here: nothing builds them.)
        ask_file(prompt, [this, tab](const std::string& other) -> std::string {
            if (BinTab* const t = view->tab(tab)) t->against({.path = other, .name = std::string(path_base(other))});
            return {};
        });
    }
    void problems(const std::string& title, std::vector<BuildProblem> found) override { f.panels_.problems(&f.abi_problems_[path], title, std::move(found)); }

    void open_bytes(const std::string& part, std::shared_ptr<const std::string> bytes, const std::string& tab) override {
        const std::string full = name + "/" + part;
        // (A folder for each file it is out of, so that two of one name do not meet.)
        const std::string to = scratch() + "/" + hex_u64(std::hash<std::string>{}(path.empty() ? name : path)) + "/" + part;
        work([&f = f, full, part, to, bytes = std::move(bytes), tab](std::stop_token) -> std::function<void()> {
            BinInput in;
            std::string why;
            in.name = part, in.bytes = bytes, in.any = !tab.empty();
            if (const std::shared_ptr<const BinFile> file = bin_read(std::move(in), &why))
                return [&f, full, file, tab] {
                    f.open_read(full, file, [tab](BinView& v) {
                        if (!tab.empty() && v.tab(tab)) v.show(tab);
                    });
                };
            const bool ok = fs_mkdirs(parent_of(to), &why) && fs_write(to, *bytes, &why);
            return [&f, full, to, ok, why] {
                if (!ok) return f.status_.notify("Could not take out " + full, 2, why);
                if (!f.docs_.open_file(to, true)) return;
                if (Doc* const d = f.docs_.front_doc()) d->read_only = true;  // (a copy: what is written to it would not reach the image)
                f.status_.notify("Opened from " + path_of(full) + ", read only");
            };
        });
    }
    void extract(const std::string& what, std::shared_ptr<const Archive> files, const std::string& under) override {
        const std::string beside = path.empty() ? f.workspace_.build_root() : parent_of(path);
        std::string folder(path_base(what));
        folder = folder.substr(0, folder.find('.')) + "-files";
        f.status_.ask_folder("Take " + what + " out to", under.empty() ? archive_folder_free(beside + "/" + folder) : beside + "/", [w = self, what, files, under](std::string dir) -> std::string {
            const auto t = w.lock();
            if (!t || dir.empty()) return {};
            while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
            if (is_remote(dir)) return "Files are taken out to a folder of this machine";
            BinaryFeature& feature = t->f;
            // (It goes on if the inspector is closed.)
            feature.job([&feature, files, under, dir](std::stop_token) -> std::function<void()> {
                return [&feature, files, under, dir, there = archive_clashes(*files, under, dir)] {
                    if (there.empty()) return take_out(feature, files, under, dir, {});
                    const ArchiveAsk ask = archive_ask(there, dir);
                    feature.status_.choose(ask.question, {ask.keep, ask.replace}, [&feature, files, under, dir, there](int i) {
                        if (i >= 0) take_out(feature, files, under, dir, i == 0 ? std::set<std::string>(there.begin(), there.end()) : std::set<std::string>());
                    });
                };
            });
            return {};
        });
    }
    static void take_out(BinaryFeature& feature, const std::shared_ptr<const Archive>& files, const std::string& under, const std::string& dir, std::set<std::string> leave) {
        feature.job([&feature, files, under, dir, leave = std::move(leave)](std::stop_token stop) -> std::function<void()> {
            std::string why;
            u32 n = 0;
            const bool ok = archive_extract(*files, under, dir, &n, &why, leave, stop);
            const auto links = std::ranges::count_if(files->entries, [&](const ArchiveEntry& e) { return !e.link.empty() && e.path.starts_with(under); });
            return [&feature, dir, ok, n, why, links, out = archive_left_out(*files, under), kept = leave.size()] {
                if (!ok) return feature.status_.notify("Could not take files out to " + dir, 2, why);
                feature.status_.notify("Took out " + std::to_string(n) + (n == 1 ? " file to " : " files to ") + dir + (links ? "; links are left out (" + std::to_string(links) + ")" : "") + (kept ? "; " + std::to_string(kept) + " there already kept" : "") + (out.empty() ? "" : "; " + out), out.empty() ? 0 : 1);
                feature.panels_.panel_refresh();
            };
        });
    }
    void save(const std::string& prompt, const std::string& file, std::string contents) override {
        const std::string beside = path.empty() ? f.workspace_.build_root() : parent_of(path);
        f.status_.ask(prompt, beside + "/" + file, [w = self, contents = std::make_shared<const std::string>(std::move(contents))](const std::string& typed) -> std::string {
            const auto t = w.lock();
            if (!t || typed.empty()) return {};
            BinaryFeature& feature = t->f;
            const std::string to = typed[0] == '/' ? typed : feature.workspace_.build_root() + "/" + typed;
            const auto out = std::make_shared<FileWrite>(to, "what was written out");
            if (std::string no; !feature.writes_.write_ask(*out, &no)) return no;
            feature.job([&feature, out, to, contents](std::stop_token) -> std::function<void()> {
                std::string why;
                const bool ok = out->put(*contents, &why);
                return [&feature, out, to, ok, why] {
                    if (!ok) return feature.status_.notify("Could not write " + to, 2, why);
                    feature.writes_.write_kept(std::move(*out));
                    feature.status_.notify("Wrote " + to);
                    feature.panels_.panel_refresh();
                };
            });
            return {};
        });
    }
    std::string version() override { return f.workspace_.version(); }

private:
    static std::string path_of(const std::string& full) { return full.substr(0, full.rfind('/')); }
    static bool is_word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
};

BinaryFeature::BinaryFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, ViewAccess& views, FrameAccess& frame, WriteAccess& writes, GitAccess& repo)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), views_(views), frame_(frame), writes_(writes), repo_(repo) {}
BinaryFeature::~BinaryFeature() = default;

// ---------------------------------------------------------------- opening

bool BinaryFeature::opens(const std::string& path) const {
    const std::string head = head_of(path);
    if (head.empty()) return false;
    const BinFormat* const format = bin_format(base_of(path), head);
    return format && format->opens;
}

bool BinaryFeature::reads(const std::string& path) const {
    const std::string head = path.empty() ? std::string() : head_of(path);
    return !head.empty() && bin_format(base_of(path), head);
}

BinaryFeature::Tab* BinaryFeature::front() {
    const auto it = docs_.front_doc() ? tabs_.find(docs_.front_doc()->id) : tabs_.end();
    return it == tabs_.end() ? nullptr : it->second.get();
}

void BinaryFeature::forget(u64 doc) {
    const auto it = tabs_.find(doc);
    if (it == tabs_.end()) return;
    it->second->stop.request_stop();
    tabs_.erase(it);
}

BinView* BinaryFeature::front_view(std::string* path) {
    Tab* const t = front();
    if (t && path) *path = t->path;
    return t ? t->view.get() : nullptr;
}

BinaryFeature::Tab* BinaryFeature::tab_of(const std::string& path) {
    std::erase_if(tabs_, [&](const auto& t) { return !panels_.tab_open(t.first); });
    for (const auto& [_, t] : tabs_)
        if (!path.empty() && t->path == path) return t.get();
    return nullptr;
}

std::shared_ptr<BinaryFeature::Tab> BinaryFeature::make(const std::string& path, const std::string& name) {
    // (In place of a new file nobody has typed in.)
    const Doc* const was = docs_.front_doc();
    const u64 blank = was && was->has_own_text() && was->ed.path.empty() && was->title.empty() && !was->read_only && !was->ed.modified() && !was->ed.buf.size() ? was->id : 0;
    Doc* d = docs_.new_doc();
    d->title = name;
    d->read_only = d->no_numbers = d->no_minimap = true;
    d->ed.path.clear();
    d->page_of = path;
    d->ed.tab_width = 8;  // (an objdump's columns)
    d->code_styles = {"type", "string", "keyword"};  // (BinStyle's from kBinFieldA on)
    auto t = std::make_shared<Tab>(*this);
    t->self = t, t->doc = d->id, t->path = path, t->name = name;
    tabs_[d->id] = t;
    docs_.show_doc(t->doc);
    if (blank) docs_.close_tab(blank);
    return t;
}

bool BinaryFeature::open(const std::string& path, Then then, std::function<void()> unread) {
    std::shared_ptr<Tab> t;
    if (Tab* const have = tab_of(path)) {
        t = tabs_[have->doc];
        docs_.show_doc(t->doc);
    } else {
        t = make(path, base_of(path));
        panels_.view_fill(t->doc, "Reading " + t->name + "\xE2\x80\xA6", {0}, {kBinMuted}, 0, 0);
    }
    read(t, std::move(then), std::move(unread));
    return true;
}

void BinaryFeature::open_behind(const std::string& path, Then then) {
    if (const Tab* const have = tab_of(path)) return read(tabs_[have->doc], std::move(then));
    open(path, std::move(then));
}

void BinaryFeature::open_read(const std::string& name, std::shared_ptr<const BinFile> file, Then then) {
    tab_of({});  // (those closed forgotten)
    for (const auto& [id, t] : tabs_)
        if (t->path.empty() && t->name == name) {
            docs_.show_doc(id);
            t->held = file;
            return shown(*t, std::move(file), then);
        }
    const std::shared_ptr<Tab> t = make({}, name);
    t->held = file;
    shown(*t, std::move(file), then);
}

void BinaryFeature::read(const std::shared_ptr<Tab>& t, Then then, std::function<void()> unread) {
    if (t->path.empty()) return shown(*t, t->held, then);
    job([this, w = std::weak_ptr<Tab>(t), path = t->path, then = std::move(then), unread = std::move(unread)](std::stop_token stop) -> std::function<void()> {
        std::string why;
        std::shared_ptr<const BinFile> file = read_file(path, &why, stop);
        return [this, w, path, file, why, then, unread] {
            const std::shared_ptr<Tab> tab = w.lock();
            if (!tab || !panels_.tab_open(tab->doc)) return;
            if (file) return shown(*tab, file, then);
            if (unread) return unread();
            if (tab->view) return status_.notify(base_of(path) + ": " + why, 1);  // (what was read before stays)
            panels_.view_fill(tab->doc, base_of(path) + ": " + why, {0}, {kBinMuted}, 0, 0);
            status_.redraw();
        };
    });
}

// A file read put in its tab: on the inspector's tab it was on, and its line.
void BinaryFeature::shown(Tab& t, std::shared_ptr<const BinFile> file, const Then& then) {
    const i64 line = t.view ? panels_.tab_cursor_line(t.doc) : BinView::kHead;
    t.stop.request_stop();
    t.stop = std::stop_source();
    const std::unique_ptr<BinView> was = std::exchange(t.view, std::make_unique<BinView>(t, t.path, t.name, std::move(file)));
    if (was) t.view->carry(*was);
    const std::shared_ptr<Tab> keep = tabs_[t.doc];
    if (then) then(*t.view);
    if (t.view->page().refs.empty()) {  // (it showed no tab)
        t.view->show(std::string(t.view->front()));
        if (line > BinView::kHead) t.view->refresh(line);
    }
    frame_.theme_pick();
}

void BinaryFeature::job(std::function<std::function<void()>(std::stop_token)> work) {
    ++busy_;
    tasks_.job([this, work = std::move(work)](std::stop_token stop) mutable -> std::function<void()> {
        std::function<void()> back = work(stop);
        return [this, back = std::move(back)] {
            --busy_;
            if (back) back();
        };
    });
}

// ---------------------------------------------------------------- the commands

void BinaryFeature::inspect() {
    if (Tab* const t = front()) return t->view ? t->view->show("Overview") : void();
    const std::string here = docs_.front_path();
    if (reads(here)) return void(open(here));
    status_.ask_file("Inspect the program, library, object file, archive, firmware image or linker map", here.empty() ? workspace_.build_root() + "/" : parent_of(here) + "/", [this](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        const std::string path = typed[0] == '/' || is_remote(typed) ? full_path(typed) : workspace_.build_root() + "/" + typed;
        if (far(path)) return "A binary on another machine is not read here: copy it to this one first";
        open(path);
        return {};
    });
}

std::string BinaryFeature::board_elf() {
    const BuildTask* c = build_.board_config();
    return c ? c->elf(workspace_.build_root()) : std::string();
}

// A command on a view: that of the inspector in front, else of the file in
// front (`any`: whatever it is), else of one asked for.
void BinaryFeature::to_view(Then show, const std::string& prompt, bool any) {
    if (Tab* const t = front(); t && t->view) return show(*t->view);
    const std::string here = docs_.front_path();
    if (any ? !here.empty() && !far(here) && fs_kind(here) == 1 : reads(here)) return void(open(here, show));
    status_.ask_file(prompt, workspace_.build_root() + "/", [this, show](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        const std::string path = typed[0] == '/' || is_remote(typed) ? full_path(typed) : workspace_.build_root() + "/" + typed;
        if (far(path)) return "A file on another machine is not read here: copy it to this one first";
        open(path, show);
        return {};
    });
}
void BinaryFeature::to_tab(const std::string& tab, const std::string& prompt) {
    to_view([tab](BinView& v) { v.show(tab); }, prompt);
}

void BinaryFeature::choose_tab() {
    to_view([](BinView& v) { v.choose_tab(); }, "Show a tab of the program, library, object file, archive, firmware image or linker map", false);
}
void BinaryFeature::checksums() { to_tab("Checksums", "Checksums, CRCs and hashes of"); }
void BinaryFeature::contents() { to_tab("Contents", "Look for filesystems, archives and images inside"); }
void BinaryFeature::browse() {
    std::string here;  // (the image in front, else asked for)
    if (Tab* const t = front(); t && !t->path.empty()) here = t->path;
    if (!here.empty() && fs_kind(here) == 1) return panels_.browse_tree(fw_address(full_path(here)));
    status_.ask_file("Browse the files inside the image", workspace_.build_root() + "/", [this](const std::string& typed) {
        if (typed.empty()) return;
        const std::string path = typed[0] == '/' || is_remote(typed) ? typed : workspace_.build_root() + "/" + typed;
        panels_.browse_tree(fw_address(path));
    });
}
void BinaryFeature::parts() { to_tab("Parts", "List the parts (SBOM) of"); }

// The file a comparison is of.
std::string BinaryFeature::program_here() {
    if (const Tab* const t = front(); t && t->view && !t->path.empty()) return t->path;
    const auto here = [](const std::string& p) { return !p.empty() && !far(p) && fs_kind(p) == 1; };
    const std::string root = workspace_.build_root();
    const BuildTask* const c = build_.run_config();
    for (const std::string& p : {docs_.front_path(), board_elf(), build_.build_program(), c ? c->elf(root) : std::string()})
        if (!p.empty() && here(path_in(root, p)) && reads(path_in(root, p))) return path_in(root, p);
    return {};
}

void BinaryFeature::with_program(const std::string& prompt, const std::string& tab) {
    const auto ask = [tab](BinView& v) {
        if (!v.tab(tab)) return v.show(tab);  // (which says why not)
        v.show(tab);
        v.host.earlier(tab, tab == "Size" ? "Compare the sizes of " + v.name + " with" : "Compare " + v.name + " with");
    };
    if (Tab* const t = front(); t && t->view) return ask(*t->view);
    if (const std::string path = program_here(); !path.empty()) return void(open(path, ask));
    const std::string elf = board_elf();
    if (!elf.empty() && !far(elf)) return status_.notify(base_of(elf) + " is not here to compare: Build makes it", 1);
    status_.ask_file(prompt, workspace_.build_root() + "/", [this, ask](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        const std::string path = typed_path(workspace_.build_root(), typed);
        if (far(path)) return "A file on another machine is not read here: copy it to this one first";
        open(path, ask);
        return {};
    });
}

void BinaryFeature::compare_ask() { with_program("Compare which image or program with an earlier build", "Compare"); }
void BinaryFeature::compare_builds() { with_program("Compare the sizes of (the newer build)", "Compare"); }
// "Compare the sizes with an earlier build…", in the Size tab.
void BinaryFeature::sizes_pick() { with_program("Compare the sizes of", "Size"); }

// "Open the file as hex" on one of these: its Hex tab, the whole file. One
// with nothing in it but its bytes, or that could not be read as what it
// says it is: the hex view, where they are typed over.
bool BinaryFeature::hex() {
    const auto whole = [](BinView& v) { v.show("Hex", {BinGoal::kWhole, 0, 0, 0}); };
    const auto raw = [](const BinView* v) {
        const BinFile* const f = v ? v->file.get() : nullptr;
        return !f || (f->bytes && f->sections.size() == 1 && f->sections[0].bytes.size() == f->bytes->size());
    };
    if (Tab* const t = front()) {
        if (raw(t->view.get()) && !t->path.empty()) return views_.hex_edit(t->path, 0), true;
        return t->view ? (whole(*t->view), true) : false;
    }
    const std::string path = docs_.front_path();
    if (!docs_.front_doc() || docs_.front_doc()->hex || !opens(path)) return false;
    // (Its tab here was opened to look, and has nothing to show that the hex view has not.)
    const bool had = tab_of(path);
    const auto bytes = [this, path, had] {
        if (const Tab* const t = tab_of(path); t && !had) docs_.close_tab(t->doc);
        views_.hex_edit(path, 0);
    };
    return open(path, [whole, raw, bytes](BinView& v) { raw(&v) ? bytes() : whole(v); }, bytes);
}

bool BinaryFeature::hex_in_front() {
    const Tab* const t = front();
    return t && t->view && t->view->front() == "Hex";
}

bool BinaryFeature::hex_go() { return hex_in_front() && front()->view->key({'a', false, 0, 0}); }

// A key of the Hex tab's own, where the cursor is.
bool BinaryFeature::hex_press(int key) {
    if (!hex_in_front()) return false;
    const Doc& d = *docs_.front_doc();
    const u64 at = d.ed.cursor(), line = d.ed.buf.line_of(at);
    return front()->view->key({key, false, static_cast<u32>(line), static_cast<u32>(at - d.ed.buf.line_start(line))});
}

bool BinaryFeature::hex_find(int key) { return hex_press(key); }
bool BinaryFeature::hex_lay() { return hex_press('o'); }
bool BinaryFeature::hex_unlay() { return hex_press('u'); }
bool BinaryFeature::hex_swap() { return hex_press('~'); }

bool BinaryFeature::bytes_at(u64 off, BytesHere* out, bool* on) {
    if (!hex_in_front()) return false;
    const Buffer& buf = docs_.front_doc()->ed.buf;
    const u64 line = buf.line_of(off);
    // (The strip of tabs and the keys are above the tab's own lines, in the page's count too.)
    return front()->view->front_tab().bytes_at(static_cast<u32>(line), static_cast<u32>(off - buf.line_start(line)), out, on);
}

// ---------------------------------------------------------------- keys and the mouse

bool BinaryFeature::key(const SDL_KeyboardEvent& k) {
    Tab* const t = front();
    if (!t || !t->view || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || !panels_.view_keys()) return false;
    BinKey b;
    b.shift = k.mod & SDL_KMOD_SHIFT;
    if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) b.key = BinKey::kEnter;
    else if (k.key == SDLK_BACKSPACE) b.key = BinKey::kBack;
    else if (k.key == SDLK_TAB) b.key = BinKey::kTab;
    else if (k.key > ' ' && k.key < 127) b.key = static_cast<int>(k.key);
    else return false;
    const Doc& d = *docs_.front_doc();
    const u64 at = d.ed.cursor(), line = d.ed.buf.line_of(at);
    b.line = static_cast<u32>(line), b.col = static_cast<u32>(at - d.ed.buf.line_start(line));
    const std::shared_ptr<Tab> keep = tabs_[t->doc];
    if (b.key == 'r' && !b.shift) {
        panels_.key_taken();
        return read(keep, {}), true;
    }
    if (!keep->view->key(b)) return false;
    panels_.key_taken();
    return true;
}

bool BinaryFeature::click(u64 offset, int clicks) {
    Tab* const t = front();
    if (!t || !t->view) return false;
    const std::shared_ptr<Tab> keep = tabs_[t->doc];
    const Buffer& buf = docs_.front_doc()->ed.buf;
    const u64 line = buf.line_of(offset), start = buf.line_start(line);
    return keep->view->click(static_cast<u32>(line), width_of(buf.text(start, offset - start)), clicks);
}

bool BinaryFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (b.button != SDL_BUTTON_LEFT) return false;
    const float density = frame_.density();
    const int x = static_cast<int>(b.x * density), y = static_cast<int>(b.y * density);
    for (const auto& [id, t] : tabs_) {
        if (!panels_.on_show(id) || !t->view) continue;
        const Tab::Hit* on = nullptr;
        for (const Tab::Hit& h : t->hits)
            if (x >= h.x && y >= h.y && x < h.x + h.w && y < h.y + h.h) on = &h;  // (the deepest: the last)
        if (!on) continue;
        const std::shared_ptr<Tab> keep = t;
        const Tab::Hit hit = *on;
        docs_.show_doc(id);
        if (hit.ref == kNone) return true;
        hit.box ? keep->view->node(hit.ref) : keep->view->block(hit.ref);
        return true;
    }
    return false;
}

bool BinaryFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    const float density = frame_.density();
    const int x = static_cast<int>(m.x * density), y = static_cast<int>(m.y * density);
    for (const auto& [id, t] : tabs_) {
        u32 over = kNone;
        std::string says;
        for (const Tab::Hit& h : t->hits) {
            if (x < h.x || y < h.y || x >= h.x + h.w || y >= h.y + h.h) continue;
            if (h.box) over = h.ref;
            else if (t->view && h.block < t->view->page().strip.blocks.size()) says = bin_block_says(t->view->page().strip.blocks[h.block], static_cast<double>(x - h.x) / h.w);
        }
        if (over != t->over || says != t->strip_says) t->over = over, t->strip_says = std::move(says), status_.redraw();
    }
    return false;  // (the text under it still sees the mouse: its pointer)
}

// ---------------------------------------------------------------- painting

namespace {

struct Painter {
    UiPaint& ui;
    const Theme& theme;
    float scale;
    float pt;     // (the words' size)
    int row;      // (and their height)
    int px;       // (a point, at least one pixel)
    bool dark;

    void ring(int x, int y, int w, int h, int by, const float* rgba) const {
        ui.rect(x - by, y - by, w + 2 * by, by, rgba), ui.rect(x - by, y + h, w + 2 * by, by, rgba);
        ui.rect(x - by, y, by, h, rgba), ui.rect(x + w, y, by, h, rgba);
    }
};

// The sections in a row, each as wide as its size, a kilobyte or more a
// band, coloured by how random it is; their names over them where they fit,
// and under them what is said of the one under the mouse.
void paint_strip(const Painter& p, const BinPage::Strip& strip, const std::string& says, int x, int y, int w, int ch, const std::function<void(int, int, int, int, u32 block)>& hit) {
    const float* const muted = p.theme.palette[kInkMuted];
    const std::vector<int> edges = bin_edges(strip.blocks, w, 4 * p.px);
    const int top = y + ch, h = ch + ch / 2;
    for (size_t i = 0; i < strip.blocks.size(); ++i) {
        const BinPage::Block& b = strip.blocks[i];
        const int bx = x + edges[i], bw = std::max(p.px, edges[i + 1] - edges[i] - p.px);
        if (!b.heat || b.heat->empty()) {
            p.ui.rect(bx, top, bw, h, muted, 0, 0.18f);  // (nothing of it in the file)
        } else {
            const std::vector<u8>& heat = *b.heat;
            const int bands = std::min<int>(static_cast<int>(heat.size()), std::max(1, bw / p.px));
            for (int k = 0; k < bands;) {
                const auto level = [&](int n) { return heat[heat.size() * static_cast<size_t>(n) / static_cast<size_t>(bands)]; };
                int to = k + 1;
                while (to < bands && level(to) == level(k)) ++to;  // (alike: one box)
                float rgba[4];
                heat_colour(level(k), p.dark, rgba);
                const int x0 = bx + bw * k / bands, x1 = bx + bw * to / bands;
                p.ui.rect(x0, top, x1 - x0, h, rgba);
                k = to;
            }
        }
        if (b.ref == strip.chosen) p.ring(bx, top, bw, h, p.px * 2, p.theme.fg);
        const int name = p.ui.text_w(b.label, p.pt, b.ref == strip.chosen);
        if (name + 4 * p.px <= bw) p.ui.text(bx, y, ch, b.label, p.pt, b.ref == strip.chosen ? p.theme.fg : muted, b.ref == strip.chosen);
        hit(bx, y, bw, top + h - y, static_cast<u32>(i));
    }
    // What the colours say, under it at the right.
    const int ly = top + h + 2 * p.px, bar = 60 * p.px, lw = p.ui.text_w("all the same", p.pt), rw = p.ui.text_w("random: packed or encrypted", p.pt);
    int lx = x + w - lw - rw - bar - 16 * p.px;
    // (What is under the mouse at the left, over the colours' where there is no room for both.)
    if (!says.empty()) {
        const bool both = x + p.ui.text_w(says, p.pt) + 16 * p.px <= lx;
        p.ui.text(x, ly, p.row, says, p.pt, p.theme.fg, false, w);
        if (!both) return;
    }
    if (lx < x) return;
    p.ui.text(lx, ly, p.row, "all the same", p.pt, muted), lx += lw + 8 * p.px;
    for (int k = 0; k < 20; ++k) {
        float rgba[4];
        heat_colour(static_cast<u8>(k * 255 / 19), p.dark, rgba);
        p.ui.rect(lx + bar * k / 20, ly + p.row / 3, bar * (k + 1) / 20 - bar * k / 20, p.row / 3, rgba);
    }
    p.ui.text(lx + bar + 8 * p.px, ly, p.row, "random: packed or encrypted", p.pt, muted);
}

// An archive member by its own name: "libc_a-printf.o", not "libc_nano.a(libc_a-printf.o)".
std::string_view member_name(std::string_view name) {
    const size_t open = name.find(".a(");
    return open != std::string_view::npos && name.ends_with(')') ? name.substr(open + 3, name.size() - open - 4) : name;
}

// A node's children as boxes, and theirs in them.
void paint_tree(const Painter& p, const SizeTree& t, u32 node, u32 over, int x, int y, int w, int h, const std::function<void(int, int, int, int, u32)>& hit) {
    const float* const tints[] = {p.theme.palette[kInkAccent], p.theme.palette[kInkAdded], p.theme.palette[kInkChanged], p.theme.palette[kInkDiagnostic + 1]};
    const SizeNode& z = t.nodes[node];
    const int head = p.row;
    p.ui.text(x, y, head, node ? t.path(node) + "  " + size_text(z.size) : std::string("Where the bytes are"), p.pt, p.theme.palette[kInkMuted], false, w);
    const int foot = p.row, mh = h - head - foot;
    if (mh < 3 * p.row) return;
    std::vector<std::pair<u32, int>> first;  // (a first-level box's tint, for its children)
    std::vector<int> ring;
    for (const SizeBox& b : size_treemap(t, node, static_cast<float>(w), static_cast<float>(mh), 2)) {
        const SizeNode& n = t.nodes[b.node];
        if (b.level == 2 && t.nodes[n.parent].kids.size() == 1) continue;  // (one box in one: nothing to say)
        int tint = 0;
        if (b.level == 1) tint = static_cast<int>(first.size()) % 4, first.push_back({b.node, tint});
        else
            for (const auto& [of, k] : first)
                if (of == n.parent) tint = k;
        const int bx = x + static_cast<int>(std::lround(b.x)), by = y + head + static_cast<int>(std::lround(b.y));
        const int bw = std::max(1, x + static_cast<int>(std::lround(b.x + b.w)) - bx - p.px), bh = std::max(1, y + head + static_cast<int>(std::lround(b.y + b.h)) - by - p.px);
        const bool quiet = n.kind == SizeNode::kFill || n.kind == SizeNode::kDiscarded || n.kind == SizeNode::kLoadCopy;
        p.ui.rect(bx, by, bw, bh, quiet ? p.theme.palette[kInkMuted] : tints[tint], 2.0f * p.scale, b.level == 1 ? 0.28f : 0.34f);
        hit(bx, by, bw, bh, b.node);
        if (b.node == over) ring = {bx, by, bw, bh};
        if (bw < 40 * p.px || bh < p.row) continue;
        const std::string name(member_name(n.name));
        const bool nested = b.level == 1 && n.kids.size() > 1 && bh > 3 * p.row;
        p.ui.text(bx + 4 * p.px, nested || bh < 2 * p.row ? by : by + (bh - p.row) / 2, p.row, b.level == 1 ? name + "  " + size_text(n.size) : name, p.pt, p.theme.fg, b.level == 1, bw - 8 * p.px);
    }
    if (!ring.empty()) p.ring(ring[0], ring[1], ring[2], ring[3], 2 * p.px, p.theme.fg);
    if (over < t.nodes.size()) {
        const SizeNode& n = t.nodes[over];
        char share[24] = "";
        if (z.size) std::snprintf(share, sizeof share, "  %.1f%%", 100.0 * static_cast<double>(n.size) / static_cast<double>(z.size));
        p.ui.text(x, y + h - foot, foot, n.name + "  " + size_text(n.size) + share + (n.why.empty() ? "" : "  pulled in by " + n.why), p.pt, p.theme.fg, false, w);
    }
}

}  // namespace

void BinaryFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale) {
    if (tabs_.empty()) return;
    for (const auto& [_, t] : tabs_) t->hits.clear();
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        const auto it = tabs_.find(v.grid.doc);
        if (it == tabs_.end() || !it->second->view) continue;
        Tab& tab = *it->second;
        const BinPage& page = tab.view->page();
        const Font& f = v.font ? *v.font : font;
        const int cw = f.cell_w(), ch = f.cell_h();
        const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw, y0 = v.y - static_cast<int>(v.origin[1]);
        const int w = v.x + v.w - x0 - cw;
        if (w < 12 * cw) continue;
        const float pt = std::clamp(f.px() / std::max(scale, 0.5f) * 0.82f, 9.0f, 14.0f);
        const Painter p{ui, theme, scale, pt, static_cast<int>(std::lround(pt * scale * 1.5f)), std::max(1, static_cast<int>(std::lround(scale))), is_dark(theme.bg)};
        ui.after(fd.popup_count);
        ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
        if (!page.strip.blocks.empty())
            if (const i64 r = v.grid.row_of(page.strip.at); r >= 0)
                paint_strip(p, page.strip, tab.strip_says, x0, y0 + static_cast<int>(r) * ch, w, ch, [&](int x, int y, int bw, int bh, u32 block) { tab.hits.push_back({x, y, bw, bh, page.strip.blocks[block].ref, false, block}); });
        if (page.tree && page.node < page.tree->nodes.size() && !page.tree->nodes[page.node].kids.empty()) {
            // (It stays in the window as the tree scrolls, under the tabs and the totals while they are seen.)
            const i64 r = v.grid.row_of(BinView::kHead + 2);
            const int top = r >= 0 ? y0 + static_cast<int>(r) * ch : v.y, h = v.y + v.h - top - ch / 2;
            const u32 columns = static_cast<u32>(w / cw);
            const bool beside = columns >= kBeside && columns * 52 / 100 >= page.tree_from;
            if ((beside || page.tree_whole) && h > 6 * ch) {
                const int mw = page.tree_whole ? w : w * 48 / 100, mx = x0 + w - mw;
                ui.rect(mx - cw, top, mw + 2 * cw, v.y + v.h - top, theme.bg);
                tab.hits.push_back({mx - cw, top, mw + 2 * cw, v.y + v.h - top, kNone, true});
                paint_tree(p, *page.tree, page.node, tab.over, mx, top, mw, h, [&](int x, int y, int bw, int bh, u32 ref) { tab.hits.push_back({x, y, bw, bh, ref, true}); });
            }
        }
        ui.unclip();
    }
}

// (The tests: the front inspector's page; "strip", "boxes": what is painted,
// by name; "click:NAME": a press on a block or a box so named; "at:NAME": the
// middle of a block as painted, for the mouse; "says": what the strip says of
// the one under it.)
std::string BinaryFeature::dump(const std::string& arg) {
    if (arg == "kept") return std::to_string(tabs_.size()) + (tabs_.size() == 1 ? " file kept" : " files kept");
    Tab* const t = front();
    if (!t) return "no inspector";
    std::string out;
    if (!t->view) return panels_.tab_text(t->doc);  // (not read yet, or why it could not be)
    const BinPage& p = t->view->page();
    if (arg == "strip") {
        const std::vector<int> edges = bin_edges(p.strip.blocks, 1000, 4);
        for (size_t i = 0; i < p.strip.blocks.size(); ++i) {
            const BinPage::Block& b = p.strip.blocks[i];
            u32 most = 0;
            if (b.heat)
                for (const u8 h : *b.heat) most = std::max<u32>(most, h);
            out += (out.empty() ? "" : " | ") + b.label + " " + std::to_string(edges[i + 1] - edges[i]) + (b.heat ? " heat " + std::to_string(most) : " zeroed") + (b.ref == p.strip.chosen ? " chosen" : "");
        }
        return out.empty() ? "no strip" : out;
    }
    if (arg == "boxes") {
        if (!p.tree) return "no treemap";
        out = p.node ? p.tree->path(p.node) : std::string("all");
        for (const SizeBox& b : size_treemap(*p.tree, p.node, 1200, 750, 1))
            out += " | " + p.tree->nodes[b.node].name + " " + std::to_string(std::lround(b.w)) + "x" + std::to_string(std::lround(b.h));
        return out;
    }
    if (arg == "says") return t->strip_says.empty() ? "nothing" : t->strip_says;
    if (arg.starts_with("at:")) {
        for (const Tab::Hit& h : t->hits)
            if (!h.box && h.block < p.strip.blocks.size() && p.strip.blocks[h.block].label == arg.substr(3))
                return std::format("{:.1f},{:.1f}", static_cast<float>(h.x + h.w / 2) / frame_.density(), static_cast<float>(h.y + h.h / 2) / frame_.density());
        return "not painted";
    }
    if (arg.starts_with("click:")) {
        const std::string want = arg.substr(6);
        const std::shared_ptr<Tab> keep = tabs_[t->doc];
        for (const BinPage::Block& b : p.strip.blocks)
            if (b.label == want) return keep->view->block(b.ref), "clicked " + want;
        if (p.tree)
            for (const SizeBox& b : size_treemap(*p.tree, p.node, 1200, 750, 2))
                if (p.tree->nodes[b.node].name == want) return keep->view->node(b.node), "clicked " + want;
        return "no " + want;
    }
    for (const char c : panels_.tab_text(t->doc)) out += c == '\n' ? "|" : c == '|' ? "\xC2\xA6" : std::string(1, c);  // (a hex row's own bars: broken ones)
    return out;
}

}  // namespace blit
