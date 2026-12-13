// The hex diff (milestone 24; hexdiff.hpp): two files' bytes compared in a
// tab, each change's rows of both in hex and as text, what is the same
// folded to a line; for two ELF files, the sections and symbols whose sizes
// changed, and the section and function each change is in.
//
// "Compare the bytes with another file…" compares the file in front with
// one chosen; and a binary file's diff in git (a file with a NUL in its
// first bytes, or an object, library or program by its name) is shown this
// way rather than as git's "Binary files differ". ]c and [c go to the next
// change and the one before.
//
// Two notebooks, and two PDFs, are compared the same way, as text: a
// notebook's cells as the percent format writes them, each code cell's
// outputs in a line under it (not the JSON's lines, nor its counts), and
// how many cells changed, were added or taken out; a PDF's text page by
// page (PDFKit's on a Mac, poppler's pdftotext elsewhere), and how many
// pages differ. "Compare with another file…" picks which by the file in
// front (a notebook, a PDF, a binary file, else their lines), and git's
// diff of a notebook or a PDF is shown so too.
#include <SDL3/SDL.h>

#include <cstring>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "appcompare.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "hexdiff.hpp"
#include "notebook.hpp"
#include "picture.h"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kHexMost = 2ull << 30;  // (bytes of each file compared, at most)

std::string leaf_of(const std::string& path) { return std::string(path_base(path)); }

bool binary_name(const std::string& rel) {
    static const char* const ext[] = {".o", ".obj", ".a", ".so", ".dylib", ".dll", ".exe", ".elf", ".axf", ".out", ".bin", ".wasm", ".class", ".pyc", ".img", ".uf2", ".dfu", ".lib"};
    const size_t slash = rel.find_last_of('/');
    const std::string leaf = rel.substr(slash == std::string::npos ? 0 : slash + 1);
    for (const char* e : ext)
        if (leaf.size() > std::strlen(e) && leaf.ends_with(e)) return true;
    return leaf.find(".so.") != std::string::npos;
}


// Of a path: which comparison suits it.
u8 diff_kind_of(const std::string& path, std::string_view head) {
    if (path.ends_with(".ipynb")) return kDiffNotebook;
    if (path.ends_with(".pdf") || path.ends_with(".PDF")) return kDiffPdf;
    if (binary_name(path) || head.find('\0') != std::string_view::npos) return kDiffBytes;
    return kDiffText;
}

u64 hash_text(std::string_view s) {
    u64 h = 0xcbf29ce484222325ull;
    for (const char c : s) h = (h ^ static_cast<u8>(c)) * 0x100000001b3ull;
    return h;
}

// (each of a list's items a line, as diff_lines compares them)
std::string key_lines(const std::vector<std::string>& items) {
    std::string out;
    char b[24];
    for (const std::string& i : items) {
        std::snprintf(b, sizeof b, "%016llx\n", static_cast<unsigned long long>(hash_text(i)));
        out += b;
    }
    return out;
}

// Of two lists: how many items changed, were added, were taken out.
void item_counts(const std::vector<std::string>& a, const std::vector<std::string>& b, u64* changed, u64* added, u64* removed) {
    *changed = *added = *removed = 0;
    for (const GitHunk& h : diff_lines(line_hashes(key_lines(a)), line_hashes(key_lines(b)))) {
        const u64 c = std::min<u64>(h.count, h.removed);
        *changed += c, *added += h.count - c, *removed += h.removed - c;
    }
}

// A notebook as text: its cells as the percent format writes them, a code
// cell's outputs in a line under it; and each cell (for counting). Empty
// bytes: none (a notebook added or taken out).
bool notebook_text(std::string_view json, std::string* text, std::vector<std::string>* cells, std::string* why) {
    if (json.empty()) return true;
    std::vector<NotebookCell> read;
    std::string script;
    if (!notebook_read(json, &read, &script)) return *why = "not a notebook", false;
    for (const NotebookCell& c : read) {
        std::string one = c.kind == "code" ? "# %%\n" : "# %% [" + c.kind + "]\n";
        one += c.source;
        if (!c.source.empty()) one += '\n';
        cells->push_back(one);  // (a cell is the same cell whatever its outputs)
        if (!c.output.empty()) one += "#> " + c.output.substr(0, c.output.find('\n')) + "\n";
        *text += one;
    }
    return true;
}

