// PDF documents in a tab of their own: the pages one under another, fitted
// to the tab's width, scrolled and zoomed. A thread of its own reads the
// document (here or on another machine) and draws pages as they come into
// view (picture.h: the system's CoreGraphics), at the size they are shown:
// a page is drawn whole up to 4096 pixels on a side; zoomed in further, the
// part of it on show is drawn again, sharp, over that. A page shows blank
// (white) until it is drawn, and a drawing made at another zoom stands in,
// stretched, until the new one comes. Pages far from the view are let go.
//
// The same thread reads each page's text as it comes into view (PDFKit's:
// where each character and line is), and its links: text is chosen by
// dragging over it and copied with Cmd+C; a link is followed by a click.
// Cmd+F finds text in all of it, on that thread, a slice at a time between
// the drawings, and marks what it found on the pages on show. The outline,
// if the document has one, is a list in a box at the side (o). A document
// locked with a password asks for it in the tab; the password goes to the
// thread to open it with, and is wiped as soon as it has been tried.
//
// The pages go one under another, or two side by side (2). One of them can
// be pinned beside the others (P): a view of its own in the tab's right half
// (PdfView::pin), of the same document but of that page alone, which is
// scrolled, zoomed and chosen from as the others are while they go on.
//
// A passage chosen is saved to a note (s; the app writes it), its place kept
// as the words it starts and ends with (pdfpassage.hpp): a link back shows
// it by looking for them on the reader's thread, and so are the passages
// notes have already, washed over the pages.
//
// The tabs, their splits and the main loop are the app's (apppdf.cpp);
// what is asked of it is PdfTabs::Host (pdftabs.hpp).
#include "pdftabs.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <tuple>
#include <mutex>
#include <thread>

#include "casemap.hpp"
#include "keymap.hpp"
#include "strutil.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "pdfpassage.hpp"
#include "picture.h"
#include "regex.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kMostBytes = 512ull << 20;  // a file larger than this is not read
constexpr double kGap = 10;               // points between pages, and around them
constexpr double kMostSide = 4096;        // a page drawn whole is at most this many pixels on a side
constexpr int kKeep = 3;                  // pages kept drawn either side of those on show
constexpr u64 kFindSliceNs = 8'000'000;   // the reader finds for this long at a time, and draws pages between
constexpr size_t kMostFound = 10000;      // matches found, at most
constexpr size_t kMostPassword = 255;     // bytes of a password typed, at most
// How strongly what is chosen, what was found and the match that is the
// current one are washed over the page (in the theme's colours for them).
constexpr float kChosenWash = 0.4f, kFoundWash = 0.35f, kCurrentWash = 0.55f, kSavedWash = 0.28f;
constexpr u64 kPinned = u64{1} << 63;      // (a pinned page's view asks as its tab's document with this added)
constexpr size_t kMostSaved = 20'000;     // bytes of a passage saved to a note, at most

void wake() {
    post_wake(Wake::kPdf);
}

i64 stamp_of(const std::string& path) {
    SDL_PathInfo info;
    return !is_remote(path) && SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

std::string leaf_of(const std::string& path) { return std::string(path_base(path)); }

std::string size_text(u64 bytes) {
    char b[32];
    if (bytes < 1024 * 1024) std::snprintf(b, sizeof b, "%.1f KB", static_cast<double>(bytes) / 1024);
    else std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(bytes) / (1024 * 1024));
    return b;
}

// A password as it is typed and tried: its bytes in one block that is
// never copied (only moved, which hands the block over), and wiped before
// it goes. Room is kept for the longest, so that typing never moves it.
using Secret = std::vector<char>;

void wipe(Secret& s) {
    s.resize(s.capacity());
    volatile char* p = s.data();
    for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}

}  // namespace

// A page's text, as the reader read it: UTF-8, where each character (a
// UTF-16 unit, as PDFKit counts them) starts in it, and, read for a page
// on show, where each character and each line is on the page (points from
// its top left) and the links on it. Never changed once made.
struct PdfLink {
    float box[4] = {};
    std::string url;  // a web address, or "":
    int page = -1;    // a page of the document,
    float y = 0;      // and how far down it
};

// An entry of the outline: what it says, how deep it is (0: at the top), and where it goes.
struct PdfHeading {
    std::string title;
    int depth = 0, page = -1;
    float y = 0;
};

struct PdfText {
    std::string text, folded;  // (folded: in small letters, for finding)
    std::vector<u32> at;       // characters + 1
    std::vector<float> box;    // 4 a character (empty: where they are was not read)
    std::vector<int> line;     // a character's line
    std::vector<float> lines;  // 4 a line
    std::vector<u32> line_from, line_to;  // each line's characters, [from, to)
    std::vector<PdfLink> links;
    u32 count() const { return at.empty() ? 0 : static_cast<u32>(at.size() - 1); }
    bool boxed() const { return !box.empty(); }
    // The character a byte of the text is in.
    u32 char_at(size_t byte) const { return static_cast<u32>(std::upper_bound(at.begin(), at.end(), static_cast<u32>(byte)) - at.begin()) - 1; }
};

namespace {

// In small letters, each character where it was (one whose small letter takes
// another number of bytes is left).
void fold_case(std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        if (const u32 low = case_lower(d.cp); low != d.cp) {
            std::string small;
            append_utf8(&small, low);
            if (small.size() == d.len) s.replace(i, d.len, small);
        }
        i += d.len;
    }
}

std::shared_ptr<const PdfText> take_text(BlitPdfText& t) {
    auto out = std::make_shared<PdfText>();
    const size_t n = static_cast<size_t>(std::max(0, t.count));
    out->text.assign(t.text ? t.text : "");
    if (t.at) out->at.assign(t.at, t.at + n + 1);
    else out->at.assign(1, 0);
    out->folded = out->text;
    fold_case(out->folded);
    if (t.box && t.line && t.line_box && t.lines > 0) {
        out->box.assign(t.box, t.box + n * 4);
        out->line.assign(t.line, t.line + n);
        out->lines.assign(t.line_box, t.line_box + static_cast<size_t>(t.lines) * 4);
        out->line_from.assign(static_cast<size_t>(t.lines), ~0u);
        out->line_to.assign(static_cast<size_t>(t.lines), 0);
        for (u32 i = 0; i < n; ++i) {
            const size_t l = static_cast<size_t>(std::clamp(out->line[i], 0, t.lines - 1));
            out->line[i] = static_cast<int>(l);
            out->line_from[l] = std::min(out->line_from[l], i);
            out->line_to[l] = std::max(out->line_to[l], i + 1);
        }
        for (size_t l = 0; l < out->line_from.size(); ++l)
            if (out->line_from[l] == ~0u) out->line_from[l] = out->line_to[l] = 0;
    }
    blit_pdf_text_free(&t);
    return out;
}

}  // namespace

// A match found: its page, and its characters there.
struct PdfMatch {
    int page = 0;
    u32 at = 0, len = 0;
};

// Characters from one page's to another's: a passage's. (page -1: it is not there.)
struct PdfSpan {
    int page = -1, page2 = -1;
    u32 at = 0, at2 = 0;
};

// A document as the reader has it (only its thread uses `pdf`, and the
// pages' text it has read, for finding and copying).
struct PdfFile {
    BlitPdf* pdf = nullptr;
    std::vector<std::shared_ptr<const PdfText>> text;
    ~PdfFile() { blit_pdf_close(pdf); }
    const PdfText& text_of(int page) {
        if (text.size() < static_cast<size_t>(blit_pdf_pages(pdf))) text.resize(static_cast<size_t>(blit_pdf_pages(pdf)));
        std::shared_ptr<const PdfText>& t = text[static_cast<size_t>(page)];
        if (!t) {
            BlitPdfText raw{};
            blit_pdf_text(pdf, page, 0, &raw);
            t = take_text(raw);
        }
        return *t;
    }
};

// Where a view is: how far its top is down a page, and its left (points),
// however the pages are laid out.
struct PdfSpot {
    int page = 0;
    double down = 0, left = 0;
    bool operator==(const PdfSpot&) const = default;
};

// What the reader is asked to do.
struct PdfJob {
    enum Kind : u8 {
        kRead,     // read a document
        kDraw,     // draw (part of) a page
        kText,     // read a page's text, where it is, and its links
        kFind,     // find text: from `page` on (a slice at a time)
        kCopy,     // the text from (page, at) to (page2, at2)
        kOutline,  // read the outline
        kUnlock,   // try a password
        kPassage,  // the text from (page, at) to (page2, at2), and what a link says of it (to save it)
        kPlaces,   // find where passages are
    };
    u8 kind = kRead;
    u64 doc = 0;  // the tab's document
    std::string path;
    std::shared_ptr<PdfFile> file;
    int page = 0;
    double scale = 0;
    int x = 0, y = 0, w = 0, h = 0;  // the part of the page, in its pixels at that scale
    bool detail = false;
    std::string what;  // what to find
    bool exact = false, word = false;  // (a find: its case as typed; whole words only)
    std::shared_ptr<const VimRegex> re;  // (a find: a pattern, compiled)
    bool dark = false;  // (a draw: its colours turned, white the theme's background and black its text)
    float dark_bg[3] = {}, dark_fg[3] = {};
    int page2 = 0;
    u32 at = 0, at2 = 0;
    u64 serial = 0;  // (a find: which; a newer one makes it stale)
    bool check = false;  // (a read of another machine's: only if its time there is not `known`)
    i64 known = 0;
    std::vector<PdfMatch> found;  // (a find: what it has found so far)
    std::vector<PdfPassage> passages;  // (to find the places of)
    bool show = false;  // (kPlaces: the one a link names, to be shown; kPassage: the note is to be asked for)
    Secret password;
    bool operator==(const PdfJob& o) const {
        return kind == o.kind && doc == o.doc && file == o.file && page == o.page && scale == o.scale && x == o.x && y == o.y && w == o.w && h == o.h && detail == o.detail &&
               dark == o.dark;
    }
};

namespace {

PdfJob read_job(u64 doc, const std::string& path) {
    PdfJob j;
    j.doc = doc;
    j.path = path;
    return j;
}

PdfJob draw_job(u64 doc, const std::shared_ptr<PdfFile>& file, int page, double scale, int x, int y, int w, int h, bool detail, bool dark = false,
                const float* bg = nullptr, const float* fg = nullptr) {
    PdfJob j;
    j.kind = PdfJob::kDraw;
    j.doc = doc, j.file = file, j.page = page, j.scale = scale, j.x = x, j.y = y, j.w = w, j.h = h, j.detail = detail;
    j.dark = dark;
    if (dark && bg && fg) std::copy(bg, bg + 3, j.dark_bg), std::copy(fg, fg + 3, j.dark_fg);
    return j;
}

PdfJob page_job(u8 kind, u64 doc, const std::shared_ptr<PdfFile>& file, int page) {
    PdfJob j;
    j.kind = kind;
    j.doc = doc, j.file = file, j.page = page;
    return j;
}

}  // namespace

struct PdfTabs::Impl {
    Host& host;
    Renderer& gpu;
    // (The tests: what Cmd+C copied last, and the web address a link opened.)
    std::string copied, opened;
    // Marks (m{a-z}), by document's path: where the view was, kept while blit runs.
    std::map<std::string, std::map<char, PdfSpot>> marks;
    struct Done {
        PdfJob job;
        std::shared_ptr<PdfFile> file;                 // a document read
        std::vector<std::pair<double, double>> sizes;  // its pages' sizes (points)
        bool locked = false;                           // (it wants a password)
        u64 bytes = 0;
        i64 stamp = 0;
        bool same = false;  // (a read that was a check: not changed there, or not to be asked now)
        BlitPicture pic{};  // a page drawn
        std::shared_ptr<const PdfText> text;  // a page's text read
        std::vector<PdfMatch> found;          // what a find found
        std::string copied;                   // the text copied, or a passage's
        PdfPassage passage;
        std::vector<PdfSpan> places;          // where passages are
        std::vector<PdfHeading> outline;
        std::string error;
    };
    std::mutex mu;
    std::condition_variable_any cv;
    std::deque<PdfJob> reads;    // documents to read, passwords to try (before any drawing)
    std::vector<PdfJob> draws;   // what to draw and read on the pages on show, the most wanted first: replaced whole as the view changes
    std::deque<PdfJob> finds;    // finds (a slice at a time, taking turns with the drawing), copies and outlines
    std::map<u64, u64> find_serial;  // each document's newest find
    PdfJob drawing;              // what is being drawn now (doc 0: nothing)
    bool working = false;
    bool finds_turn = false;
    std::vector<Done> done;
    u32 blank = 0;               // a white pixel, stretched over a page not drawn yet
    u32 device_gen = 0;          // (the renderer's device they are on)
    std::map<u32, u32> washes;   // a pixel of a colour (by its rgb), washed over what is chosen and found
    std::jthread worker;

