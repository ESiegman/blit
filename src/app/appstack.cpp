// "Show the stack depth" (milestone 18): GCC's -fcallgraph-info=su call
// graphs and -fstack-usage files under the firmware's build folder read on
// a worker into a tree (stackdepth.hpp): each entry point with its
// worst-case depth, opened along the path that reaches it, what cannot be
// bounded said beside it. Enter goes to a function, Tab opens or shuts it,
// / filters by name.
#include <algorithm>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include "appstack.hpp"
#include "build.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "stackdepth.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

struct StackFeature::StackUi {
    std::mutex mu;
    bool done = false;  // (mu: the worker's result is in)
    std::shared_ptr<StackGraph> got;
    std::string why;
    // (The stack the linker gave, from the ELF's symbols (0 not found), and
    // whether exceptions stack the FPU's registers too: a hard-float ELF.)
    u64 stack_size = 0;
    bool fpu = false;
    size_t files_ci = 0, files_su = 0;
    std::jthread th;
    // The view.
    std::shared_ptr<StackGraph> graph;
    std::string dir;
    size_t ci = 0, su = 0;
    u64 doc = 0;
    std::set<std::string> open;  // (paths of titles, "/"-joined: a function opened where it is called from)
    std::string filter;
    struct Line {
        u32 fn = ~0u;
        std::string path;
    };
    std::vector<Line> lines;
    bool finished = false;  // (stack_done has taken the worker's result)
    ~StackUi() {  // (its own thread may hold it last, for a moment: then it is let go)
        if (th.joinable() && th.get_id() == std::this_thread::get_id()) th.detach();
    }
};