// A PDF's text, a page at a time.
bool pdf_pages(const std::string& bytes, std::vector<std::string>* pages, std::string* why) {
    if (bytes.empty()) return true;
    char err[256] = {};
    BlitPdf* pdf = blit_pdf_open(bytes.data(), bytes.size(), err, sizeof err);
    if (!pdf) return *why = err[0] ? err : "not a PDF", false;
    if (blit_pdf_locked(pdf)) {
        blit_pdf_close(pdf);
        return *why = "it is locked with a password", false;
    }
    const int n = blit_pdf_pages(pdf);
    for (int i = 0; i < n; ++i) {
        BlitPdfText t{};
        std::string page;
        if (blit_pdf_text(pdf, i, 0, &t)) {
            page = t.text ? t.text : "";
            blit_pdf_text_free(&t);
        }
        while (!page.empty() && (page.back() == '\n' || page.back() == ' ' || page.back() == '\f' || page.back() == '\r')) page.pop_back();
        pages->push_back(std::move(page));
    }
    blit_pdf_close(pdf);
    return true;
}

std::string plural(u64 n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// Two texts' unified diff, under a line that says what was compared.
HexDiffText text_diff(const std::string& head, std::string_view a, std::string_view b) {
    HexDiffText t;
    std::string body;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    if (a != b) diff_text(a, b, &body, &off, &style, &first);
    t.text = head + "\n";
    t.off.push_back(0), t.style.push_back(4);
    if (body.empty()) {
        t.text += "(the same)";
        return t;
    }
    const u32 shift = static_cast<u32>(t.text.size());
    for (size_t i = 0; i < off.size(); ++i) t.off.push_back(off[i] + shift), t.style.push_back(style[i]);
    u64 line = 1;
    for (size_t at = 0; at < body.size();) {
        if (body.compare(at, 4, "@@ -") == 0) t.hunk_lines.push_back(line);
        const size_t nl = body.find('\n', at);
        if (nl == std::string::npos) break;
        at = nl + 1, ++line;
    }
    t.text += body;
    if (!t.text.empty() && t.text.back() == '\n') t.text.pop_back();
    return t;
}

}  // namespace

struct HexDiffTab {
    std::string summary, why;
    std::vector<u64> hunk_lines;
    bool ready = false;
    char bracket = 0;  // (] or [ typed: c next)
};

struct App::HexUi {
    struct Done {
        u64 doc = 0;
        HexDiffText t;
        std::string why;
    };
    std::mutex mu;
    std::vector<Done> done;
    std::vector<std::jthread> workers;
    u32 working = 0;
};

// "Compare the bytes with another file…" (bytes) and "Compare with another
// file…" (as suits the file in front): it with one chosen.
void App::hexdiff_pick(bool bytes) {
    const Doc* d = pane_->doc;
    const std::string a = d && !d->ed.path.empty() ? (is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path)) : std::string();
    if (a.empty()) return notify("Not a file", 1);
    u8 kind = kDiffBytes;
    if (!bytes) {
        std::string head;
        if (!is_remote(a)) fs_read(a, &head, 8000);
        kind = diff_kind_of(a, head);
    }
    // (from the file's own folder)
    const size_t slash = a.find_last_of('/');
    const std::string from = is_remote(a) || slash == std::string::npos ? std::string() : a.substr(0, slash + 1);
    find_choose(kFindOpen, std::string(bytes ? "Compare the bytes of " : "Compare ") + leaf_of(a) + " with", from, [this, a, kind](const std::string& chosen) {
        if (chosen.empty()) return;
        const std::string b = is_remote(chosen) ? chosen : full_path(chosen);
        HexSide sa, sb;
        sa.path = a, sa.name = leaf_of(a);
        sb.path = b, sb.name = leaf_of(b) == sa.name ? "B" : leaf_of(b);
        // (the title first: the arguments' order is the compiler's)
        Doc& tab = hexdiff_tab(sa.name + " \xE2\x87\x84 " + sb.name + (kind == kDiffBytes ? " (bytes)" : ""));
        hexdiff_run(tab, std::move(sa), std::move(sb), kind);
    });
}