    Impl(Host& h, Renderer& g) : host(h), gpu(g) {
        worker = std::jthread([this](std::stop_token st) { run(st); });
    }
    ~Impl() {
        worker.request_stop();
        cv.notify_all();
        if (worker.joinable()) worker.join();
        for (Done& d : done) blit_picture_free(&d.pic);
        for (PdfJob& j : reads) wipe(j.password);
    }
    void post_find(PdfJob j) {
        {
            std::lock_guard l(mu);
            std::erase_if(finds, [&](const PdfJob& f) { return f.kind == PdfJob::kFind && f.doc == j.doc; });
            find_serial[j.doc] = j.serial;
            if (!j.what.empty()) finds.push_back(std::move(j));
        }
        cv.notify_all();
    }
    void post(std::deque<PdfJob>& q, PdfJob j) {
        {
            std::lock_guard l(mu);
            q.push_back(std::move(j));
        }
        cv.notify_all();
    }
    // A slice of a find: pages searched until its time is up. True when it has searched them all.
    static bool find_slice(PdfJob& job) {
        const u64 until = now_ns() + kFindSliceNs;
        const int n = blit_pdf_pages(job.file->pdf);
        std::string what = job.what;
        if (!job.exact) fold_case(what);
        // Whether a word goes on past a byte of the text: a letter each side of it.
        auto inside = [](const std::string& s, size_t at) {
            if (at == 0 || at >= s.size()) return false;
            size_t before = at - 1;
            while (before > 0 && at - before < 4 && is_cont(static_cast<u8>(s[before]))) --before;
            const auto letter = [&](size_t i) { return word_class(decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i).cp) >= 2; };
            return letter(before) && letter(at);
        };
        auto add = [&](const PdfText& t, size_t b, size_t e) {
            if (e <= b) return;
            const u32 from = t.char_at(b), to = t.char_at(e - 1) + 1;
            job.found.push_back({job.page, from, to - from});
        };
        while (job.page < n && job.found.size() < kMostFound) {
            const PdfText& t = job.file->text_of(job.page);
            if (job.re) {  // (a pattern: blit's own regular expressions, Vim's)
                VimRegex::Searcher s(*job.re);
                RegexMatch m;
                for (u64 at = 0; at <= t.text.size() && job.found.size() < kMostFound && s.next(t.text, at, t.text.size() + 1, &m);) {
                    add(t, static_cast<size_t>(m.start), static_cast<size_t>(m.end));
                    at = std::max<u64>(m.end, m.start + 1);
                }
            } else {
                const std::string& hay = job.exact ? t.text : t.folded;
                for (size_t b = hay.find(what); b != std::string::npos && job.found.size() < kMostFound; b = hay.find(what, b + std::max<size_t>(1, what.size()))) {
                    if (job.word && (inside(hay, b) || inside(hay, b + what.size()))) continue;
                    add(t, b, b + what.size());
                }
            }
            ++job.page;
            if (now_ns() >= until) break;
        }
        return job.page >= n || job.found.size() >= kMostFound;
    }
    // Dark pages: a page's colours turned as it is drawn: its lightness the
    // other way round, from the theme's background (white) to its text
    // (black), and a colour's hue kept (a picture is turned too: a toggle).
    static void darken(BlitPicture& pic, const float bg[3], const float fg[3]) {
        auto luma = [](float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; };
        const float bl = luma(bg[0], bg[1], bg[2]), fl = luma(fg[0], fg[1], fg[2]);
        const size_t n = static_cast<size_t>(pic.w) * static_cast<size_t>(pic.h);
        for (size_t i = 0; i < n; ++i) {
            u8* px = pic.rgba + i * 4;
            const float a = px[3] / 255.0f;
            if (a <= 0) continue;
            const float r = px[0] / 255.0f / a, g = px[1] / 255.0f / a, b = px[2] / 255.0f / a;
            const float y = luma(r, g, b), mx = std::max({r, g, b}), mn = std::min({r, g, b});
            const float t = std::clamp((mx - mn) * 3.0f, 0.0f, 1.0f);  // (how much colour it has: grey takes the theme's own)
            const float k = 1 - y, ny = bl + (fl - bl) * k;
            float out[3];
            const float in[3] = {r, g, b};
            for (int c = 0; c < 3; ++c) {
                const float grey = bg[c] + (fg[c] - bg[c]) * k;
                const float hue = std::clamp(in[c] - y + ny, 0.0f, 1.0f);
                out[c] = grey * (1 - t) + hue * t;
            }
            for (int c = 0; c < 3; ++c) px[c] = static_cast<u8>(std::lround(std::clamp(out[c], 0.0f, 1.0f) * a * 255));
        }
    }
    void run(std::stop_token st) {
        for (;;) {
            PdfJob job;
            {
                std::unique_lock l(mu);
                if (!cv.wait(l, st, [&] { return !reads.empty() || !draws.empty() || !finds.empty(); })) return;
                // Reads first; then draws and finds take turns (a find in slices, so that pages come while it goes on).
                if (!reads.empty()) {
                    job = std::move(reads.front());
                    reads.pop_front();
                } else if (!finds.empty() && (draws.empty() || finds_turn)) {
                    job = std::move(finds.front());
                    finds.pop_front();
                    finds_turn = false;
                } else {
                    job = std::move(draws.front());
                    draws.erase(draws.begin());
                    drawing = job;
                    finds_turn = true;
                }
                working = true;
            }
            Done d;
            // (Quitting: the program that reads a whole document's text is not waited for.)
            if (job.file) blit_pdf_stop_when(job.file->pdf, [](void* with) { return static_cast<int>(static_cast<std::stop_token*>(with)->stop_requested()); }, &st);
            switch (job.kind) {
                case PdfJob::kRead: {
                    if (const i64 there = job.check ? fs_remote_stamp(job.path) : 0; job.check && (!there || there == job.known)) {
                        d.same = true;
                        break;
                    }
                    std::string bytes;
                    d.stamp = stamp_of(job.path);
                    if (fs_read_whole(job.path, &bytes, &d.error, kMostBytes, st, &d.stamp)) {
                        char why[160] = "";
                        if (BlitPdf* pdf = blit_pdf_open(bytes.data(), bytes.size(), why, sizeof why)) {
                            d.file = std::make_shared<PdfFile>();
                            d.file->pdf = pdf;
                            d.locked = blit_pdf_locked(pdf);
                        } else {
                            d.error = why;
                        }
                    }
                    d.bytes = bytes.size();
                    break;
                }
                case PdfJob::kUnlock:
                    if (blit_pdf_unlock(job.file->pdf, job.password.data())) d.file = job.file;
                    else d.error = "That password does not open it";
                    wipe(job.password);
                    break;
                case PdfJob::kDraw:
                    if (!blit_pdf_render(job.file->pdf, job.page, job.scale, job.x, job.y, job.w, job.h, &d.pic)) d.error = "the page could not be drawn";
                    else if (job.dark && d.pic.rgba) darken(d.pic, job.dark_bg, job.dark_fg);
                    break;
                case PdfJob::kText: {
                    BlitPdfText raw{};
                    blit_pdf_text(job.file->pdf, job.page, 1, &raw);
                    auto t = std::const_pointer_cast<PdfText>(take_text(raw));
                    BlitPdfLink* links = nullptr;
                    const int n = blit_pdf_links(job.file->pdf, job.page, &links);
                    for (int k = 0; k < n; ++k) {
                        PdfLink l;
                        std::copy(links[k].box, links[k].box + 4, l.box);
                        l.url = links[k].url ? links[k].url : "";
                        l.page = links[k].page, l.y = links[k].y;
                        t->links.push_back(std::move(l));
                    }
                    blit_pdf_links_free(links, n);
                    d.text = std::move(t);
                    break;
                }
                case PdfJob::kFind: {
                    if (!find_slice(job)) {  // (more to search: it goes on later, unless a newer one has come)
                        std::lock_guard l(mu);
                        working = false;
                        if (find_serial[job.doc] == job.serial) finds.push_front(std::move(job));
                        continue;
                    }
                    d.found = std::move(job.found);
                    break;
                }
                case PdfJob::kCopy:
                    for (int k = job.page; k <= job.page2 && k < blit_pdf_pages(job.file->pdf); ++k) {
                        const PdfText& t = job.file->text_of(k);
                        const u32 a = k == job.page ? std::min(job.at, t.count()) : 0, b = k == job.page2 ? std::min(job.at2, t.count()) : t.count();
                        if (k > job.page && !d.copied.empty() && d.copied.back() != '\n') d.copied += '\n';
                        if (b > a) d.copied.append(t.text, t.at[a], t.at[b] - t.at[a]);
                    }
                    break;
                case PdfJob::kPassage: {
                    // (Without the spaces at its ends: a drag to the next page's top is not of that page.)
                    PdfFile& f = *job.file;
                    int a = job.page, b = std::min(job.page2, blit_pdf_pages(f.pdf) - 1);
                    u32 at = std::min(job.at, f.text_of(a).count()), at2 = std::min(job.at2, f.text_of(b).count());
                    auto spaces = [](const PdfText& t, u32 i) { return pdf_passage_key(std::string_view(t.text).substr(t.at[i], t.at[i + 1] - t.at[i])).empty(); };
                    auto before = [&] { return a < b || (a == b && at < at2); };
                    while (before()) {
                        if (at >= f.text_of(a).count() && a < b) ++a, at = 0;
                        else if (at < f.text_of(a).count() && spaces(f.text_of(a), at)) ++at;
                        else break;
                    }
                    while (before()) {
                        if (at2 == 0 && b > a) --b, at2 = f.text_of(b).count();
                        else if (at2 > 0 && spaces(f.text_of(b), at2 - 1)) --at2;
                        else break;
                    }
                    if (!before()) break;  // (nothing but spaces)
                    for (int k = a; k <= b && d.copied.size() <= kMostSaved; ++k) {
                        const PdfText& t = f.text_of(k);
                        const u32 from = k == a ? at : 0, to = k == b ? at2 : t.count();
                        if (k > a) d.copied += '\n';
                        if (to > from) d.copied.append(t.text, t.at[from], t.at[to] - t.at[from]);
                    }
                    d.passage = pdf_passage_of(a, f.text_of(a).text, f.text_of(a).at[at], b, f.text_of(b).text, f.text_of(b).at[at2]);
                    break;
                }
                case PdfJob::kPlaces:
                    for (const PdfPassage& p : job.passages) {
                        PdfFile& f = *job.file;
                        const PdfPlace at = pdf_passage_find(p, blit_pdf_pages(f.pdf), [&](int k) { return std::string_view(f.text_of(k).text); });
                        if (at.page < 0) d.places.push_back({});
                        else d.places.push_back({at.page, at.page2, f.text_of(at.page).char_at(at.from), at.to ? f.text_of(at.page2).char_at(at.to - 1) + 1 : 0});
                    }
                    break;
                case PdfJob::kOutline: {
                    BlitPdfHeading* h = nullptr;
                    const int n = blit_pdf_outline(job.file->pdf, &h);
                    for (int k = 0; k < n; ++k) d.outline.push_back({h[k].title ? h[k].title : "", h[k].depth, h[k].page, h[k].y});
                    blit_pdf_outline_free(h, n);
                    break;
                }
                default: break;
            }
            if (d.file && !d.locked) {  // a document open: its pages' sizes
                const int n = blit_pdf_pages(d.file->pdf);
                for (int k = 0; k < n; ++k) {
                    double w = 0, h = 0;
                    blit_pdf_page_size(d.file->pdf, k, &w, &h);
                    d.sizes.emplace_back(std::max(w, 1.0), std::max(h, 1.0));
                }
            }
            if (st.stop_requested()) {
                blit_picture_free(&d.pic);
                return;
            }
            job.found.clear();
            d.job = std::move(job);
            {
                std::lock_guard l(mu);
                drawing = PdfJob{};
                working = false;
                done.push_back(std::move(d));
            }
            wake();
        }
    }

    void find(PdfView& v);
    void copy(PdfView& v);
    void save(PdfView& v, bool ask);
    void places(PdfView& v);
    void pin(PdfView& v, int page);
    void copy_table(PdfView& v);
    void pages(PdfView& v, const PdfView& of, FrameDesc& fd, std::vector<PdfJob>& want, std::vector<PdfJob>& texts, std::vector<PdfJob>& later);
    void layout(PdfView& v, int x, int y, int w, int h, FrameDesc& fd, std::vector<PdfJob>& want, std::vector<PdfJob>& texts, std::vector<PdfJob>& later);
};

PdfTabs::PdfTabs(Host& host, Renderer& gpu) : impl_(std::make_unique<Impl>(host, gpu)) {}
PdfTabs::~PdfTabs() = default;

