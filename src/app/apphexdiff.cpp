// The hex diff (milestone 24; hexdiff.hpp): two files' bytes compared in a
// tab, each change's rows of both in hex and as text, what is the same
// folded to a line; for two programs, libraries or object files, the sections
// whose sizes changed and the symbols that changed.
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
#include <memory>

#include "apphexdiff.hpp"
#include "doc.hpp"
#include "fnv.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "vcs.hpp"
#include "hexdiff.hpp"
#include "imagetabs.hpp"
#include "lfs.hpp"
#include "notebook.hpp"
#include "picture.h"
#include "remote.hpp"
#include "texdata.hpp"

namespace blit {

// Two texts as a unified diff (apphistory.cpp).
void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);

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

// A picture by its name, as Git's diffs have it (not an array: its numbers
// are not a picture's), and not a Git LFS pointer that stands for one.
bool picture_file(const std::string& path) {
    if (!ImageTabs::is_picture_path(path) && (!texture_path(path) || path.ends_with(".npy"))) return false;
    LfsPointer pointer;
    return is_remote(path) || !lfs_pointer_here(path, &pointer);
}

u64 hash_text(std::string_view s) {
    return fnv1a(s);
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
bool pdf_pages(const std::string& bytes, std::vector<std::string>* pages, std::string* why, std::stop_token stop) {
    if (bytes.empty()) return true;
    char err[256] = {};
    BlitPdf* pdf = blit_pdf_open(bytes.data(), bytes.size(), err, sizeof err);
    if (!pdf) return *why = err[0] ? err : "not a PDF", false;
    if (blit_pdf_locked(pdf)) {
        blit_pdf_close(pdf);
        return *why = "it is locked with a password", false;
    }
    blit_pdf_stop_when(pdf, [](void* with) { return static_cast<int>(static_cast<std::stop_token*>(with)->stop_requested()); }, &stop);
    const int n = blit_pdf_pages(pdf);
    for (int i = 0; i < n && !stop.stop_requested(); ++i) {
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
    std::stop_source work;  // the worker that compares the two (none: nothing to stop)
    // What git show is still to give (git_view), then what is compared.
    HexSide a, b;
    int waiting = 0;
    HexDiffTab() : work(std::nostopstate) {}
    HexDiffTab(const HexDiffTab&) = delete;
    HexDiffTab& operator=(const HexDiffTab&) = delete;
    ~HexDiffTab() { work.request_stop(); }  // (closed, or asked for again: nobody waits for it)
};

// "Compare the bytes with another file…" (bytes) and "Compare with another
// file…" (as suits the two): the one in front with one chosen.
void HexDiffFeature::pick(bool bytes) {
    const Doc* d = docs_.front_doc();
    const std::string a = d && !d->file().empty() ? (is_remote(d->file()) ? d->file() : full_path(d->file())) : std::string();
    if (a.empty()) return status_.notify("Not a file", 1);
    // (from the file's own folder)
    const size_t slash = a.find_last_of('/');
    const std::string from = is_remote(a) || slash == std::string::npos ? std::string() : a.substr(0, slash + 1);
    status_.ask_file(std::string(bytes ? "Compare the bytes of " : "Compare ") + leaf_of(a) + " with", from, [this, a, bytes](const std::string& chosen) {
        if (chosen.empty()) return;
        const std::string b = is_remote(chosen) ? chosen : full_path(chosen), name = leaf_of(b);
        compare(a, b, leaf_of(a), name == leaf_of(a) ? "B" : name, bytes);
    });
}

// Two files compared as suits them (blit --diff, a folder compare's
// Enter): the tab's document. Names given are shown in place of the files'.
u64 HexDiffFeature::files(const std::string& a, const std::string& b, std::string name_a, std::string name_b) {
    if (name_a.empty()) name_a = leaf_of(a);
    if (name_b.empty()) name_b = leaf_of(b);
    if (name_b == name_a) name_b += " (B)";
    return compare(a, b, std::move(name_a), std::move(name_b), false);
}

u64 HexDiffFeature::compare(const std::string& a, const std::string& b, std::string name_a, std::string name_b, bool bytes) {
    u8 kind = kDiffBytes;
    if (!bytes) {
        if (picture_file(a) && picture_file(b)) return pictures(a, b, name_a, name_b);
        std::string head;
        if (!is_remote(a)) fs_read(a, &head, 8000);
        kind = diff_kind_of(a, head);
    }
    HexSide sa, sb;
    sa.path = a, sa.name = std::move(name_a);
    sb.path = b, sb.name = std::move(name_b);
    // (the title first: the arguments' order is the compiler's)
    Doc& tab = tab_for(sa.name + " \xE2\x87\x84 " + sb.name + (kind == kDiffBytes ? " (bytes)" : ""));
    const u64 id = tab.id;
    run(tab, std::move(sa), std::move(sb), kind);
    return id;
}

// Two pictures, side by side in the picture compare (the tab open on these
// two, made again).
u64 HexDiffFeature::pictures(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b) {
    const std::string title = name_a + " \xE2\x87\x84 " + name_b;
    Doc* d = layout_.tab_titled(title, [](const Doc& o) { return o.image && ImageTabs::is_data(*o.image); });
    if (!d) {
        d = docs_.new_doc();
        d->title = title;
        d->read_only = true;
        docs_.show_doc(d->id);
        panels_.panel_focus(false);
    }
    d->image = views_.picture_compare(a, b, name_a, name_b);
    ImageTabs::beside(*d->image);
    status_.redraw();
    return d->id;
}

// A tab for a hex diff of that title (the one open, made again).
Doc& HexDiffFeature::tab_for(const std::string& title) {
    if (Doc* d = layout_.tab_titled(title, [](const Doc& o) { return o.hexdiff != nullptr; })) return *d;
    u64 id = 0;
    Doc* d = panels_.view_open(&id, title.c_str());
    return *d;
}

// The two read (where they were not given) and compared, on a worker: as
// bytes, notebooks, PDFs or lines (kind).
void HexDiffFeature::run(Doc& d, HexSide a, HexSide b, u8 kind) {
    d.hexdiff = std::make_shared<HexDiffTab>();
    panels_.view_fill(d.id, a.name + " \xE2\x87\x84 " + b.name + "  \xC2\xB7 comparing\xE2\x80\xA6", {0}, {4}, 0, 0);
    ++working_;
    d.hexdiff->work = tasks_.job([this, doc = d.id, of = std::weak_ptr(d.hexdiff), kind, sa = std::move(a), sb = std::move(b)](std::stop_token stop) mutable -> std::function<void()> {
        struct {
            HexDiffText t;
            std::string why;
        } done;
        for (HexSide* s : {&sa, &sb})
            if (!s->have && done.why.empty()) {
                std::string why;
                if (fs_read_whole(s->path, &s->bytes, &why, kHexMost, stop)) continue;
                if (s->may_miss && fs_missing(s->path)) s->bytes.clear(), s->name += " (none)";
                else done.why = s->name + ": " + (why.empty() ? std::string("it could not be read") : why);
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
            if (!pdf_pages(sa.bytes, &pa, &why, stop)) done.why = sa.name + ": " + why;
            else if (!pdf_pages(sb.bytes, &pb, &why, stop)) done.why = sb.name + ": " + why;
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
            if (!stop.stop_requested()) done.t = hex_diff_lay(sa.bytes, sb.bytes, hunks, sa.name, sb.name, stop);
        }
        return [this, doc, of, done = std::move(done)]() mutable { compared(doc, of, done.t, done.why); };
    });
}

Doc* HexDiffFeature::showing(u64 doc, const std::weak_ptr<HexDiffTab>& of) {
    Doc* d = docs_.find_doc(doc);
    return d && d->hexdiff && d->hexdiff == of.lock() ? d : nullptr;
}

// They have been compared: their tab, if it still waits for them, says how they differ (or why it cannot).
void HexDiffFeature::compared(u64 doc, const std::weak_ptr<HexDiffTab>& of, HexDiffText& x, const std::string& why) {
    --working_;
    Doc* const d = showing(doc, of);
    if (!d) return;
    HexDiffTab& t = *d->hexdiff;
    t.ready = true;
    t.why = why;
    if (!why.empty()) {
        t.summary = why;
        panels_.view_fill(d->id, why, {0}, {3}, 0, 0);
        return;
    }
    t.summary = x.summary;
    t.hunk_lines = x.hunk_lines;
    // (the cursor on the first change)
    panels_.view_fill(d->id, std::move(x.text), std::move(x.off), std::move(x.style), t.hunk_lines.empty() ? 0 : static_cast<i64>(t.hunk_lines[0]), 0);
}

bool HexDiffFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->hexdiff || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    HexDiffTab& t = *d->hexdiff;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (!shift && (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET)) {
        t.bracket = k.key == SDLK_RIGHTBRACKET ? ']' : '[';
        panels_.key_taken();
        return true;
    }
    const char bracket = t.bracket;
    t.bracket = 0;
    if (!bracket || shift || k.key != SDLK_C) return false;
    panels_.key_taken();
    if (t.hunk_lines.empty()) return status_.notify(t.ready ? "No changes" : "Still comparing"), true;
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
    if (to == ~0ull) return status_.notify(bracket == ']' ? "The last change" : "The first change"), true;
    d->ed.move_to(d->ed.buf.line_start(to), false);
    docs_.cursor_shown();
    status_.redraw();
    return true;
}

// A binary file's diff in git, as a hex diff (a notebook's or a PDF's, as
// theirs): the version at the commit (or the index's) got with git show (or jj file show),
// against the file (or the index's). False where the file is text, or it
// is not a file's diff.
bool HexDiffFeature::git_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel, const std::string& root) {
    if (rel.empty() || root.empty() || args.empty()) return false;
    const std::string file = root + "/" + rel;
    std::string head;
    if (!is_remote(root)) fs_read(file, &head, 8000);
    const u8 kind_of = diff_kind_of(rel, head);
    if (kind_of == kDiffText) return false;
    std::string old_rev;
    if (!vcs_old_side(args, kind == gitui::kViewStaged, &old_rev) || (kind == gitui::kViewOther && old_rev.empty())) return false;
    Doc& d = tab_for(title);
    d.hexdiff = std::make_shared<HexDiffTab>();
    panels_.view_fill(d.id, title + "  \xC2\xB7 reading\xE2\x80\xA6", {0}, {4}, 0, 0);
    HexDiffTab& t = *d.hexdiff;
    // (none where the file is not in that version, as for one added or taken out)
    auto ask = [&](HexSide HexDiffTab::*side, const std::string& name, const std::string& rev) {
        (t.*side).name = name, (t.*side).have = true;
        ++t.waiting;
        repo_.git_ask(repo_.git_vcs().file_at(rev, rel), "show " + rev + ":" + rel, [this, doc = d.id, of = std::weak_ptr(d.hexdiff), side, kind_of](bool ok, std::string text) {
            Doc* const now = showing(doc, of);
            if (!now) return;
            HexDiffTab& w = *now->hexdiff;
            if (ok) (w.*side).bytes = std::move(text);
            else (w.*side).name += " (none)";
            if (--w.waiting) return;
            HexSide sa = std::move(w.a), sb = std::move(w.b);  // (run makes the tab's state afresh)
            run(*now, std::move(sa), std::move(sb), kind_of);
        });
    };
    if (kind != gitui::kViewStaged) t.b.name = "now", t.b.path = file, t.b.may_miss = true;
    ask(&HexDiffTab::a, old_rev.empty() ? "index" : vcs_short(old_rev), old_rev);
    if (kind == gitui::kViewStaged) ask(&HexDiffTab::b, "staged", {});
    status_.redraw();
    return true;
}

// (The tests: the hex diff in front: what it found, the changes' count, the cursor's line.)
std::string HexDiffFeature::dump() {
    const Doc* d = docs_.front_doc();
    if (!d || !d->hexdiff) return "no hex diff";
    const HexDiffTab& t = *d->hexdiff;
    if (!t.ready) return "comparing";
    const Editor& ed = d->ed;
    const u64 at = ed.buf.line_of(ed.cursor());
    const u64 b = ed.buf.line_start(at);
    return t.summary + " | at: " + ed.buf.text(b, ed.line_end(at) - b);
}

}  // namespace blit