namespace {

constexpr u32 kNoFn = ~0u;

// The stack the linker gave the program: CubeMX's _Min_Stack_Size (an
// absolute symbol), a stack size another script names, else the stack
// section's ends (CMSIS's __StackTop and __StackLimit, _estack and
// _sstack); 0 when none says. fpu: an Arm ELF of the hard-float ABI
// (e_flags' EF_ARM_ABI_FLOAT_HARD, 0x400), whose exceptions stack the
// FPU's registers too.
u64 elf_stack_size(const Elf& e, bool* fpu) {
    const std::string_view b = e.bytes();
    *fpu = e.machine() == 40 && !e.wide() && e.little() && b.size() >= 0x28 && (static_cast<u8>(b[0x25]) & 0x04);
    auto find = [&](std::string_view name, u64* v) {
        for (const auto* list : {&e.absolutes(), &e.symbols()})
            for (const ElfSymbol& y : *list)
                if (y.name == name) return *v = y.value, true;
        return false;
    };
    u64 v = 0, lo = 0;
    for (const char* n : {"_Min_Stack_Size", "__stack_size__", "__STACK_SIZE", "_stack_size", "__stack_size", "_Stack_Size"})
        if (find(n, &v) && v) return v;
    if (find("__StackTop", &v) && find("__StackLimit", &lo) && v > lo) return v - lo;
    if (find("_estack", &v) && find("_sstack", &lo) && v > lo) return v - lo;
    return 0;
}

std::string bytes_words(u64 n) { return std::to_string(n) + " B"; }

// The .ci and .su files under a folder (not .git's; ten levels at most).
void gather(const std::string& dir, int depth, std::vector<std::string>* ci, std::vector<std::string>* su, size_t* seen) {
    if (depth > 10 || *seen > 200'000) return;
    for (const FsEntry& e : fs_list(dir)) {
        ++*seen;
        if (e.dir) {
            if (e.name == ".git" || e.name == "node_modules" || e.name == ".blit") continue;
            gather(dir + "/" + e.name, depth + 1, ci, su, seen);
        } else if (e.name.ends_with(".ci")) {
            ci->push_back(dir + "/" + e.name);
        } else if (e.name.ends_with(".su")) {
            su->push_back(dir + "/" + e.name);
        }
    }
}

}  // namespace

void StackFeature::show() {
    if (ui_ && !ui_->done && ui_->th.joinable()) return status_.notify("The stack depth is being read already");
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.run_config();
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("The stack depth is read from a build on this machine: open its folder", 1);
    std::string elf = c ? (!c->board.elf.empty() ? c->board.elf : c->program) : std::string();
    if (!elf.empty() && elf[0] != '/') elf = root + "/" + elf;
    // (The ELF's folder, where the build put it; the folder's build/, else the folder.)
    std::string dir = !elf.empty() && fs_kind(elf) == 1 ? parent_of(elf) : std::string();
    if (dir.empty() || dir == root) dir = fs_kind(root + "/build") == 2 ? root + "/build" : root;
    auto ui = std::make_shared<StackUi>();
    if (ui_) ui->doc = ui_->doc;
    ui_ = ui;
    ui->dir = dir;
    status_.notify("Reading the stack usage under " + dir + "\xE2\x80\xA6");
    ui->th = std::jthread([ui, dir, root, elf] {
        u64 stack_size = 0;
        bool fpu = false;
        if (!elf.empty() && fs_kind(elf) == 1) {
            std::string why_elf;
            if (const std::shared_ptr<const Elf> e = Elf::read_file(elf, &why_elf)) stack_size = elf_stack_size(*e, &fpu);
        }
        std::vector<std::string> ci, su;
        size_t seen = 0;
        gather(dir, 0, &ci, &su, &seen);
        if (ci.empty() && su.empty() && dir != root) gather(root, 0, &ci, &su, &seen);
        auto g = std::make_shared<StackGraph>();
        std::string why;
        for (const std::string& f : ci) {
            std::string text;
            if (fs_read(f, &text, 64u << 20)) g->add_ci(text, parent_of(f));
        }
        for (const std::string& f : su) {
            std::string text;
            if (fs_read(f, &text, 64u << 20)) g->add_su(text, parent_of(f));
        }
        g->solve();
        if (ci.empty() && su.empty() && !is_remote(dir) && files_under(dir, {".o", ".obj"}, 8, 1).empty())
            why = "Nothing is built under " + dir + " yet: build it first (with -fstack-usage, and GCC's -fcallgraph-info=su, it writes each function's frame and calls)";
        else if (ci.empty() && su.empty()) why = "No stack usage files (.su, .ci) under " + dir + ": compile with -fstack-usage (GCC's or clang's) for each function's frame, and GCC's -fcallgraph-info=su (GCC 10 on; clang has none) for the calls between them";
        std::lock_guard l(ui->mu);
        ui->got = std::move(g);
        ui->why = std::move(why);
        ui->files_ci = ci.size(), ui->files_su = su.size();
        ui->stack_size = stack_size, ui->fpu = fpu;
        ui->done = true;
        post_wake(Wake::kStack);
    });
}

void StackFeature::done() {
    if (!ui_) return;
    StackUi& ui = *ui_;
    {
        std::lock_guard l(ui.mu);
        if (!ui.done || !ui.got) return;
        ui.graph = std::move(ui.got);
        ui.ci = ui.files_ci, ui.su = ui.files_su;
    }
    if (ui.th.joinable()) ui.th.join();
    ui.finished = true;
    status_.unnotify("Reading the stack usage under " + ui.dir + "\xE2\x80\xA6");
    if (!ui.why.empty()) return status_.notify(ui.why, 1);
    // (The worst entry opened along its worst path.)
    ui.open.clear();
    const std::vector<u32> entries = ui.graph->entries();
    if (!entries.empty()) {
        std::string path;
        for (u32 f = entries[0]; f != kNoFn && ui.graph->fns()[f].worst != kNoFn; f = ui.graph->fns()[f].worst) {
            path += (path.empty() ? "" : "/") + ui.graph->fns()[f].title;
            ui.open.insert(path);
        }
    }
    panels_.view_open(&ui.doc, "Stack depth");
    fill(0);
}

bool StackFeature::busy() const { return ui_ && !ui_->finished; }

void StackFeature::fill(i64 at) {
    StackUi& ui = *ui_;
    if (!panels_.tab_open(ui.doc) || !ui.graph) return;
    const StackGraph& g = *ui.graph;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    ui.lines.clear();
    auto line = [&](u32 fn, const std::string& path) { add("\n", 0), ui.lines.push_back({fn, path}); };
    const std::vector<u32> entries = g.entries();
    std::string head;
    if (g.has_calls() && !entries.empty()) {
        const StackFn& top = g.fns()[entries[0]];
        head = "Worst stack depth: " + top.name + " " + bytes_words(top.depth);
        // (Recursion, or a frame of no bound, below it: the depth is at
        // least that, and what makes it unbounded named.)
        if (top.flags & (StackGraph::kRecursive | StackGraph::kDynamic)) {
            std::vector<std::string> why;
            for (u32 i = 0; i < g.fns().size() && why.size() < 3; ++i) {
                const StackFn& f = g.fns()[i];
                if (std::ranges::find(f.calls, i) != f.calls.end()) why.push_back("recursion in " + f.name);
                else if (f.dynamic && !f.bounded) why.push_back("a frame of no bound in " + f.name);
            }
            if ((top.flags & StackGraph::kRecursive) && std::ranges::none_of(why, [](const std::string& w) { return w.starts_with("recursion"); })) why.push_back("recursion");
            const bool unbounded = (top.flags & StackGraph::kRecursive) || std::ranges::any_of(why, [](const std::string& w) { return w.starts_with("a frame"); });
            if (unbounded) {
                head = "Worst stack depth: " + top.name + " \xE2\x89\xA5 " + bytes_words(top.depth) + ", unbounded (";
                for (size_t k = 0; k < why.size(); ++k) head += (k ? ", " : "") + why[k];
                head += ")";
            }
        }
        // (Whether the stack is big enough: main, an interrupt on top.)
        if (const std::string budget = stack_budget_words(stack_budget(g, ui.stack_size, ui.fpu)); !budget.empty()) head += " \xC2\xB7 stack: " + budget;
    } else {
        head = "Stack frames";
    }
    size_t known = 0;
    for (const StackFn& f : g.fns()) known += f.known;
    head += " \xC2\xB7 " + std::to_string(known) + " functions from " + (ui.ci ? std::to_string(ui.ci) + " call graphs" : std::to_string(ui.su) + " stack usage files");
    if (!ui.filter.empty()) head += " \xC2\xB7 \"" + ui.filter + "\"";
    add(head, 0), line(kNoFn, {});
    add(g.has_calls() ? "Enter goes to the function \xC2\xB7 Tab opens or shuts \xC2\xB7 / filters" : "No call graphs: frames alone (compile with -fcallgraph-info=su for depths) \xC2\xB7 Enter goes to the function \xC2\xB7 / filters", 4),
        line(kNoFn, {});
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const std::string f = lower(ui.filter);
    auto row = [&](u32 i, int depth, const std::string& path, bool kids, bool opened, bool cycle) {
        const StackFn& fn = g.fns()[i];
        std::string r(static_cast<size_t>(depth) * 2, ' ');
        r += cycle ? "\xE2\x86\xBB " : !kids ? "  " : opened ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ";
        if (fn.title == "__indirect_call") {
            add(r + "(a call through a pointer: not followed)", 4), line(i, path);
            return;
        }
        if (!fn.known && fn.calls.empty()) {
            add(r + fn.name + "  (no stack data)", 4), line(i, path);
            return;
        }
        add(r + fn.name, 0);
        if (cycle) {
            add("  (recursion: unbounded)", 3), line(i, path);
            return;
        }
        add("  " + bytes_words(g.has_calls() ? fn.depth : fn.frame), 3);
        if (g.has_calls()) add("  (frame " + bytes_words(fn.frame) + (fn.dynamic ? fn.bounded ? ", dynamic, bounded" : ", dynamic" : "") + ")", 4);
        else if (fn.dynamic) add(fn.bounded ? "  dynamic, bounded" : "  dynamic", 4);
        if (const std::string w = g.flag_words(fn.flags); g.has_calls() && !w.empty()) add("  " + w, 3);
        line(i, path);
    };
    std::function<void(u32, int, const std::string&, std::vector<u32>&)> walk = [&](u32 i, int depth, const std::string& path, std::vector<u32>& stack) {
        const bool opened = ui.open.contains(path);
        const std::vector<u32> kids = g.callees(i);
        row(i, depth, path, !kids.empty(), opened, false);
        if (!opened) return;
        stack.push_back(i);
        for (const u32 k : kids) {
            const std::string p = path + "/" + g.fns()[k].title;
            if (std::ranges::find(stack, k) != stack.end()) row(k, depth + 1, p, false, false, true);
            else walk(k, depth + 1, p, stack);
        }
        stack.pop_back();
    };
    if (g.has_calls()) {
        for (const u32 e : entries) {
            if (!f.empty() && lower(g.fns()[e].name).find(f) == std::string::npos) {
                // (Under a filter: an entry whose tree has a match, opened to it.)
                continue;
            }
            std::vector<u32> stack;
            walk(e, 0, g.fns()[e].title, stack);
        }
        if (!f.empty()) {
            // (Functions that match and are not entries: each with its depth, its callers named.)
            for (u32 i = 0; i < g.fns().size(); ++i) {
                const StackFn& fn = g.fns()[i];
                if (!fn.known || !fn.called || lower(fn.name).find(f) == std::string::npos) continue;
                std::vector<u32> stack;
                walk(i, 0, fn.title, stack);
            }
        }
    } else {
        std::vector<u32> all;
        for (u32 i = 0; i < g.fns().size(); ++i)
            if (g.fns()[i].known && (f.empty() || lower(g.fns()[i].name).find(f) != std::string::npos)) all.push_back(i);
        std::ranges::stable_sort(all, [&](u32 a, u32 b) { return g.fns()[a].frame > g.fns()[b].frame; });
        for (const u32 i : all) row(i, 0, g.fns()[i].title, false, false, false);
    }
    if (!text.empty() && text.back() == '\n') text.pop_back(), ui.lines.pop_back();
    panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), at, 0);
}