// A PDF's tab.
struct PdfView {
    enum : u8 { kReading, kReady, kFailed };
    u64 doc = 0;  // its tab's
    std::string path;
    Renderer* gpu = nullptr;  // (to let go of its pages' drawings when it goes)
    u32 device_gen = 0;       // (the renderer's device its pages' drawings are on)
    u8 state = kReading;
    std::string error;
    std::shared_ptr<PdfFile> file;
    u64 bytes = 0;
    i64 stamp = 0;
    bool again = false;  // being read again (its file changed)
    // Locked with a password: what is typed (wiped once it has been tried),
    // whether it is being tried, and what the last try said.
    bool locked = false, unlocking = false;
    Secret password;
    std::string lock_error;
    struct Page {
        double w = 0, h = 0, x = 0, top = 0;  // its size, and where its left and its top are, in points (w 0: not of this view)
        u32 whole = 0;                 // drawn whole, at whole_scale
        double whole_scale = 0;
        u32 part = 0;                  // drawn in part (zoomed in far), at part_scale: part_rect of its pixels
        double part_scale = 0;
        int part_rect[4] = {};
        double whole_failed = 0, part_failed = 0;  // (the scales it could not be drawn at: not asked for again until it is let go of, or the scale changes)
        std::shared_ptr<const PdfText> text;  // its text and links (read while it is near the view)
    };
    std::vector<Page> pages;
    double doc_w = 0, doc_h = 0;  // all of it, in points (the gaps too)
    bool spread = false;          // two pages side by side
    int only = -1;                // a pinned page's view: that page, and no other
    std::unique_ptr<PdfView> pin;  // the page pinned beside the others, as a view of its own
    // The passages notes have of it, and where they are; the one a link
    // names, to be shown once it can be.
    std::vector<PdfPassage> passages;
    std::vector<PdfSpan> saved;
    std::vector<PdfPassage> want_passage;  // (one, or none)
    bool reveal_chosen = false;            // (the view still to be moved to what is chosen, when its page's text comes)
    // The view: pixels to a point (0: fitted to the width), and the point of
    // the document at the area's top left.
    double zoom = 0, scale = 1;
    double left = 0, top = 0;
    bool dragging = false;
    float drag_x = 0, drag_y = 0;
    // What is chosen: from `anchor` to `head`, each a page and a character
    // on it (at ~0u: the end of the page). The same: nothing.
    struct Place {
        int page = -1;
        u32 at = 0;
        bool operator==(const Place&) const = default;
        bool operator<(const Place& o) const { return page != o.page ? page < o.page : at < o.at; }
    };
    Place anchor, head;
    bool selecting = false;
    // A press on a link (its page and which): followed if the mouse is let go where it was.
    int press_page = -1, press_link = -1;
    float press_x = 0, press_y = 0;
    bool moved = false;
    // Finding (Cmd+F): the field, what was found (in order), which is the
    // current one, which find is newest, whether one is going on, and
    // whether the view still has to be moved to the current one (when its
    // page's text comes).
    bool finding = false, find_busy = false, reveal = false;
    int want_page = -1;  // (a page to show once it has been read: show())
    bool find_exact = false, find_word = false, find_regex = false;  // (its modes: Alt+C, Alt+W, Alt+R)
    std::string find_error;  // (a pattern that is not one: why)
    std::string find;
    std::vector<PdfMatch> found;
    size_t current = 0;
    u64 find_serial = 0;
    u64 find_serial_saved = 0;  // (the same of the passages notes have)
    // The outline: its entries, whether its box shows, the first row on
    // show, and the box (its cells, and where it is).
    std::vector<PdfHeading> outline;
    bool outline_open = false;
    u32 outline_top = 0;
    float outline_rest = 0;  // (scrolled by less than a row so far)
    int outline_pick = -1;  // (the entry the keyboard is on while it shows: j and k, Enter there)
    // Where the view was before each jump (a page gone to, a link, an
    // outline's entry): Ctrl-O goes back through them, Ctrl-I forward.
    std::vector<PdfSpot> back, ahead;
    // Dark pages (i): its pages drawn with their colours turned, in the theme's.
    bool dark = false;
    float dark_bg[3] = {}, dark_fg[3] = {};
    // A key that waits for the next: m (a mark set), ' or ` (gone to), g (gy).
    char pending = 0;
    // Keyboard selection (v): the character the keys move (vhead) and the
    // one it began on (vanchor); what is chosen is from one to the other,
    // both in.
    bool visual = false;
    Place vanchor, vhead;
    // A page's text with where its characters are, if it has been read.
    const PdfText* boxed_text(int page) const {
        if (page < 0 || page >= static_cast<int>(pages.size())) return nullptr;
        const auto& t = pages[static_cast<size_t>(page)].text;
        return t && t->boxed() && t->count() ? t.get() : nullptr;
    }
    // What is chosen from the keyboard's places (the later one's character in).
    void choose_visual() {
        const bool forward = !(vhead < vanchor);
        anchor = forward ? vanchor : Place{vanchor.page, vanchor.at + 1};
        head = forward ? Place{vhead.page, vhead.at + 1} : vhead;
    }
    // The view moved so that the head's line shows.
    void show_head() {
        const PdfText* t = boxed_text(vhead.page);
        if (!t || vhead.at >= t->count()) return;
        const float* lb = &t->lines[static_cast<size_t>(t->line[vhead.at]) * 4];
        const double y0 = pages[static_cast<size_t>(vhead.page)].top + lb[1], y1 = pages[static_cast<size_t>(vhead.page)].top + lb[3];
        const double vh = ah / scale;
        if (y0 < top) top = y0 - kGap;
        else if (y1 > top + vh) top = y1 - vh + kGap;
        clamp();
    }
    int ox = 0, oy = 0, ow = 0, oh = 0, opad_x = 0, opad_y = 0;
    TextBox obox;
    u64 okey = 0;
    // As drawn: the tab, and the area the pages are in.
    int x = 0, y = 0, w = 0, h = 0, ax = 0, ay = 0, aw = 0, ah = 0;
    TextBox box;
    u64 key = 0;

    void drop(Page& p) {
        if (p.whole && gpu) gpu->image_drop(p.whole);
        if (p.part && gpu) gpu->image_drop(p.part);
        p.whole = p.part = 0;
        p.whole_scale = p.part_scale = 0;
        p.whole_failed = p.part_failed = 0;
    }
    ~PdfView() {
        for (Page& p : pages) drop(p);
        wipe(password);
    }
    // The page whose middle is nearest the middle of the area (of two side by side, the left one).
    int current_page() const {
        return page_down(top + ah / 2.0 / scale);
    }
    // The page a height of the document is in, or the gap under it.
    int page_down(double down) const {
        if (only >= 0) return only;
        int best = 0;
        for (size_t k = 0; k < pages.size(); ++k)
            if (pages[k].top <= down && pages[k].top > pages[static_cast<size_t>(best)].top) best = static_cast<int>(k);
        return best;
    }
    // Its pages put one under another, two side by side (each pair meeting
    // in the middle), or the one pinned alone.
    void arrange() {
        const size_t cols = spread ? 2 : 1;
        double widest = 0, down = kGap;
        for (const Page& p : pages) widest = std::max(widest, p.w);
        doc_w = static_cast<double>(cols) * widest + (static_cast<double>(cols) + 1) * kGap;
        for (size_t k = 0; k < pages.size(); k += cols) {
            double tall = 0;
            for (size_t c = 0; c < cols && k + c < pages.size(); ++c) {
                Page& p = pages[k + c];
                if (p.w <= 0) continue;
                p.top = down;
                p.x = cols == 1 ? (doc_w - p.w) / 2 : c == 0 ? kGap + widest - p.w : 2 * kGap + widest;
                tall = std::max(tall, p.h);
            }
            if (tall > 0) down += tall + kGap;
        }
        doc_h = down;
    }
    PdfSpot spot() const {
        if (pages.empty()) return {};
        const int k = page_down(top + kGap);
        return {k, top - pages[static_cast<size_t>(k)].top, left};
    }
    void to(const PdfSpot& s) {
        if (pages.empty()) return;
        top = pages[static_cast<size_t>(std::clamp(s.page, 0, static_cast<int>(pages.size()) - 1))].top + s.down;
        left = s.left;
        clamp();
    }
    void clamp() {
        const double vw = aw / scale, vh = ah / scale;
        left = doc_w <= vw ? (doc_w - vw) / 2 : std::clamp(left, 0.0, doc_w - vw);
        top = std::clamp(top, 0.0, std::max(0.0, doc_h - vh));
    }
    // Zoomed to `next` pixels a point, the point at (px, py) in the window staying where it is.
    void zoom_to(double next, double px, double py) {
        next = std::clamp(next, 0.05, 40.0);
        const double dx = left + (px - ax) / scale, dy = top + (py - ay) / scale;
        scale = zoom = next;
        left = dx - (px - ax) / scale;
        top = dy - (py - ay) / scale;
        clamp();
    }
    // Where a page's top left is in the window.
    double page_x(const Page& p) const { return ax + (p.x - left) * scale; }
    double page_y(const Page& p) const { return ay + (p.top - top) * scale; }
    // A jump: where the view is now kept for Ctrl-O, what was ahead dropped.
    void jump() {
        if (back.empty() || back.back() != spot()) back.push_back(spot());
        if (back.size() > 100) back.erase(back.begin());
        ahead.clear();
    }
    // A place on a page shown at the top of the view, a third of the way down it.
    void go_to(int page, double down) {
        if (pages.empty()) return;
        page = std::clamp(page, 0, static_cast<int>(pages.size()) - 1);
        top = pages[static_cast<size_t>(page)].top + down - kGap;
        clamp();
    }
    // The place in the text nearest the point (px, py) of the window: on the
    // page under it (or the nearest), the character whose box holds it, or
    // the nearest on the nearest line; after it, if the point is past its
    // middle. Strict: only on a line of text (where a drag chooses text
    // rather than moving the pages). False where there is no text read.
    bool place_at(double px, double py, Place* out, bool strict) const {
        if (pages.empty()) return false;
        const double dy = top + (py - ay) / scale, dx = left + (px - ax) / scale;
        int k = 0;
        std::pair<double, double> near{1e30, 1e30};  // (how far up or down it is, then to the side)
        for (size_t i = 0; i < pages.size(); ++i) {
            const Page& p = pages[i];
            if (p.w <= 0) continue;
            const std::pair<double, double> d{std::max({0.0, p.top - dy, dy - p.top - p.h}), std::max({0.0, p.x - dx, dx - p.x - p.w})};
            if (d < near) near = d, k = static_cast<int>(i);
        }
        const Page& p = pages[static_cast<size_t>(k)];
        if (!p.text || !p.text->boxed()) return false;
        const PdfText& t = *p.text;
        const float u = static_cast<float>((px - page_x(p)) / scale), v = static_cast<float>((py - page_y(p)) / scale);
        int best = -1;
        float far = 1e30f;
        for (size_t l = 0; l < t.line_from.size(); ++l) {
            if (t.line_to[l] <= t.line_from[l]) continue;
            const float* b = &t.lines[l * 4];
            const float d = v < b[1] ? b[1] - v : v > b[3] ? v - b[3] : 0;
            if (d < far) far = d, best = static_cast<int>(l);
        }
        if (best < 0) return false;
        const float* lb = &t.lines[static_cast<size_t>(best) * 4];
        if (strict && (far > 2 || u < lb[0] - 4 || u > lb[2] + 4)) return false;
        u32 at = t.line_to[static_cast<size_t>(best)];
        for (u32 i = t.line_from[static_cast<size_t>(best)]; i < t.line_to[static_cast<size_t>(best)]; ++i)
            if (u < (t.box[i * 4] + t.box[i * 4 + 2]) / 2) {
                at = i;
                break;
            }
        // (Past the end of a line: before its line break, if it has one.)
        if (at == t.line_to[static_cast<size_t>(best)] && at > 0 && at <= t.count() && (t.text[t.at[at - 1]] == '\n' || t.text[t.at[at - 1]] == '\r')) --at;
        *out = {k, at};
        return true;
    }
    bool chosen() const { return anchor.page >= 0 && head.page >= 0 && anchor != head; }
    // The one of the two, it and its pinned page, that text is chosen in (it, if neither).
    PdfView& chosen_in() { return pin && pin->chosen() ? *pin : *this; }
    void unchoose() {
        anchor = head = {};
        visual = reveal_chosen = false;
        if (pin) pin->anchor = pin->head = {};
    }
    // The one a point of the window is over.
    PdfView& under(float px) { return pin && px >= static_cast<float>(pin->ax) ? *pin : *this; }
    const PdfView& under(float px) const { return pin && px >= static_cast<float>(pin->ax) ? *pin : *this; }
};

bool PdfTabs::is_pdf_path(std::string_view path) {
    if (path.size() < 4) return false;
    std::string ext(path.substr(path.size() - 4));
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".pdf";
}

i64 PdfTabs::file_stamp(const std::string& path) { return stamp_of(path); }

std::shared_ptr<PdfView> PdfTabs::open(const std::string& full, u64 doc) {
    auto v = std::make_shared<PdfView>();
    v->doc = doc;
    v->path = full;
    v->gpu = &impl_->gpu;
    v->password.reserve(kMostPassword + 1);
    impl_->post(impl_->reads, read_job(doc, full));
    return v;
}

namespace {

// The view moved so that a character of a page is on show (a third of the
// way down, if it was not). False: its page's text has not come yet, and
// its page is shown until it does.
bool reveal_at(PdfView& v, int page, u32 at) {
    const PdfView::Page& p = v.pages[static_cast<size_t>(page)];
    if (!p.text || !p.text->boxed() || at >= p.text->count()) {
        if (p.top + p.h < v.top || p.top > v.top + v.ah / v.scale) v.go_to(page, 0);
        return false;
    }
    const PdfText& t = *p.text;
    const float* lb = &t.lines[static_cast<size_t>(t.line[at]) * 4];
    const double y0 = p.top + lb[1], y1 = p.top + lb[3];
    if (y0 < v.top || y1 > v.top + v.ah / v.scale) {
        v.top = y0 - v.ah / v.scale / 3;
        v.clamp();
    }
    // (Sideways too, when it is wider than the view.)
    const double x0 = p.x + t.box[at * 4], vw = v.aw / v.scale;
    if (x0 < v.left || x0 > v.left + vw) {
        v.left = x0 - vw / 3;
        v.clamp();
    }
    return true;
}

// The current match shown, now or when its page's text comes.
void reveal_current(PdfView& v) {
    if (v.found.empty() || v.pages.empty()) return;
    const PdfMatch& m = v.found[std::min(v.current, v.found.size() - 1)];
    if (m.page < static_cast<int>(v.pages.size())) v.reveal = !reveal_at(v, m.page, m.at);
}

// The start of what is chosen shown, likewise.
void reveal_chosen(PdfView& v) {
    if (!v.chosen() || v.pages.empty()) return;
    const PdfView::Place a = std::min(v.anchor, v.head);
    if (a.page < static_cast<int>(v.pages.size())) v.reveal_chosen = !reveal_at(v, a.page, a.at);
}

}  // namespace