// Two files compared as suits the first (blit --diff, a folder compare's
// Enter): the tab's document. Names given are shown in place of the files'.
u64 App::hexdiff_files(const std::string& a, const std::string& b, std::string name_a, std::string name_b) {
    std::string head;
    if (!is_remote(a)) fs_read(a, &head, 8000);
    const u8 kind = diff_kind_of(a, head);
    HexSide sa, sb;
    sa.path = a, sa.name = name_a.empty() ? leaf_of(a) : std::move(name_a);
    sb.path = b, sb.name = name_b.empty() ? leaf_of(b) : std::move(name_b);
    if (sb.name == sa.name) sb.name += " (B)";
    Doc& tab = hexdiff_tab(sa.name + " \xE2\x87\x84 " + sb.name + (kind == kDiffBytes ? " (bytes)" : ""));
    const u64 id = tab.id;
    hexdiff_run(tab, std::move(sa), std::move(sb), kind);
    return id;
}

// A tab for a hex diff of that title (the one open, made again).
Doc& App::hexdiff_tab(const std::string& title) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->hexdiff && p->docs[i]->title == title) {
                focus_pane(p.get());
                tab_show(i);
                panel_focus(false);
                return *p->docs[i];
            }
    u64 id = 0;
    Doc* d = debug_tab(id, title.c_str());
    return *d;
}

// The two read (where they were not given) and compared, on a worker: as
// bytes, notebooks, PDFs or lines (kind).
void App::hexdiff_run(Doc& d, HexSide a, HexSide b, u8 kind) {
    if (!hex_ui_) hex_ui_ = std::make_shared<HexUi>();
    std::shared_ptr<HexUi> ui = hex_ui_;
    d.hexdiff = std::make_shared<HexDiffTab>();
    debug_tab_fill(d, a.name + " \xE2\x87\x84 " + b.name + "  \xC2\xB7 comparing\xE2\x80\xA6", {0}, {4}, 0, 0);
    ++ui->working;
    const u64 doc = d.id;
    std::erase_if(ui->workers, [](std::jthread& th) { return !th.joinable(); });
    ui->workers.emplace_back([ui, doc, kind, sa = std::move(a), sb = std::move(b)](std::stop_token stop) mutable {
        HexUi::Done done;
        done.doc = doc;
        for (HexSide* s : {&sa, &sb})
            if (!s->have && done.why.empty()) {
                std::string why;
                if (!fs_read_whole(s->path, &s->bytes, &why, kHexMost, stop)) done.why = s->name + ": " + (why.empty() ? std::string("it could not be read") : why);
            }
        const std::string names = sa.name + " \xE2\x87\x84 " + sb.name + "  \xC2\xB7 ";
        if (!done.why.empty()) {
        } else if (kind == kDiffNotebook) {
            std::string ta, tb, why;
            std::vector<std::string> ca, cb;
            if (!notebook_text(sa.bytes, &ta, &ca, &why)) done.why = sa.name + ": " + why;
            else if (!notebook_text(sb.bytes, &tb, &cb, &why)) done.why = sb.name + ": " + why;
            else {
                u64 changed = 0, added = 0, removed = 0;
                item_counts(ca, cb, &changed, &added, &removed);
                const std::string said = std::to_string(ca.size()) + " cells \xE2\x86\x92 " + std::to_string(cb.size()) + "  \xC2\xB7 " + std::to_string(changed) + " changed, " +
                                         std::to_string(added) + " added, " + std::to_string(removed) + " taken out";
                done.t = text_diff(names + said, ta, tb);
                done.t.summary = said;
            }
        } else if (kind == kDiffPdf) {
            std::vector<std::string> pa, pb;
            std::string why;
            if (!pdf_pages(sa.bytes, &pa, &why)) done.why = sa.name + ": " + why;
            else if (!pdf_pages(sb.bytes, &pb, &why)) done.why = sb.name + ": " + why;
            else {
                auto whole = [](const std::vector<std::string>& pages) {
                    std::string t;
                    for (size_t i = 0; i < pages.size(); ++i) t += "\xE2\x94\x80\xE2\x94\x80 page " + std::to_string(i + 1) + " \xE2\x94\x80\xE2\x94\x80\n" + pages[i] + "\n";
                    return t;
                };
                u64 changed = 0, added = 0, removed = 0;
                item_counts(pa, pb, &changed, &added, &removed);
                const std::string said = plural(pa.size(), "page", "pages") + " \xE2\x86\x92 " + std::to_string(pb.size()) + "  \xC2\xB7 " + std::to_string(changed) + " changed, " +
                                         std::to_string(added) + " added, " + std::to_string(removed) + " taken out";
                done.t = text_diff(names + said, whole(pa), whole(pb));
                done.t.summary = said;
            }
        } else if (kind == kDiffText) {
            done.t = text_diff(names + "their lines", sa.bytes, sb.bytes);
            done.t.summary = plural(done.t.hunk_lines.size(), "change", "changes");
        } else {
            const std::vector<HexHunk> hunks = hex_diff(sa.bytes, sb.bytes, stop);
            if (stop.stop_requested()) return;
            done.t = hex_diff_lay(sa.bytes, sb.bytes, hunks, sa.name, sb.name);
        }
        std::lock_guard lock(ui->mu);
        ui->done.push_back(std::move(done));
        post_wake(Wake::kWorkbench);
    });
}