bool StackFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !panels_.tab_in_front(ui_->doc) || !ui_->graph) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (!panels_.view_keys()) return false;
    StackUi& ui = *ui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 at = docs_.front_cursor_line();
    if (at >= ui.lines.size()) return false;
    const StackUi::Line ln = ui.lines[at];
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        panels_.key_taken();
        if (ln.fn == kNoFn) return true;
        const StackFn& f = ui.graph->fns()[ln.fn];
        if (f.file.empty() || !f.line || f.file.starts_with('<')) return status_.notify(f.name + ": no source is known for it"), true;
        // (Its path as the compiler had it, "build/x/../src/a.c", made plain.)
        auto plain = [](const std::string& p) {
            std::vector<std::string> parts;
            for (size_t i = 0; i <= p.size();) {
                const size_t e = std::min(p.find('/', i), p.size());
                const std::string part = p.substr(i, e - i);
                if (part == "..") {
                    if (!parts.empty() && parts.back() != ".." && !parts.back().empty()) parts.pop_back();
                    else parts.push_back(part);
                } else if (part != "." && !(part.empty() && !parts.empty())) {
                    parts.push_back(part);
                }
                i = e + 1;
            }
            std::string out;
            for (size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
            return out.empty() ? std::string("/") : out;
        };
        // (A relative path: from where the compiler ran, the file's folder or one above it, else the project's.)
        std::string path;
        if (f.file[0] == '/') {
            path = plain(f.file);
        } else {
            for (std::string d = f.dir; !d.empty() && path.empty(); d = d == "/" ? std::string() : parent_of(d)) {
                if (fs_kind(plain(d + "/" + f.file)) == 1) path = plain(d + "/" + f.file);
                if (d.size() <= workspace_.build_root().size()) break;
            }
            if (path.empty()) path = plain(workspace_.build_root() + "/" + f.file);
        }
        docs_.open_at(path, f.line - 1, f.col ? f.col - 1 : 0);
        return true;
    }
    if (k.key == SDLK_TAB && !shift) {
        panels_.key_taken();
        if (ln.fn == kNoFn || ui.graph->fns()[ln.fn].calls.empty()) return true;
        if (!ui.open.erase(ln.path)) ui.open.insert(ln.path);
        fill(static_cast<i64>(at));
        return true;
    }
    if (k.key == SDLK_SLASH && !shift) {
        panels_.key_taken();
        status_.ask("Filter the functions by name (nothing: all)", ui.filter, [this](const std::string& typed) {
            if (!ui_) return;
            ui_->filter = typed;
            fill(0);
        });
        return true;
    }
    return false;
}

std::string StackFeature::dump() {
    if (!ui_ || !ui_->doc) return "no stack depth";
    if (!panels_.tab_open(ui_->doc)) return "no stack depth";
    std::string out = panels_.tab_text(ui_->doc);
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

std::shared_ptr<const StackGraph> StackFeature::graph() const { return ui_ ? ui_->graph : nullptr; }

}  // namespace blit