// What the reader has done: documents read, pages drawn, text read and found.
void PdfTabs::sync(std::span<PdfView* const> all) {
    Impl& m = *impl_;
    std::vector<Impl::Done> done;
    {
        std::lock_guard l(m.mu);
        done.swap(m.done);
    }
    for (Impl::Done& d : done) {
        PdfView* v = nullptr;
        for (PdfView* const one : all) {
            if (one->doc == d.job.doc) v = one;
            if (one->pin && one->pin->doc == d.job.doc) v = one->pin.get();
        }
        if (v && (d.job.kind == PdfJob::kRead || d.job.kind == PdfJob::kUnlock)) {  // the document
            if (d.job.kind == PdfJob::kRead) {
                v->again = false;
                if (d.same) continue;
                v->stamp = d.stamp;
                v->bytes = d.bytes;
            } else {
                v->unlocking = false;
                v->lock_error = d.error;
            }
            if (d.file && d.locked) {  // (it asks for the password: the field shows)
                v->file = std::move(d.file);
                v->locked = true;
                v->state = PdfView::kReady;
                for (PdfView::Page& p : v->pages) v->drop(p);
                v->pages.clear();
            } else if (!d.file) {
                if (v->state != PdfView::kReady && d.job.kind == PdfJob::kRead) v->state = PdfView::kFailed, v->error = d.error;
            } else {
                // Its pages, one under another; the view kept on the same page (if it was read again).
                const bool first = v->pages.empty();
                const int was = first ? 0 : v->current_page();
                const double into = v->pages.empty() ? 0 : v->top - v->pages[static_cast<size_t>(was)].top;
                const int pinned = v->pin ? v->pin->only : -1;
                v->pin.reset();
                for (PdfView::Page& p : v->pages) v->drop(p);
                v->pages.assign(d.sizes.size(), {});
                for (size_t k = 0; k < d.sizes.size(); ++k) v->pages[k].w = d.sizes[k].first, v->pages[k].h = d.sizes[k].second;
                v->arrange();
                v->file = std::move(d.file);
                v->state = PdfView::kReady;
                v->locked = false;
                v->error.clear();
                v->found.clear();
                v->saved.clear();
                v->unchoose();
                const size_t back = std::min(static_cast<size_t>(was), v->pages.size() - 1);
                v->top = first ? 0 : v->pages[back].top + into;
                if (first && v->want_page >= 0) v->go_to(v->want_page, 0);
                v->want_page = -1;
                if (pinned >= 0 && pinned < static_cast<int>(v->pages.size())) m.pin(*v, pinned);
                // Where the passages notes have of it are, and the one a link names.
                m.places(*v);
                if (!v->want_passage.empty()) {
                    const PdfPassage want = std::move(v->want_passage[0]);
                    v->want_passage.clear();
                    show(*v, want);
                }
                // Its outline, and what was being looked for, in it.
                m.post(m.finds, page_job(PdfJob::kOutline, d.job.doc, v->file, 0));
                if (v->finding && !v->find.empty()) {
                    PdfJob j = page_job(PdfJob::kFind, d.job.doc, v->file, 0);
                    j.what = v->find;
                    j.serial = ++v->find_serial;
                    v->find_busy = true;
                    m.post_find(std::move(j));
                }
            }
        } else if (v && d.job.file != v->file) {
            // (from the document as it was before it was read again)
        } else if (v && d.job.kind == PdfJob::kDraw && d.job.dark != v->dark) {
            // (drawn before its colours were turned, or turned back)
        } else if (v && d.job.kind == PdfJob::kDraw && d.job.page < static_cast<int>(v->pages.size())) {  // a page
            PdfView::Page& p = v->pages[static_cast<size_t>(d.job.page)];
            if (const u32 id = d.pic.rgba ? m.gpu.image_add(d.pic.rgba, d.pic.w, d.pic.h) : 0) {
                if (d.job.detail) {
                    if (p.part) m.gpu.image_drop(p.part);
                    p.part = id;
                    p.part_scale = d.job.scale;
                    p.part_rect[0] = d.job.x, p.part_rect[1] = d.job.y, p.part_rect[2] = d.job.x + d.job.w, p.part_rect[3] = d.job.y + d.job.h;
                } else {
                    if (p.whole) m.gpu.image_drop(p.whole);
                    p.whole = id;
                    p.whole_scale = d.job.scale;
                }
            } else {
                // (It would fail again at once, and again: a thread and a program busy for as long as the page is on show.)
                if (!p.whole_failed && !p.part_failed) m.host.say("Page " + std::to_string(d.job.page + 1) + " of " + leaf_of(v->path) + " could not be drawn");
                (d.job.detail ? p.part_failed : p.whole_failed) = d.job.scale;
            }
        } else if (v && d.job.kind == PdfJob::kText && d.job.page < static_cast<int>(v->pages.size()) && d.text) {
            v->pages[static_cast<size_t>(d.job.page)].text = std::move(d.text);
            if (v->reveal_chosen) reveal_chosen(*v);
            if (v->reveal && !v->found.empty() && v->found[std::min(v->current, v->found.size() - 1)].page == d.job.page) reveal_current(*v);
        } else if (v && d.job.kind == PdfJob::kFind && d.job.serial == v->find_serial) {
            v->find_busy = false;
            v->found = std::move(d.found);
            // The current one: the first at or after the page in the middle of the view.
            const int now = v->current_page();
            v->current = 0;
            while (v->current < v->found.size() && v->found[v->current].page < now) ++v->current;
            if (v->current == v->found.size()) v->current = 0;
            reveal_current(*v);
        } else if (v && d.job.kind == PdfJob::kCopy) {
            m.copied = d.copied;
            m.host.copy(d.copied);
        } else if (v && d.job.kind == PdfJob::kPassage) {
            if (d.copied.size() > kMostSaved) m.host.say("That is too much for a note: choose less of it");
            else if (d.passage.start.empty()) m.host.say("There is no text in what is chosen");
            else m.host.save(v->path, d.passage, d.copied, d.job.show);
        } else if (v && d.job.kind == PdfJob::kPlaces) {
            if (!d.job.show) {
                if (d.job.serial == v->find_serial_saved) v->saved = std::move(d.places);
            } else if (const PdfSpan s = d.places.empty() ? PdfSpan{} : d.places[0]; s.page < 0) {
                m.host.say("The passage is not in " + leaf_of(v->path) + " as it is now: this is the page it was on");
            } else {
                v->unchoose();
                v->anchor = {s.page, s.at}, v->head = {s.page2, s.at2};
                reveal_chosen(*v);
            }
        } else if (v && d.job.kind == PdfJob::kOutline) {
            v->outline = std::move(d.outline);
            v->outline_top = 0;
            v->outline_pick = std::min(v->outline_pick, static_cast<int>(v->outline.size()) - 1);  // (the file read again: it may have fewer)
        }
        blit_picture_free(&d.pic);
        m.host.redraw();
    }
}

// PDFs whose files have changed are read again (another machine's looked
// at there first, on the reader's thread).
void PdfTabs::recheck(std::span<PdfView* const> all) {
    for (PdfView* const v : all) {
        if (v->again || v->state == PdfView::kReading) continue;
        const bool there = is_remote(v->path);
        if (!there && stamp_of(v->path) == v->stamp) continue;
        v->again = true;
        PdfJob j = read_job(v->doc, v->path);
        j.check = there;
        j.known = v->stamp;
        impl_->post(impl_->reads, std::move(j));
    }
}

namespace {

// The colours the tab washes over the page with: what is chosen (the
// theme's selection), what was found (its warnings'), and the current
// match (its accent), each a pixel of its own on the GPU.
u32 wash_of(Renderer& gpu, std::map<u32, u32>& washes, const float* rgb) {
    u8 px[4];
    for (int c = 0; c < 3; ++c) px[c] = static_cast<u8>(std::lround(std::clamp(rgb[c], 0.0f, 1.0f) * 255));
    px[3] = 255;
    const u32 key = static_cast<u32>(px[0]) << 16 | static_cast<u32>(px[1]) << 8 | px[2];
    auto it = washes.find(key);
    if (it == washes.end()) it = washes.emplace(key, gpu.image_add(px, 1, 1)).first;
    return it->second;
}

}  // namespace

void PdfTabs::layout(std::span<const Placed> on_show, FrameDesc& fd) {
    Impl& m = *impl_;
    if (m.device_gen != m.gpu.device_generation()) {  // (the GPU's device made again: every picture is of the one gone)
        m.device_gen = m.gpu.device_generation();
        m.blank = 0;
        m.washes.clear();
    }
    std::vector<PdfJob> want;   // what should be drawn, the most wanted first
    std::vector<PdfJob> texts;  // (the text of the pages on show)
    std::vector<PdfJob> later;  // (pages either side of those on show)
    for (const Placed& p : on_show)
        if (fd.popup_count + 2 < std::size(fd.popups)) m.layout(*p.view, p.x, p.y, p.w, p.h, fd, want, texts, later);
    want.insert(want.end(), texts.begin(), texts.end());
    want.insert(want.end(), later.begin(), later.end());
    // The reader's list, if it has changed (what it is drawing now is not asked for again).
    std::lock_guard l(m.mu);
    std::erase(want, m.drawing);
    if (want != m.draws) {
        m.draws = std::move(want);
        m.cv.notify_all();
    }
}