bool App::hexdiff_busy() const { return hex_ui_ && hex_ui_->working; }

void App::hexdiff_done() {
    if (!hex_ui_) return;
    HexUi& ui = *hex_ui_;
    std::vector<HexUi::Done> done;
    {
        std::lock_guard lock(ui.mu);
        done.swap(ui.done);
    }
    for (HexUi::Done& x : done) {
        ui.working = ui.working ? ui.working - 1 : 0;
        Doc* d = find_doc(x.doc);
        if (!d || !d->hexdiff) continue;
        HexDiffTab& t = *d->hexdiff;
        t.ready = true;
        t.why = x.why;
        if (!x.why.empty()) {
            t.summary = x.why;
            debug_tab_fill(*d, x.why, {0}, {3}, 0, 0);
            continue;
        }
        t.summary = x.t.summary;
        t.hunk_lines = x.t.hunk_lines;
        // (the cursor on the first change)
        debug_tab_fill(*d, std::move(x.t.text), std::move(x.t.off), std::move(x.t.style), t.hunk_lines.empty() ? 0 : static_cast<i64>(t.hunk_lines[0]), 0);
    }
    std::erase_if(ui.workers, [](std::jthread& th) { return !th.joinable(); });
}

bool App::hexdiff_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->hexdiff || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    HexDiffTab& t = *d->hexdiff;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (!shift && (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET)) {
        t.bracket = k.key == SDLK_RIGHTBRACKET ? ']' : '[';
        term_drop_text_ = true;
        return true;
    }
    const char bracket = t.bracket;
    t.bracket = 0;
    if (!bracket || shift || k.key != SDLK_C) return false;
    term_drop_text_ = true;
    if (t.hunk_lines.empty()) return notify(t.ready ? "No changes" : "Still comparing"), true;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    u64 to = ~0ull;
    if (bracket == ']') {
        for (const u64 h : t.hunk_lines)
            if (h > line) {
                to = h;
                break;
            }
    } else {
        for (auto it = t.hunk_lines.rbegin(); it != t.hunk_lines.rend(); ++it)
            if (*it < line) {
                to = *it;
                break;
            }
    }
    if (to == ~0ull) return notify(bracket == ']' ? "The last change" : "The first change"), true;
    d->ed.move_to(d->ed.buf.line_start(to), false);
    scroll_to_cursor();
    dirty_ = true;
    return true;
}