void PdfTabs::Impl::layout(PdfView& v, int x, int y, int w, int h, FrameDesc& fd, std::vector<PdfJob>& want, std::vector<PdfJob>& texts, std::vector<PdfJob>& later) {
    if (v.device_gen != gpu.device_generation()) {  // (its pages' pictures of a device gone: drawn again)
        v.device_gen = gpu.device_generation();
        for (PdfView::Page& p : v.pages) v.drop(p);
        if (v.pin)
            for (PdfView::Page& p : v.pin->pages) v.pin->drop(p);
    }
    const TabLooks tl = host.looks();
    const Look& lk = tl.look;
    Font& font = *tl.font;
    const Theme& theme = *tl.theme;
    const int cw = font.cell_w(), ch = font.cell_h();
    // (Dark pages in the theme's colours: drawn again when they change.)
    if (v.dark && (!std::equal(theme.bg, theme.bg + 3, v.dark_bg) || !std::equal(theme.fg, theme.fg + 3, v.dark_fg))) {
        std::copy(theme.bg, theme.bg + 3, v.dark_bg);
        std::copy(theme.fg, theme.fg + 3, v.dark_fg);
        for (PdfView::Page& p : v.pages) v.drop(p);
    }
    if (v.pin && (v.pin->dark != v.dark || !std::equal(v.dark_bg, v.dark_bg + 3, v.pin->dark_bg) || !std::equal(v.dark_fg, v.dark_fg + 3, v.pin->dark_fg))) {
        v.pin->dark = v.dark;
        std::copy(v.dark_bg, v.dark_bg + 3, v.pin->dark_bg);
        std::copy(v.dark_fg, v.dark_fg + 3, v.pin->dark_fg);
        for (PdfView::Page& p : v.pin->pages) v.pin->drop(p);
    }
    if (w < cw * 4 || h < ch * 3) return;
    v.x = x, v.y = y, v.w = w, v.h = h;
    const u32 cols = static_cast<u32>(w / cw), rows = static_cast<u32>(h / ch);
    const int pad_x = (w - static_cast<int>(cols) * cw) / 2, pad_y = (h - static_cast<int>(rows) * ch) / 2;
    const bool ready = v.state == PdfView::kReady && !v.locked;
    // The outline's box, at the left, when it shows: the pages beside it.
    const bool side = ready && v.outline_open && !v.outline.empty() && w > 40 * cw;
    v.ow = side ? std::clamp(w / 4, 24 * cw, 44 * cw) : 0;
    v.ax = x + v.ow, v.ay = y, v.aw = std::max(1, w - v.ow), v.ah = std::max(1, h - pad_y - ch);
    // The page pinned, in the right half of what is left.
    if (ready && v.pin) {
        PdfView& p = *v.pin;
        p.aw = std::max(1, v.aw / 2), p.ah = v.ah, p.ay = v.ay, p.ax = v.ax + v.aw - p.aw;
        v.aw = std::max(1, v.aw - p.aw);
        if (p.zoom <= 0) p.scale = p.aw / p.doc_w;
        p.clamp();
    }
    if (ready) {
        if (v.zoom <= 0) v.scale = v.aw / v.doc_w;  // (fitted to the width)
        v.clamp();
    }
    const int now = ready ? v.current_page() : 0;
    const int percent = static_cast<int>(std::lround(v.scale / tl.density * 100));
    u64 key = 1469598103934665603ull;
    auto mix = [&](u64 k) { key = (key ^ k) * 1099511628211ull; };
    mix(cols), mix(rows), mix(font.generation()), mix(v.state), mix(v.pages.size()), mix(static_cast<u64>(now)), mix(static_cast<u64>(percent));
    mix(v.locked), mix(v.unlocking), mix(v.password.size()), mix(std::hash<std::string>{}(v.lock_error)), mix(v.outline.size()), mix(v.outline_open);
    mix(v.finding), mix(std::hash<std::string>{}(v.find)), mix(v.found.size()), mix(v.current), mix(v.find_busy);
    mix(v.find_exact), mix(v.find_word), mix(v.find_regex), mix(std::hash<std::string>{}(v.find_error)), mix(v.dark), mix(v.visual);
    mix(v.spread), mix(static_cast<u64>(v.pin ? v.pin->only + 1 : 0));
    if (key != v.key) {
        v.key = key;
        std::string info;
        std::span<const Hint> hints;
        u32 info_ink = kInkMuted;
        v.box.resize(cols, rows);
        const u32 r = rows - 1;
        // (From the text edge, as every bar: the name, where in it, and on the right the keys.)
        const u32 edge = static_cast<u32>(std::max(1, (lk.edge - pad_x + cw - 1) / cw));
        u32 c = put(v.box, font, r, edge, leaf_of(v.path), ink::kStrong);
        static constexpr Hint kHints[] = {{"n p", "page"}, {"+ -", "zoom"}, {"0", "width"}, {"9", "whole page"}};
        static constexpr Hint kHintsOutline[] = {{"o", "outline"}, {"n p", "page"}, {"+ -", "zoom"}, {"0", "width"}, {"9", "whole page"}};
        static constexpr Hint kHintsFind[] = {{"Enter", "next"}, {"Shift+Enter", "previous"}};
        static constexpr Hint kHintsLocked[] = {{"Enter", "open"}};
        if (v.state == PdfView::kReading) {
            info = "Reading…";
        } else if (v.state == PdfView::kFailed) {
            info = "Cannot show it: " + v.error;
            info_ink = kInkDiagnostic;
        } else if (v.locked) {
            info = v.unlocking ? "Opening…" : "Locked with a password";
            hints = kHintsLocked;
            // The field, in the middle of the tab: what is typed, a dot a letter.
            const u32 mid = rows > 4 ? (rows - 1) / 2 : 0;
            const std::string title = leaf_of(v.path) + " is locked with a password";
            put(v.box, font, mid - (mid > 0 ? 1 : 0), cols > width_of(title) ? (cols - width_of(title)) / 2 : 0, fit_text(title, cols), ink::kHeading);
            std::string dots;
            for (const char b : v.password)
                if (!is_cont(static_cast<u8>(b))) dots += font.has(0x2022) ? "\xE2\x80\xA2" : "*";
            const u32 fw = std::min<u32>(cols, 40);
            const u32 f0 = (cols - fw) / 2;
            u32 fc = put(v.box, font, mid + 1, f0, "Password", ink::kHeading);
            fc = put(v.box, font, mid + 1, fc + 2, fit_text(dots, fw > 12 ? fw - 12 : 1), ink::kText);
            if (fc < cols) put(v.box, font, mid + 1, fc, font.can_draw(0x258F) ? "\xE2\x96\x8F" : "_", ink::kAccent);
            if (!v.lock_error.empty() && mid + 3 < r) {
                const std::string said = fit_text(v.lock_error, cols);
                put(v.box, font, mid + 3, (cols - std::min(cols, width_of(said))) / 2, said, ink::kError);
            }
        } else if (v.finding) {
            // The field: what is looked for, the caret, and how many there are.
            c = put(v.box, font, r, c + 3, "Find", ink::kHeading);
            for (const auto& [on, mark] : {std::pair{v.find_exact, "Aa"}, std::pair{v.find_word, "W"}, std::pair{v.find_regex, ".*"}})
                if (on) c = put(v.box, font, r, c + 1, mark, ink::kAccent);
            c = put(v.box, font, r, c + 2, fit_text(v.find, cols > c + 30 ? cols - c - 30 : 4), ink::kText);
            if (c < cols) c = put(v.box, font, r, c, font.can_draw(0x258F) ? "\xE2\x96\x8F" : "_", ink::kAccent);
            std::string count;
            Ink count_ink = ink::kMuted;
            if (v.find.empty()) count = "";
            else if (!v.find_error.empty()) count = v.find_error, count_ink = ink::kError;
            else if (v.find_busy) count = "Finding…";
            else if (v.found.empty()) count = "No matches", count_ink = ink::kError;
            else count = std::to_string(v.current + 1) + " of " + std::to_string(v.found.size()) + (v.found.size() >= kMostFound ? "+" : "");
            c = put(v.box, font, r, c + 2, count, count_ink);
            hints = kHintsFind;
        } else {
            info = (v.spread && now + 1 < static_cast<int>(v.pages.size()) ? "Pages " + std::to_string(now + 1) + "-" + std::to_string(now + 2) : "Page " + std::to_string(now + 1)) + " of " + std::to_string(v.pages.size()) + "   " + size_text(v.bytes) + "   " + std::to_string(percent) + "%";
            if (v.pin) info += "   page " + std::to_string(v.pin->only + 1) + " pinned";
            hints = v.outline.empty() ? std::span<const Hint>(kHints) : std::span<const Hint>(kHintsOutline);
        }
        if (!info.empty()) c = v.box.put(font, r, c + 3, info, info_ink);
        const u32 kw = hints.empty() ? 0 : hints_width(hints, font);
        if (!hints.empty() && c + 3 + kw + edge < cols) put_hints(v.box, font, r, cols - edge - kw, hints);
    }
    Popup& q = fd.popups[fd.popup_count++];
    q = Popup{};
    q.x = x, q.y = y, q.w = w, q.h = h;
    q.pad_x = pad_x, q.pad_y = pad_y;
    q.cols = v.box.cols, q.rows = v.box.rows;
    q.cells = v.box.cells.data();
    q.border_px = 0;
    q.bg = theme.bg;
    if (!ready) return;
    // The outline: its entries a row each, indented by how deep they
    // are, the one the view is in lit.
    int here = -1;
    if (side) {
        const double at_top = v.top + kGap;
        for (size_t k = 0; k < v.outline.size(); ++k) {
            const PdfHeading& o = v.outline[k];
            if (o.page < 0 || o.page >= static_cast<int>(v.pages.size())) continue;
            if (v.pages[static_cast<size_t>(o.page)].top + o.y <= at_top + 1) here = static_cast<int>(k);
        }
        v.ox = x, v.oy = y, v.oh = v.ah;
        v.opad_x = lk.edge, v.opad_y = lk.pad_y;
        const u32 ocols = static_cast<u32>(std::max(1, (v.ow - 2 * v.opad_x) / cw)), orows = static_cast<u32>(std::max(1, (v.oh - 2 * v.opad_y) / ch));
        v.outline_top = std::min<u32>(v.outline_top, v.outline.size() + 1 > orows ? static_cast<u32>(v.outline.size()) + 1 - orows : 0);
        u64 ok = 1469598103934665603ull;
        auto omix = [&](u64 k) { ok = (ok ^ k) * 1099511628211ull; };
        // (the keyboard's entry kept on show)
        if (v.outline_pick >= 0) {
            const u32 pick = static_cast<u32>(v.outline_pick);
            if (pick < v.outline_top) v.outline_top = pick;
            else if (orows > 1 && pick >= v.outline_top + orows - 1) v.outline_top = pick - (orows - 2);
        }
        omix(ocols), omix(orows), omix(font.generation()), omix(v.outline.size()), omix(v.outline_top), omix(static_cast<u64>(here + 1)), omix(static_cast<u64>(v.outline_pick + 1));
        if (ok != v.okey) {
            v.okey = ok;
            v.obox.resize(ocols, orows);
            put(v.obox, font, 0, 0, "Outline", ink::kHeading);
            for (u32 r = 1; r < orows && v.outline_top + r - 1 < v.outline.size(); ++r) {
                const size_t k = v.outline_top + r - 1;
                const u32 indent = std::min<u32>(static_cast<u32>(v.outline[k].depth) * 2, ocols / 2);
                put(v.obox, font, r, indent, fit_text(v.outline[k].title, ocols - indent), static_cast<int>(k) == here ? ink::kAccent : ink::kText);
                if (static_cast<int>(k) == (v.outline_pick >= 0 ? v.outline_pick : here)) v.obox.select_row(r);
            }
        }
        Popup& o = fd.popups[fd.popup_count++];
        o = Popup{};
        o.x = v.ox, o.y = v.oy, o.w = v.ow, o.h = v.oh;
        o.pad_x = v.opad_x, o.pad_y = v.opad_y;
        o.cols = v.obox.cols, o.rows = v.obox.rows;
        o.cells = v.obox.cells.data();
        o.border_px = 0;
        if (lk.pill > 0) {
            o.pill = lk.pill;
            o.pill_dx = static_cast<float>(lk.hair);
            o.pill_dy = std::round(0.5f * tl.scale);
            o.pill_out = std::max(0.0f, static_cast<float>(v.opad_x - lk.inset));
        }
    }
    if (!blank) {
        const u8 white[4] = {255, 255, 255, 255};
        blank = gpu.image_add(white, 1, 1);
    }
    pages(v, v, fd, want, texts, later);
    if (!v.pin) return;
    pages(*v.pin, v, fd, want, texts, later);
    if (fd.picture_count < std::size(fd.pictures)) {  // (a line between them)
        PictureDraw& d = fd.pictures[fd.picture_count++];
        d = PictureDraw{};
        d.image = wash_of(gpu, washes, theme.palette[kInkMuted]);
        d.rect[0] = static_cast<float>(v.pin->ax), d.rect[1] = static_cast<float>(v.ay), d.rect[2] = static_cast<float>(v.pin->ax + std::max(1, lk.hair)), d.rect[3] = static_cast<float>(v.ay + v.ah);
        d.clip[0] = v.ax, d.clip[1] = v.ay, d.clip[2] = v.pin->ax + v.pin->aw, d.clip[3] = v.ay + v.ah;
        d.after = fd.popup_count;
        d.opacity = 0.5f;
    }
}

// A view's pages on show drawn where it is, with what is washed over them:
// what was found and what notes have are `of`'s (a pinned page's: its
// tab's), what is chosen its own.
void PdfTabs::Impl::pages(PdfView& v, const PdfView& of, FrameDesc& fd, std::vector<PdfJob>& want, std::vector<PdfJob>& texts, std::vector<PdfJob>& later) {
    const TabLooks tl = host.looks();
    const Theme& theme = *tl.theme;
    const u64 doc_id = v.doc;
    auto draw = [&](u32 image, double x0, double y0, double x1, double y1, float opacity = 1) {
        if (!image || fd.picture_count >= std::size(fd.pictures)) return;
        PictureDraw& d = fd.pictures[fd.picture_count++];
        d = PictureDraw{};
        d.image = image;
        d.rect[0] = static_cast<float>(x0), d.rect[1] = static_cast<float>(y0), d.rect[2] = static_cast<float>(x1), d.rect[3] = static_cast<float>(y1);
        d.clip[0] = v.ax, d.clip[1] = v.ay, d.clip[2] = v.ax + v.aw, d.clip[3] = v.ay + v.ah;
        d.after = fd.popup_count;
        d.opacity = opacity;
    };
    // The pages on show: drawn (or blank, or stretched), and what they want drawn.
    const double vy0 = v.top, vy1 = v.top + v.ah / v.scale;
    int first = -1, last = -1;
    for (size_t k = 0; k < v.pages.size(); ++k) {
        PdfView::Page& p = v.pages[k];
        if (p.w <= 0 || p.top + p.h < vy0 || p.top > vy1) continue;
        if (first < 0) first = static_cast<int>(k);
        last = static_cast<int>(k);
        const double left = std::round(v.page_x(p)), top = std::round(v.page_y(p));
        const double pw = std::round(p.w * v.scale), ph = std::round(p.h * v.scale);
        draw(p.whole ? p.whole : blank, left, top, left + pw, top + ph);
        // Drawn whole at this zoom (or as near as 4096 pixels a side allow).
        const double whole = std::min(v.scale, kMostSide / std::max(p.w, p.h));
        if (std::abs(p.whole_scale - whole) > whole * 0.005 && p.whole_failed != whole) want.push_back(draw_job(doc_id, v.file, static_cast<int>(k), whole, 0, 0, static_cast<int>(std::lround(p.w * whole)), static_cast<int>(std::lround(p.h * whole)), false, v.dark, v.dark_bg, v.dark_fg));
        if (!p.text) texts.push_back(page_job(PdfJob::kText, doc_id, v.file, static_cast<int>(k)));
        // Zoomed past that: the part on show drawn sharp over it (with a margin, for moving a little).
        if (v.scale > whole * 1.001) {
            const int sx0 = static_cast<int>(std::floor((std::max<double>(v.ax, left) - left))), sy0 = static_cast<int>(std::floor(std::max<double>(v.ay, top) - top));
            const int sx1 = static_cast<int>(std::ceil(std::min<double>(v.ax + v.aw, left + pw) - left)), sy1 = static_cast<int>(std::ceil(std::min<double>(v.ay + v.ah, top + ph) - top));
            const bool covered = p.part && p.part_scale == v.scale && p.part_rect[0] <= sx0 && p.part_rect[1] <= sy0 && p.part_rect[2] >= sx1 && p.part_rect[3] >= sy1;
            if (!covered && p.part_failed != v.scale && sx1 > sx0 && sy1 > sy0) {
                const int mx = v.aw / 4, my = v.ah / 4;
                const int rx0 = std::max(0, sx0 - mx), ry0 = std::max(0, sy0 - my);
                const int rx1 = std::min(static_cast<int>(pw), sx1 + mx), ry1 = std::min(static_cast<int>(ph), sy1 + my);
                want.push_back(draw_job(doc_id, v.file, static_cast<int>(k), v.scale, rx0, ry0, rx1 - rx0, ry1 - ry0, true, v.dark, v.dark_bg, v.dark_fg));
            }
            if (p.part) {
                const double r = v.scale / p.part_scale;
                draw(p.part, left + p.part_rect[0] * r, top + p.part_rect[1] * r, left + p.part_rect[2] * r, top + p.part_rect[3] * r);
            }
        } else if (p.part) {  // (not zoomed in so far any more)
            gpu.image_drop(p.part);
            p.part = 0;
            p.part_scale = 0;
        }
    }
    // (Choosing by keys goes on to the pages around, whose text is read before.)
    for (const int k : {v.vhead.page - 1, v.vhead.page + 1})
        if (v.visual && k >= 0 && k < static_cast<int>(v.pages.size()) && (k < first || k > last) && !v.pages[static_cast<size_t>(k)].text) texts.push_back(page_job(PdfJob::kText, doc_id, v.file, k));
    // Washed over the pages on show: what was found (the current one
    // stronger), and what is chosen. A run of characters is a box a
    // line, from the first character's left to the last one's right.
    auto wash = [&](int page, u32 a, u32 b, const float* rgb, float opacity) {
        const PdfView::Page& p = v.pages[static_cast<size_t>(page)];
        if (!p.text || !p.text->boxed()) return;
        const PdfText& t = *p.text;
        b = std::min(b, t.count());
        if (a >= b) return;
        const u32 image = wash_of(gpu, washes, rgb);
        const double left = v.page_x(p), top = v.page_y(p);
        const int l0 = t.line[a], l1 = t.line[b - 1];
        for (int l = l0; l <= l1; ++l) {
            const float* lb = &t.lines[static_cast<size_t>(l) * 4];
            const float x0 = l == l0 ? t.box[a * 4] : lb[0], x1 = l == l1 ? t.box[(b - 1) * 4 + 2] : lb[2];
            if (x1 <= x0) continue;
            draw(image, std::round(left + x0 * v.scale), std::round(top + lb[1] * v.scale), std::round(left + x1 * v.scale), std::round(top + lb[3] * v.scale), opacity);
        }
    };
    auto wash_all = [&](int page, u32 at, int page2, u32 at2, const float* rgb, float opacity) {
        for (int k = std::max(first, page); k <= std::min(last, page2); ++k) wash(k, k == page ? at : 0, k == page2 ? at2 : ~0u, rgb, opacity);
    };
    if (first >= 0)
        for (const PdfSpan& s : of.saved)
            if (s.page >= 0) wash_all(s.page, s.at, s.page2, s.at2, theme.palette[kInkAdded], kSavedWash);
    if (first >= 0 && !of.found.empty()) {
        const float* found_rgb = theme.palette[kInkDiagnostic + 1];
        const float* current_rgb = theme.palette[kInkAccent];
        auto from = std::ranges::lower_bound(of.found, first, {}, &PdfMatch::page);
        for (auto it = from; it != of.found.end() && it->page <= last; ++it) {
            const bool cur = static_cast<size_t>(it - of.found.begin()) == of.current;
            wash(it->page, it->at, it->at + it->len, cur ? current_rgb : found_rgb, cur ? kCurrentWash : kFoundWash);
        }
    }
    if (first >= 0 && v.chosen()) {
        const PdfView::Place a = std::min(v.anchor, v.head), b = std::max(v.anchor, v.head);
        wash_all(a.page, a.at, b.page, b.at, theme.sel, kChosenWash);
    }
    // Pages either side drawn ahead; those further away let go.
    for (int k = 0; k < static_cast<int>(v.pages.size()); ++k) {
        PdfView::Page& p = v.pages[static_cast<size_t>(k)];
        if (p.w <= 0) continue;
        if (first >= 0 && (k >= first - kKeep && k <= last + kKeep)) {
            if (k >= first && k <= last) continue;
            const double whole = std::min(v.scale, kMostSide / std::max(p.w, p.h));
            if (std::abs(p.whole_scale - whole) > whole * 0.005 && p.whole_failed != whole && std::abs(k - (k < first ? first : last)) <= 1)
                later.push_back(draw_job(doc_id, v.file, k, whole, 0, 0, static_cast<int>(std::lround(p.w * whole)), static_cast<int>(std::lround(p.h * whole)), false, v.dark, v.dark_bg, v.dark_fg));
            if (p.part) gpu.image_drop(p.part), p.part = 0, p.part_scale = 0;
        } else {
            if (p.whole || p.part || p.whole_failed || p.part_failed) v.drop(p);
            p.text.reset();
        }
    }
}

bool PdfTabs::hit(const PdfView& v, int px, int py) { return px >= v.x && py >= v.y && px < v.x + v.w && py < v.y + v.h; }

namespace {

// The last character typed into a field, taken off (a whole character; a
// password's bytes are wiped as they go).
template <typename S>
void erase_last(S& s) {
    auto off = [&] {
        s.back() = 0;
        s.pop_back();
    };
    while (!s.empty() && is_cont(static_cast<u8>(s.back()))) off();
    if (!s.empty()) off();
}

}  // namespace

// What is chosen, copied (by the reader, which has the text of every page;
// the clipboard gets it when it is done).
void PdfTabs::Impl::copy(PdfView& v) {
    if (!v.chosen() || !v.file) return;
    const PdfView::Place a = std::min(v.anchor, v.head), b = std::max(v.anchor, v.head);
    PdfJob j = page_job(PdfJob::kCopy, v.doc, v.file, a.page);
    j.at = a.at, j.page2 = b.page, j.at2 = b.at;
    post(finds, std::move(j));
}

// What is chosen, for a note: its text, and the words its link has of it
// (the app is told when the reader has them; `ask`: which note is asked).
void PdfTabs::Impl::save(PdfView& v, bool ask) {
    PdfView& in = v.chosen_in();
    if (!in.chosen() || !in.file) return host.say("Choose the passage first: drag over it, or v and the keys that move");
    const PdfView::Place a = std::min(in.anchor, in.head), b = std::max(in.anchor, in.head);
    PdfJob j = page_job(PdfJob::kPassage, v.doc, v.file, a.page);
    j.at = a.at, j.page2 = b.page, j.at2 = b.at, j.show = ask;
    post(finds, std::move(j));
    v.unchoose();
}

// The passages notes have of it looked for (those asked for before are stale).
void PdfTabs::Impl::places(PdfView& v) {
    ++v.find_serial_saved;
    if (v.passages.empty()) return v.saved.clear();
    if (!v.file || v.locked || v.pages.empty()) return;
    PdfJob j = page_job(PdfJob::kPlaces, v.doc, v.file, 0);
    j.passages = v.passages;
    j.serial = v.find_serial_saved;
    post(finds, std::move(j));
}

// A page pinned beside the others, where it is in the view.
void PdfTabs::Impl::pin(PdfView& v, int page) {
    auto p = std::make_unique<PdfView>();
    p->doc = v.doc | kPinned;
    p->path = v.path;
    p->gpu = &gpu;
    p->device_gen = v.device_gen;
    p->state = PdfView::kReady;
    p->file = v.file;
    // (The document's pages, but that one alone has a size: the others are not of this view.)
    const PdfView::Page& of = v.pages[static_cast<size_t>(page)];
    p->pages.resize(v.pages.size());
    for (PdfView::Page& none : p->pages) none.top = -1e9;
    p->pages[static_cast<size_t>(page)].w = of.w, p->pages[static_cast<size_t>(page)].h = of.h;
    p->only = page;
    p->arrange();
    p->top = std::max(0.0, v.top - of.top + kGap);
    v.pin = std::move(p);
}

// gy: what is chosen as a table, its cells (a line's runs of characters
// with a gap between them) put in columns by where they start across the
// page, a tab between them, a line a row (for the table view, or a C
// array). From the pages whose text has been read.
void PdfTabs::Impl::copy_table(PdfView& v) {
    if (!v.chosen()) return;
    const PdfView::Place a = std::min(v.anchor, v.head), b = std::max(v.anchor, v.head);
    struct Cell {
        float x;
        std::string text;
    };
    std::vector<std::vector<Cell>> rows;
    std::vector<float> starts;
    // (By where the characters are, not the order the text has them in: a
    // reader may give a table column by column. The rows: the band of the
    // page from the first chosen character's line to the last's; a row each
    // run of characters at one height.)
    for (int pg = a.page; pg <= b.page; ++pg) {
        const PdfText* t = v.boxed_text(pg);
        if (!t) continue;
        const u32 from = pg == a.page ? std::min(a.at, t->count() - 1) : 0, to = pg == b.page ? std::min(b.at, t->count()) : t->count();
        if (to <= from) continue;
        const float y0 = t->lines[static_cast<size_t>(t->line[from]) * 4 + 1], y1 = t->lines[static_cast<size_t>(t->line[to - 1]) * 4 + 3];
        struct Ch {
            float x0, x1, ym;
            std::string s;
        };
        std::vector<Ch> chs;
        for (u32 i = 0; i < t->count(); ++i) {
            const float* bx = &t->box[i * 4];
            const float ym = (bx[1] + bx[3]) / 2;
            if (ym < y0 || ym > y1) continue;
            std::string ch = t->text.substr(t->at[i], t->at[i + 1] - t->at[i]);
            if (ch == "\n" || ch == "\r" || ch == "\t" || ch == " " || bx[2] <= bx[0]) continue;
            chs.push_back({bx[0], bx[2], ym, std::move(ch)});
        }
        std::ranges::stable_sort(chs, [](const Ch& p, const Ch& q) { return p.ym < q.ym; });
        // Rows: characters whose middles are within half a line of the row's first.
        std::vector<std::vector<Ch>> bands;
        for (Ch& c : chs) {
            if (bands.empty() || c.ym - bands.back().front().ym > 3) bands.emplace_back();
            bands.back().push_back(std::move(c));
        }
        for (auto& band : bands) {
            std::ranges::stable_sort(band, [](const Ch& p, const Ch& q) { return p.x0 < q.x0; });
            rows.emplace_back();
            float last_x1 = -1e9f, width = 0;
            for (const Ch& c : band) {
                const float w = c.x1 - c.x0;
                const float gap = c.x0 - last_x1;
                if (rows.back().empty() || gap > std::max(width, w) * 1.5f) {
                    rows.back().push_back({c.x0, {}});
                    starts.push_back(c.x0);
                } else if (gap > std::max(width, w) * 0.25f) {
                    rows.back().back().text += ' ';  // (a space between words of a cell)
                }
                rows.back().back().text += c.s;
                last_x1 = c.x1, width = w;
            }
        }
    }
    // Columns: where cells start, those within a few points of each other one.
    std::ranges::sort(starts);
    std::vector<float> cols;
    for (const float x : starts)
        if (cols.empty() || x - cols.back() > 6) cols.push_back(x);
    std::string out;
    for (const auto& r : rows) {
        if (r.empty()) continue;
        std::vector<std::string> line(cols.size());
        for (const Cell& c : r) {
            size_t k = 0;
            for (size_t j = 0; j < cols.size(); ++j)
                if (cols[j] <= c.x + 6) k = j;
            std::string cell = c.text;
            while (!cell.empty() && cell.back() == ' ') cell.pop_back();
            line[k] += (line[k].empty() ? "" : " ") + cell;
        }
        while (!line.empty() && line.back().empty()) line.pop_back();
        for (size_t j = 0; j < line.size(); ++j) out += (j ? "\t" : "") + line[j];
        out += "\n";
    }
    copied = out;
    host.copy(out);
}

// What is typed in the field looked for, from the start (a newer find makes an older one stale).
void PdfTabs::Impl::find(PdfView& v) {
    PdfJob j = page_job(PdfJob::kFind, v.doc, v.file, 0);
    j.what = v.find;
    j.exact = v.find_exact, j.word = v.find_word;
    v.find_error.clear();
    if (v.find_regex && !v.find.empty()) {  // (a pattern: Vim's, as / takes it; whole words around it as \< \>)
        VimRegex::Options o;
        o.ignore_case = !v.find_exact;
        std::string why;
        j.re = VimRegex::compile(v.find_word ? "\\<\\%(" + v.find + "\\)\\>" : v.find, o, &why);
        if (!j.re) {
            v.find_error = why;
            v.found.clear();
            v.find_busy = false;
            ++v.find_serial;
            return;
        }
    }
    j.serial = ++v.find_serial;
    v.find_busy = !v.find.empty();
    if (v.find.empty()) v.found.clear();
    post_find(std::move(j));
}

// Text typed into the tab: its password, or what to find.
bool PdfTabs::text(PdfView& v, const char* text) {
    const size_t n = std::strlen(text);
    if (v.locked) {
        if (!v.unlocking && v.password.size() + n <= kMostPassword) v.password.insert(v.password.end(), text, text + n);
    } else if (v.finding) {
        v.find += text;
        impl_->find(v);
    } else {
        return false;
    }
    return true;
}