// A binary file's diff in git, as a hex diff (a notebook's or a PDF's, as
// theirs): the version at the commit (or the index's) got with git show,
// against the file (or the index's). False where the file is text, or it
// is not a file's diff.
bool App::git_binary_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel, const std::string& root) {
    if (rel.empty() || root.empty() || args.empty() || args[0] != "diff") return false;
    const std::string file = root + "/" + rel;
    std::string head;
    if (!is_remote(root)) fs_read(file, &head, 8000);
    const u8 kind_of = diff_kind_of(rel, head);
    if (kind_of == kDiffText) return false;
    std::string old_rev;
    if (kind == gitui::kViewStaged) {
        old_rev = "HEAD";
    } else if (kind == gitui::kViewOther) {
        const auto dd = std::ranges::find(args, std::string("--"));
        if (dd == args.begin() || dd == args.end() || (dd - 1)->starts_with("-") || (dd - 1)->find("..") != std::string::npos) return false;
        old_rev = *(dd - 1);
    }
    Doc& d = hexdiff_tab(title);
    d.hexdiff = std::make_shared<HexDiffTab>();
    debug_tab_fill(d, title + "  \xC2\xB7 reading\xE2\x80\xA6", {0}, {4}, 0, 0);
    HexWait& w = hex_waits_[d.id];
    w = {};
    w.kind = kind_of;
    w.a.name = old_rev.empty() ? "index" : old_rev.size() == 40 ? old_rev.substr(0, 10) : old_rev;
    w.a.have = true;
    git_->text(d.id, {"show", old_rev + ":" + rel}, {});
    ++w.waiting;
    if (kind == gitui::kViewStaged) {
        w.b.name = "staged", w.b.have = true;
        git_->text(d.id, {"show", ":" + rel}, {});
        ++w.waiting;
    } else {
        w.b.name = "now", w.b.path = file;
    }
    dirty_ = true;
    return true;
}

// (git show's answer for such a tab: the version's bytes; none where the
// file is not in that version, as for one added or taken out)
bool App::git_binary_text(u64 doc, bool ok, std::string text) {
    const auto it = hex_waits_.find(doc);
    if (it == hex_waits_.end()) return false;
    HexWait& w = it->second;
    HexSide& s = w.got++ == 0 ? w.a : w.b;
    if (ok) s.bytes = std::move(text);
    else s.name += " (none)";
    if (--w.waiting == 0) {
        Doc* d = find_doc(doc);
        if (d && d->hexdiff) hexdiff_run(*d, std::move(w.a), std::move(w.b), w.kind);
        hex_waits_.erase(it);
    }
    return true;
}

// (The tests: the hex diff in front: what it found, the changes' count, the cursor's line.)
std::string App::hexdiff_dump() {
    const Doc* d = pane_->doc;
    if (!d || !d->hexdiff) return "no hex diff";
    const HexDiffTab& t = *d->hexdiff;
    if (!t.ready) return "comparing";
    const Editor& ed = d->ed;
    const u64 at = ed.buf.line_of(ed.cursor());
    const u64 b = ed.buf.line_start(at);
    return t.summary + " | at: " + ed.buf.text(b, ed.line_end(at) - b);
}

namespace {

bool local_dir(const std::string& p) { return !is_remote(p) && fs_kind(p) == 2; }

}  // namespace

// blit --diff A B and blit --merge LOCAL REMOTE BASE MERGED (and git
// difftool -d's two folders): the tab made, whose closing ends the wait
// (0: none made).
u64 App::compare_open(const std::string& how, const std::vector<std::string>& files) {
    if (how == "diff" && (files.size() == 2 || files.size() == 3)) {
        if (local_dir(files[0]) && local_dir(files[1])) return folder_cmp().compare(files[0], files[1]);
        // (git difftool's temporary files: the file's own name for both sides, where git gives it: blit --diff "$LOCAL" "$REMOTE" "$MERGED")
        const std::string name = files.size() == 3 ? leaf_of(files[2]) : std::string();
        return hexdiff_files(files[0], files[1], name.empty() ? std::string() : name + " (A)", name.empty() ? std::string() : name + " (B)");
    }
    if (how == "merge" && files.size() == 4) return merge_files(files[0], files[1], files[2], files[3]);
    notify("blit --diff takes two files or folders; blit --merge takes LOCAL REMOTE BASE MERGED", 1);
    return 0;
}

}  // namespace blit