PdfTabs::Key PdfTabs::key(PdfView& v, const SDL_KeyboardEvent& k) {
    // Ctrl-O and Ctrl-I (Tab): back to where the view was before a jump, and forward again.
    if ((k.mod & SDL_KMOD_CTRL) && !(k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) && (k.key == SDLK_O || k.key == SDLK_I) && v.state == PdfView::kReady && !v.locked) {
        auto& from = k.key == SDLK_O ? v.back : v.ahead;
        auto& to = k.key == SDLK_O ? v.ahead : v.back;
        if (from.empty()) return Key::kTookKey;
        to.push_back(v.spot());
        v.to(from.back());
        from.pop_back();
        return Key::kTookKey;
    }
    // Finding: Alt+C its case as typed, Alt+W whole words, Alt+R a pattern (Vim's).
    if (v.finding && (k.mod & SDL_KMOD_ALT) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) && (k.key == SDLK_C || k.key == SDLK_W || k.key == SDLK_R)) {
        bool& mode = k.key == SDLK_C ? v.find_exact : k.key == SDLK_W ? v.find_word : v.find_regex;
        mode = !mode;
        impl_->find(v);
        return Key::kTookKey;
    }
    // (The editor's key is still the PDF's with some keys: Cmd on a Mac, Ctrl elsewhere.)
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) & ~kPrimaryMod) return Key::kNotMine;
    Impl& m = *impl_;
    const bool cmd = (k.mod & kPrimaryMod) != 0, shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (v.locked) {  // the password field has the keyboard
        if (cmd) return Key::kNotMine;
        switch (k.key) {
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (!v.unlocking && v.file) {
                    PdfJob j = page_job(PdfJob::kUnlock, v.doc, v.file, 0);
                    v.password.push_back(0);
                    j.password = std::move(v.password);  // (handed over, not copied)
                    v.password = Secret();
                    v.password.reserve(kMostPassword + 1);
                    v.unlocking = true;
                    v.lock_error.clear();
                    m.post(m.reads, std::move(j));
                }
                break;
            case SDLK_BACKSPACE: erase_last(v.password); break;
            case SDLK_ESCAPE: wipe(v.password); break;
            default: return Key::kText;
        }
        return Key::kTook;  // (these keys bring no text)
    }
    if (v.state != PdfView::kReady) return Key::kNotMine;
    const double mx = v.ax + v.aw / 2.0, my = v.ay + v.ah / 2.0;
    const TabLooks tl = m.host.looks();
    const double line = m.host.scroll_lines() * tl.font->cell_h() / v.scale, screen = std::max(line, v.ah / v.scale - 3 * line);
    const int now = v.current_page();
    auto step_found = [&](bool back) {
        if (v.found.empty()) return;
        v.current = back ? (v.current + v.found.size() - 1) % v.found.size() : (v.current + 1) % v.found.size();
        reveal_current(v);
    };
    // Cmd+F finds, Cmd+G and Cmd+Shift+G go to the next and the one
    // before, Cmd+C copies what is chosen, Cmd+A chooses all of it.
    if (cmd && (k.key == SDLK_F || k.key == SDLK_G || k.key == SDLK_C || k.key == SDLK_A)) {
        if (k.key == SDLK_F) v.finding = true;
        else if (k.key == SDLK_G) step_found(shift);
        else if (k.key == SDLK_C) m.copy(v.chosen_in());
        else v.unchoose(), v.anchor = {0, 0}, v.head = {static_cast<int>(v.pages.size()) - 1, ~0u};
        return Key::kTook;  // (a key with Cmd brings no text)
    }
    if (v.finding && !cmd) {  // the field has the keyboard, but for the keys that move the view
        switch (k.key) {
            case SDLK_RETURN:
            case SDLK_KP_ENTER: step_found(shift); break;
            case SDLK_ESCAPE:
                v.finding = v.find_busy = false;
                v.find.clear();
                v.found.clear();
                ++v.find_serial;
                m.find(v);
                break;
            case SDLK_BACKSPACE:
                erase_last(v.find);
                m.find(v);
                break;
            case SDLK_UP:
            case SDLK_DOWN:
            case SDLK_PAGEUP:
            case SDLK_PAGEDOWN:
            case SDLK_HOME:
            case SDLK_END:
                goto move;
            default: return Key::kText;
        }
        return Key::kTook;
    }
    // A key waiting for its letter: m{a-z} a mark, '{a-z} (or `) gone to; g then y.
    if (v.pending && !cmd) {
        const char was = std::exchange(v.pending, 0);
        const bool letter = k.key >= SDLK_A && k.key <= SDLK_Z && !shift;
        const char c = static_cast<char>('a' + (k.key - SDLK_A));
        if (was == 'm' && letter) {
            m.marks[v.path][c] = v.spot();
            return Key::kTookKey;
        }
        if ((was == '\'' || was == '`') && letter) {
            const auto& ms = m.marks[v.path];
            if (const auto it = ms.find(c); it != ms.end()) {
                v.jump();
                v.to(it->second);
            }
            return Key::kTookKey;
        }
        if (was == 'g' && k.key == SDLK_Y && v.visual) {  // gy: the chosen region as a table
            m.copy_table(v);
            v.visual = false;
            v.anchor = v.head = {};
            return Key::kTookKey;
        }
        if (was == 'g' && k.key == SDLK_G && !shift) {  // gg
            v.jump(), v.top = 0;
            v.clamp();
            return Key::kTookKey;
        }
        if (k.key == SDLK_ESCAPE) return Key::kTookKey;
    }
    if (!cmd && !v.finding && !v.outline_open && v.state == PdfView::kReady && !v.locked) {
        if (k.key == SDLK_S) return save(v, shift), Key::kTookKey;
        if (k.key == SDLK_2 && !shift) return spread(v), Key::kTookKey;
        if (k.key == SDLK_P && shift) return pin(v), Key::kTookKey;
        if (k.key == SDLK_M && !shift) return v.pending = 'm', Key::kTookKey;
        if ((k.key == SDLK_APOSTROPHE && !shift) || (k.key == SDLK_GRAVE && !shift)) return v.pending = k.key == SDLK_GRAVE ? '`' : '\'', Key::kTookKey;
        if (k.key == SDLK_I && !shift) {  // dark pages: drawn again, turned (or not)
            v.dark = !v.dark;
            for (PdfView::Page& p : v.pages) v.drop(p);
            if (v.dark) {
                const Theme& th = *m.host.looks().theme;
                std::copy(th.bg, th.bg + 3, v.dark_bg);
                std::copy(th.fg, th.fg + 3, v.dark_fg);
            }
            return Key::kTookKey;
        }
        if (k.key == SDLK_V && !shift && !v.visual) {  // keyboard selection: from the first line on show
            const int pg = now;
            const PdfText* t = v.boxed_text(pg);
            if (!t) return Key::kTookKey;
            u32 at = 0;
            const double in_page = v.top + kGap - v.pages[static_cast<size_t>(pg)].top;
            for (size_t l = 0; l < t->line_from.size(); ++l)
                if (t->line_to[l] > t->line_from[l] && t->lines[l * 4 + 1] >= in_page) {
                    at = t->line_from[l];
                    break;
                }
            v.unchoose();
            v.visual = true;
            v.vanchor = v.vhead = {pg, at};
            v.choose_visual();
            return Key::kTookKey;
        }
        if (v.visual) {
            const PdfText* t = v.boxed_text(v.vhead.page);
            PdfView::Place& hd = v.vhead;
            auto word = [&](u32 i) {
                if (!t || i >= t->count()) return false;
                const unsigned char ch = static_cast<unsigned char>(t->text[t->at[i]]);
                return std::isalnum(ch) || ch == '_' || ch >= 0x80;
            };
            // (a line's characters, and the one nearest x on it)
            auto nearest = [&](const PdfText& pt, size_t l, float xm) {
                u32 best = pt.line_from[l];
                float far = 1e30f;
                for (u32 i = pt.line_from[l]; i < pt.line_to[l]; ++i) {
                    const float d = std::abs((pt.box[i * 4] + pt.box[i * 4 + 2]) / 2 - xm);
                    if (d < far) far = d, best = i;
                }
                return best;
            };
            bool moved = true;
            switch (k.key) {
                case SDLK_ESCAPE:
                    v.visual = false;
                    v.anchor = v.head = {};
                    return Key::kTookKey;
                case SDLK_Y:
                    if (shift) break;
                    m.copy(v);
                    v.visual = false;
                    v.anchor = v.head = {};
                    return Key::kTookKey;
                case SDLK_G:
                    if (shift) break;
                    v.pending = 'g';
                    return Key::kTookKey;
                case SDLK_V:  // (again: from here on)
                    if (shift) moved = false;
                    else v.vanchor = hd;
                    break;
                case SDLK_L:
                case SDLK_RIGHT:
                    if (t && hd.at + 1 < t->count()) ++hd.at;
                    else if (v.boxed_text(hd.page + 1)) hd = {hd.page + 1, 0};
                    break;
                case SDLK_H:
                case SDLK_LEFT:
                    if (hd.at > 0) --hd.at;
                    else if (const PdfText* pt = v.boxed_text(hd.page - 1)) hd = {hd.page - 1, pt->count() - 1};
                    break;
                case SDLK_J:
                case SDLK_DOWN:
                case SDLK_K:
                case SDLK_UP: {
                    if (!t || hd.at >= t->count()) break;
                    const bool down = k.key == SDLK_J || k.key == SDLK_DOWN;
                    const float xm = (t->box[hd.at * 4] + t->box[hd.at * 4 + 2]) / 2;
                    // (the next line with text on it, on this page or the next one's first, the last one's last)
                    int l = t->line[hd.at] + (down ? 1 : -1);
                    while (l >= 0 && l < static_cast<int>(t->line_from.size()) && t->line_to[static_cast<size_t>(l)] <= t->line_from[static_cast<size_t>(l)]) l += down ? 1 : -1;
                    if (l >= 0 && l < static_cast<int>(t->line_from.size())) {
                        hd.at = nearest(*t, static_cast<size_t>(l), xm);
                    } else if (const PdfText* pt = v.boxed_text(hd.page + (down ? 1 : -1))) {
                        size_t pl = down ? 0 : pt->line_from.size() - 1;
                        while (pl < pt->line_from.size() && pt->line_to[pl] <= pt->line_from[pl]) pl += down ? 1 : static_cast<size_t>(-1);
                        if (pl < pt->line_from.size()) hd = {hd.page + (down ? 1 : -1), nearest(*pt, pl, xm)};
                    }
                    break;
                }
                case SDLK_W:
                    if (!t) break;
                    while (hd.at + 1 < t->count() && word(hd.at)) ++hd.at;
                    while (hd.at + 1 < t->count() && !word(hd.at)) ++hd.at;
                    break;
                case SDLK_B:
                    if (!t) break;
                    if (hd.at > 0) --hd.at;
                    while (hd.at > 0 && !word(hd.at)) --hd.at;
                    while (hd.at > 0 && word(hd.at - 1)) --hd.at;
                    break;
                case SDLK_0:
                case SDLK_HOME:
                    if (t && hd.at < t->count()) hd.at = t->line_from[static_cast<size_t>(t->line[hd.at])];
                    break;
                case SDLK_4:
                case SDLK_END:
                    if (k.key == SDLK_4 && !shift) {
                        moved = false;
                        break;
                    }
                    if (t && hd.at < t->count()) hd.at = t->line_to[static_cast<size_t>(t->line[hd.at])] - 1;
                    break;
                default: moved = false; break;
            }
            if (moved) {
                v.choose_visual();
                v.show_head();
                return Key::kTookKey;
            }
        }
        if (k.key == SDLK_G && !shift) return v.pending = 'g', Key::kTookKey;
    }
    if (k.key == SDLK_ESCAPE && !cmd && v.chosen_in().chosen()) {
        v.unchoose();
        return Key::kTookKey;
    }
    // The outline showing: j and k (and the arrows) move along it, Enter goes
    // to the entry, Esc (or o) puts it away.
    if (v.outline_open && !v.outline.empty() && !cmd) {
        const int n = static_cast<int>(v.outline.size());
        switch (k.key) {
            case SDLK_J:
            case SDLK_DOWN: v.outline_pick = std::min(n - 1, v.outline_pick + 1); return Key::kTookKey;
            case SDLK_K:
            case SDLK_UP: v.outline_pick = std::max(0, v.outline_pick - 1); return Key::kTookKey;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (v.outline_pick >= 0 && v.outline[static_cast<size_t>(v.outline_pick)].page >= 0) {
                    v.jump();
                    v.go_to(v.outline[static_cast<size_t>(v.outline_pick)].page, v.outline[static_cast<size_t>(v.outline_pick)].y);
                }
                return Key::kTookKey;
            case SDLK_ESCAPE: v.outline_open = false; return Key::kTookKey;
            default: break;
        }
    }
move:
    switch (k.key) {
        case SDLK_EQUALS:
        case SDLK_PLUS:
        case SDLK_KP_PLUS: v.zoom_to(v.scale * 1.25, mx, my); break;
        case SDLK_MINUS:
        case SDLK_KP_MINUS: v.zoom_to(v.scale * 0.8, mx, my); break;
        case SDLK_0:
        case SDLK_KP_0: v.zoom = 0; break;
        default:
            if (cmd) return Key::kNotMine;
            switch (k.key) {
                case SDLK_1:
                case SDLK_KP_1: v.zoom_to(tl.density, mx, my); break;
                case SDLK_9: {  // the page on show, all of it
                    const PdfView::Page& p = v.pages[static_cast<size_t>(now)];
                    const double tall = v.spread && static_cast<size_t>(now) + 1 < v.pages.size() ? std::max(p.h, v.pages[static_cast<size_t>(now) + 1].h) : p.h;
                    v.scale = v.zoom = std::min(v.aw / (v.spread ? v.doc_w : p.w + 2 * kGap), v.ah / (tall + 2 * kGap));
                    v.go_to(now, 0);
                    break;
                }
                case SDLK_O:
                    if (v.outline.empty()) return Key::kNotMine;
                    v.outline_open = !v.outline_open;
                    if (v.outline_open) {  // (the keyboard on the entry the view is in)
                        v.outline_pick = 0;
                        const double at_top = v.top + kGap;
                        for (size_t e = 0; e < v.outline.size(); ++e) {
                            const PdfHeading& o = v.outline[e];
                            if (o.page >= 0 && o.page < static_cast<int>(v.pages.size()) && v.pages[static_cast<size_t>(o.page)].top + o.y <= at_top + 1) v.outline_pick = static_cast<int>(e);
                        }
                    }
                    break;
                case SDLK_DOWN:
                case SDLK_J: v.top += line; break;
                case SDLK_UP:
                case SDLK_K: v.top -= line; break;
                case SDLK_LEFT:
                case SDLK_H: v.left -= line; break;
                case SDLK_RIGHT:
                case SDLK_L: v.left += line; break;
                case SDLK_SPACE:
                case SDLK_PAGEDOWN: v.top += shift && k.key == SDLK_SPACE ? -screen : screen; break;
                case SDLK_B:
                case SDLK_PAGEUP: v.top -= screen; break;
                case SDLK_N: v.go_to(now + (v.spread ? 2 : 1), 0); break;
                case SDLK_P: v.go_to(now - (v.spread ? 2 : 1), 0); break;
                case SDLK_HOME: v.jump(), v.top = 0; break;
                case SDLK_END: v.jump(), v.top = v.doc_h; break;
                case SDLK_G: v.jump(), v.top = shift ? v.doc_h : 0; break;  // (G; g waits for a second: gg)
                default: return Key::kNotMine;
            }
    }
    v.clamp();
    return Key::kTookKey;  // (a key's text is not typed after it)
}

// The wheel scrolls (as the text does); with Cmd (or Ctrl) it zooms, about
// the mouse. Over the outline, it scrolls the outline.
void PdfTabs::wheel(PdfView& v, const SDL_MouseWheelEvent& w, float mx, float my, SDL_Keymod mod) {
    if (v.state != PdfView::kReady || v.locked) return;
    if (v.ow > 0 && mx < v.ox + v.ow) {
        const bool precise = w.y != std::floor(w.y);
        v.outline_rest = precise ? v.outline_rest - w.y : 0;  // (a trackpad's small steps add up to a row)
        const int step = precise ? static_cast<int>(v.outline_rest) : static_cast<int>(-w.y * 3);
        if (precise) v.outline_rest -= static_cast<float>(step);
        v.outline_top = static_cast<u32>(std::max<i64>(0, static_cast<i64>(v.outline_top) + step));
    } else if (PdfView& at = v.under(mx); mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) {
        at.zoom_to(at.scale * std::pow(1.1, w.y), mx, my);
    } else {
        const TabLooks tl = impl_->host.looks();
        const bool precise = w.y != std::floor(w.y) || w.x != std::floor(w.x);
        const double step = (precise ? 10.0 * tl.scale : impl_->host.scroll_lines() * tl.font->cell_h()) / at.scale;
        at.left += w.x * step;
        at.top -= w.y * step;
        at.clamp();
    }
}

void PdfTabs::pinch(PdfView& v, float by, float mx, float my) {
    if (PdfView& at = v.under(mx); v.state == PdfView::kReady && !v.locked && by > 0) at.zoom_to(at.scale * by, mx, my);
}

// A click gives the tab the keyboard (the app's to do). On text, a drag
// chooses it (two clicks a word, three a line); elsewhere it moves the
// pages. A click on a link follows it when the mouse is let go, if it has
// not moved; one on an entry of the outline goes there.
void PdfTabs::mouse_down(PdfView& tab, const SDL_MouseButtonEvent& b, float px, float py) {
    PdfView& v = tab.under(px);  // (the page pinned is chosen from and moved as the others are)
    if (b.button != SDL_BUTTON_LEFT) return;
    if (v.state != PdfView::kReady || v.locked) return;
    if (v.ow > 0 && px < v.ox + v.ow) {
        const int r = (static_cast<int>(py) - v.oy - v.opad_y) / impl_->host.looks().font->cell_h();
        const size_t k = v.outline_top + static_cast<size_t>(std::max(0, r)) - 1;
        if (r >= 1 && k < v.outline.size() && v.outline[k].page >= 0) v.jump(), v.go_to(v.outline[k].page, v.outline[k].y), v.outline_pick = static_cast<int>(k);
        return;
    }
    if (py >= v.ay + v.ah) return;  // (the row at the bottom)
    // A link under it (on a page whose links have been read).
    v.press_page = v.press_link = -1;
    v.press_x = px, v.press_y = py;
    v.moved = false;
    for (size_t k = 0; k < v.pages.size() && v.press_link < 0; ++k) {
        const PdfView::Page& p = v.pages[k];
        if (!p.text) continue;
        const double u = (px - v.page_x(p)) / v.scale, w = (py - v.page_y(p)) / v.scale;
        for (size_t i = 0; i < p.text->links.size(); ++i) {
            const float* bx = p.text->links[i].box;
            if (u >= bx[0] && u < bx[2] && w >= bx[1] && w < bx[3]) {
                v.press_page = static_cast<int>(k), v.press_link = static_cast<int>(i);
                break;
            }
        }
    }
    PdfView::Place at;
    tab.unchoose();
    if (v.place_at(px, py, &at, true)) {
        const PdfText& t = *v.pages[static_cast<size_t>(at.page)].text;
        if (b.clicks >= 3 && t.count() > 0) {  // its line
            const size_t l = static_cast<size_t>(t.line[std::min(at.at, t.count() - 1)]);
            v.anchor = {at.page, t.line_from[l]};
            v.head = {at.page, t.line_to[l]};
        } else if (b.clicks == 2 && at.at < t.count()) {  // its word
            auto word = [&](u32 i) {
                const u8 c = static_cast<u8>(t.text[t.at[i]]);
                return c >= 0x80 || std::isalnum(c) || c == '_' || c == '\'';
            };
            u32 a = at.at, e = at.at;
            if (!word(a) && a > 0 && word(a - 1)) a = e = a - 1;
            while (a > 0 && word(a - 1)) --a;
            while (e < t.count() && word(e)) ++e;
            v.anchor = {at.page, a};
            v.head = {at.page, std::max(e, a + 1)};
        } else {
            v.anchor = v.head = at;
            v.selecting = true;
        }
        return;
    }
    v.dragging = true;
    v.drag_x = px, v.drag_y = py;
}

bool PdfTabs::held(const PdfView& v) { return v.dragging || v.selecting || (v.pin && held(*v.pin)); }

void PdfTabs::mouse_motion(PdfView& tab, float px, float py) {
    PdfView& v = tab.pin && held(*tab.pin) ? *tab.pin : tab;
    const float scale = impl_->host.looks().scale;
    if (std::abs(px - v.press_x) > 3 * scale || std::abs(py - v.press_y) > 3 * scale) v.moved = true;
    if (v.selecting) {
        PdfView::Place at;
        if (v.place_at(px, py, &at, false)) v.head = at;
    } else if (v.state == PdfView::kReady) {
        v.left -= (px - v.drag_x) / v.scale;
        v.top -= (py - v.drag_y) / v.scale;
        v.clamp();
    }
    v.drag_x = px, v.drag_y = py;
}

void PdfTabs::mouse_up(PdfView& tab) {
    PdfView& v = tab.pin && (held(*tab.pin) || tab.pin->press_link >= 0) ? *tab.pin : tab;
    if (v.press_link >= 0 && !v.moved && v.press_page < static_cast<int>(v.pages.size())) {
        const PdfView::Page& p = v.pages[static_cast<size_t>(v.press_page)];
        if (p.text && static_cast<size_t>(v.press_link) < p.text->links.size()) {
            const PdfLink& l = p.text->links[static_cast<size_t>(v.press_link)];
            if (!l.url.empty()) {  // (the web, through the system's opener)
                impl_->opened = l.url;
                impl_->host.open_url(l.url);
            } else {
                tab.jump();  // (a pinned page's too: that one stays)
                tab.go_to(l.page, l.y);
            }
            tab.unchoose();
            impl_->host.redraw();
        }
    }
    v.press_page = v.press_link = -1;
    v.dragging = v.selecting = false;
}

bool PdfTabs::busy(std::span<PdfView* const> all) const {
    for (const PdfView* const v : all)
        if (v->state == PdfView::kReading || v->again) return true;
    std::lock_guard l(impl_->mu);
    return !impl_->reads.empty() || !impl_->draws.empty() || !impl_->finds.empty() || impl_->working || !impl_->done.empty();
}

// A PDF tab (the first in front), as the tests see it.
bool PdfTabs::locked(const PdfView& v) { return v.locked; }

int PdfTabs::pages(const PdfView& v) { return v.state == PdfView::kReady && !v.locked ? static_cast<int>(v.pages.size()) : 0; }

int PdfTabs::page(const PdfView& v) { return pages(v) ? v.current_page() : -1; }

void PdfTabs::show(PdfView& v, int page, const std::string& find) {
    if (!find.empty()) {
        v.finding = true;
        v.find = find;
        v.find_regex = v.find_word = v.find_exact = false;
    }
    if (pages(v) == 0) {  // (once it has been read; what is looked for is then too)
        v.want_page = page;
        return;
    }
    v.jump();
    v.go_to(page, 0);
    if (!find.empty()) impl_->find(v);
}

void PdfTabs::show(PdfView& v, const PdfPassage& p) {
    if (pages(v) == 0) {  // (once it has been read)
        v.want_page = p.page;
        v.want_passage.assign(1, p);
        return;
    }
    v.jump();
    v.go_to(p.page, 0);
    if (p.start.empty()) return;
    PdfJob j = page_job(PdfJob::kPlaces, v.doc, v.file, 0);
    j.passages.push_back(p);
    j.show = true;
    impl_->post(impl_->finds, std::move(j));
}

void PdfTabs::passages(PdfView& v, const std::vector<PdfPassage>& have) {
    if (v.passages == have) return;
    v.passages = have;
    impl_->places(v);
}

void PdfTabs::save(PdfView& v, bool ask) {
    if (pages(v) > 0) impl_->save(v, ask);
}

// Two pages side by side, or one under another again, fitted to the width,
// the page on show staying.
void PdfTabs::spread(PdfView& v) {
    if (pages(v) == 0) return;
    const int page = v.current_page();
    const double into = std::clamp(v.top - v.pages[static_cast<size_t>(page)].top, -kGap, v.pages[static_cast<size_t>(page)].h);
    v.spread = !v.spread;
    v.arrange();
    v.zoom = 0;
    v.go_to(page, into + kGap);
}

void PdfTabs::pin(PdfView& v) {
    if (pages(v) == 0) return;
    if (v.pin) v.pin.reset();
    else impl_->pin(v, v.current_page());
}

void PdfTabs::go_page(PdfView& v, int page) {
    if (pages(v) == 0) return;
    v.jump();
    v.go_to(page, 0);
}

void PdfTabs::go_point(PdfView& v, int page, double y) {
    if (pages(v) == 0) return show(v, page, {});  // (not read yet: the page, once it is)
    v.jump();
    v.go_to(page, std::max(0.0, y - v.ah / v.scale / 3.0));
}

bool PdfTabs::point_at(const PdfView& tab, float px, float py, int* page, double* x, double* y) {
    const PdfView& v = tab.under(px);
    if (v.state != PdfView::kReady || v.locked || v.scale <= 0) return false;
    for (size_t k = 0; k < v.pages.size(); ++k) {
        const PdfView::Page& p = v.pages[k];
        const double u = (px - v.page_x(p)) / v.scale, w = (py - v.page_y(p)) / v.scale;
        if (u < 0 || u > p.w || w < 0 || w > p.h) continue;
        *page = static_cast<int>(k), *x = u, *y = w;
        return true;
    }
    return false;
}

std::string PdfTabs::dump(const PdfView& v) const {
    const float density = impl_->host.looks().density;
    if (v.state == PdfView::kReading) return leaf_of(v.path) + ": reading";
    if (v.state == PdfView::kFailed) return leaf_of(v.path) + ": failed (" + v.error + ")";
    if (v.locked)  // (never the password: how many letters it has)
        return leaf_of(v.path) + ": locked, " + std::to_string(v.password.size()) + " typed" + (v.lock_error.empty() ? "" : " (" + v.lock_error + ")");
    std::string drawn;
    for (size_t k = 0; k < v.pages.size(); ++k)
        if (v.pages[k].whole) drawn += (drawn.empty() ? "" : ",") + std::to_string(k + 1) + (v.pages[k].part ? "+" : "");
    char b[256];
    std::snprintf(b, sizeof b, "ready, %zu pages, page %d, zoom %d%%, drawn %s, top %.0f", v.pages.size(), v.current_page() + 1, static_cast<int>(std::lround(v.scale / density * 100)),
                  drawn.empty() ? "none" : drawn.c_str(), v.top);
    std::string out = leaf_of(v.path) + ": " + b;
    if (v.finding) {
        out += ", find \"" + v.find + "\": ";
        if (v.found.empty()) out += "none";
        for (size_t k = 0; k < v.found.size(); ++k)
            out += (k ? " " : "") + std::string(k == v.current ? "*" : "") + "p" + std::to_string(v.found[k].page + 1) + "@" + std::to_string(v.found[k].at);
    }
    if (v.chosen()) {
        const PdfView::Place a = std::min(v.anchor, v.head), e = std::max(v.anchor, v.head);
        out += ", chosen p" + std::to_string(a.page + 1) + "@" + std::to_string(a.at) + " to p" + std::to_string(e.page + 1) + "@" + (e.at == ~0u ? "end" : std::to_string(e.at));
    }
    if (v.spread) out += ", two side by side";
    if (v.pin) out += ", page " + std::to_string(v.pin->only + 1) + " pinned";
    if (v.pin && v.pin->chosen()) out += " (chosen from)";
    for (size_t k = 0; k < v.saved.size(); ++k)
        out += (k ? " " : ", in notes ") + (v.saved[k].page < 0 ? std::string("not there") : "p" + std::to_string(v.saved[k].page + 1) + "@" + std::to_string(v.saved[k].at) + "-p" + std::to_string(v.saved[k].page2 + 1) + "@" + std::to_string(v.saved[k].at2));
    return out;
}

// What the tests ask of a PDF tab: what Cmd+C copied and the web address a
// link opened (a scripted run has neither clipboard nor browser), its
// outline (> the entry the view is in, + if its box shows), and where a
// page's text is.
std::string PdfTabs::dump_more(const PdfView* vp, std::string_view what) const {
    if (what == "clip") return "copied: " + impl_->copied;
    if (what == "opened") return "opened: " + (impl_->opened.empty() ? std::string("nothing") : impl_->opened);
    if (!vp) return "no PDF tab";
    if (what.starts_with("pin:")) {  // (the page pinned: where it is, or "pin:TEXT", where TEXT is on it)
        if (!vp->pin) return "none";
        const std::string page = std::to_string(vp->pin->only + 1);
        return what == "pin:" ? page + " " + page_rect(*vp->pin, vp->pin->only + 1) : dump_more(vp->pin.get(), page + std::string(what.substr(3)));
    }
    const PdfView& v = *vp;
    if (what == "outline") {
        if (v.outline.empty()) return "no outline";
        std::string out = v.outline_open ? "+" : "";
        for (size_t e = 0; e < v.outline.size(); ++e) {
            const PdfHeading& o = v.outline[e];
            out += std::string(v.outline_open && static_cast<int>(e) == v.outline_pick ? ">" : "") + std::string(static_cast<size_t>(o.depth) * 2, ' ') + o.title + " (page " + std::to_string(o.page + 1) + ") ;; ";
        }
        return out;
    }
    // "N:TEXT": where TEXT is on page N, in window pixels x0,y0,x1,y1 (its first line's box).
    const size_t colon = what.find(':');
    const int page = std::atoi(std::string(what.substr(0, colon)).c_str()) - 1;
    if (colon == std::string_view::npos || page < 0 || page >= static_cast<int>(v.pages.size())) return "none";
    const PdfView::Page& p = v.pages[static_cast<size_t>(page)];
    if (!p.text || !p.text->boxed()) return "not read";
    const PdfText& t = *p.text;
    const size_t b = t.text.find(what.substr(colon + 1));
    if (b == std::string::npos || colon + 1 == what.size()) return "not there";
    const u32 a = t.char_at(b), e = t.char_at(b + what.size() - colon - 2);
    const double left = v.page_x(p), top = v.page_y(p);
    const float* lb = &t.lines[static_cast<size_t>(t.line[a]) * 4];
    char out[128];
    std::snprintf(out, sizeof out, "%ld,%ld,%ld,%ld", std::lround(left + t.box[a * 4] * v.scale), std::lround(top + lb[1] * v.scale), std::lround(left + t.box[e * 4 + 2] * v.scale),
                  std::lround(top + lb[3] * v.scale));
    return out;
}

// Where page `page` (from 1) is drawn: x0,y0,x1,y1 (for the tests).
std::string PdfTabs::page_rect(const PdfView& v, int page) {
    if (page < 1 || page > static_cast<int>(v.pages.size())) return "none";
    const PdfView::Page& p = v.pages[static_cast<size_t>(page - 1)];
    const long left = std::lround(v.page_x(p)), top = std::lround(v.page_y(p));
    return std::to_string(left) + "," + std::to_string(top) + "," + std::to_string(left + std::lround(p.w * v.scale)) + "," + std::to_string(top + std::lround(p.h * v.scale));
}

}  // namespace blit
