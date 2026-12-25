// The Markdown preview: a tab beside a Markdown file that shows it drawn
// (headings, emphasis, lists, tables, code, Mermaid diagrams: markdown.cpp,
// diagram.cpp; pictures: appimage.cpp), kept up to date as it is typed in,
// and scrolled to where the file's cursor is. Cmd+Shift+V opens it; it is
// read only. Pictures are read from files beside it (or anywhere on its
// machine); those on the web stay a link, unless markdown.web_pictures says
// to fetch them (appimage.cpp keeps them in blit's cache).
//
// The text is drawn into rows on a thread of its own (Worker): a key
// typed in the file only copies the text and hands it over, and the
// preview takes the new rows on a frame soon after. (Drawn in the frame, a
// README of 1,600 lines made each key cost 1.7 ms instead of 41 µs.) Code
// blocks are coloured there too, by the editor's grammars, the theme's
// colours of a few kinds of token standing for all of them.
//
// A notebook's view is one of these too (nbview.cpp draws it, on the same
// thread): beside the script of its cells, opened with it, following its
// cursor from cell to cell; a click on a cell takes the cursor there.
// Typing in one cell draws only that one again: the worker keeps the rest
// (NbCache), and each output's pictures are written to blit's cache once,
// named by what is in them, and shown from there as any picture is.
//
// Mermaid diagrams are laid out and drawn on that thread too, as pictures
// (diagram.hpp), in the theme's colours and the editor's font, at the size
// they are shown at. The worker keeps the diagrams it drew lately, so that
// typing elsewhere in the file never draws one again; the preview hands
// their pixels to the pictures (appimage.cpp) by a name made from all that
// went into them. Math is drawn the same way (mathdraw.hpp), a picture to
// each formula, over the blanks the text has for it.
#include <SDL3/SDL.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>

#include "appcite.hpp"
#include "appmarkdown.hpp"
#include "doc.hpp"
#include "lspaccess.hpp"
#include "appnotelinks.hpp"
#include "appnoteresults.hpp"
#include "noteembed.hpp"
#include "notemd.hpp"
#include "noteoutput.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "appdocs.hpp"
#include "appnotebook.hpp"
#include "apparch.hpp"
#include "grammars.hpp"
#include "picturestore.hpp"
#include "uipaint.hpp"
#include "fsio.hpp"
#include "diagram.hpp"
#include "diagramlang.hpp"
#include "diagrampage.hpp"
#include "markdown.hpp"
#include "mdparse.hpp"
#include "pdfpassage.hpp"
#include "picturelink.hpp"
#include "nbview.hpp"
#include "mathdraw.hpp"
#include "remote.hpp"
#include "syntax.hpp"
#include "textbox.hpp"
#include "uri.hpp"
#include "utf8.hpp"
#include "wake.hpp"

namespace blit {

// A diagram drawn: its pixels (or the mistake in it); a formula, too.
struct MdDiagramPicture {
    std::vector<u8> rgba;
    int w = 0, h = 0;
    std::string error;
    u64 used = 0;  // (the worker's count when it was last asked for)
};

struct MdView {
    std::vector<std::string> row_texts;  // (each row of the box as text, at its columns: for its block-character bars, FrameAccess::glyph_line)
    u64 source = 0;  // the document it shows
    std::shared_ptr<const MdPage> page;  // or what a feature gave it to show (the source is then its own tab), and how many times
    u64 pages = 0;
    bool notebook = false;  // a notebook's view (the source is the script of its cells)
    std::vector<MdRow> rows;
    std::vector<u32> heads;  // a notebook's: the line each of its cells starts on, as drawn
    u64 asked_nb = ~0ull;    // (and its outputs' generation, as last handed over)
    u64 followed_head = ~0ull;  // (the cell it last followed the cursor into)
    bool at_cell = false;       // (and that cell's top was put at its top: kept there as the rows change)
    // What the text was last handed to the worker at: its revision, the
    // width and height, and the pictures' generation (asked again when one
    // of them changes); how many times rows have come; whether they have
    // just come.
    u64 asked_rev = ~0ull, asked_pictures = ~0ull, asked_look = 0;
    u32 asked_width = 0, asked_tall = 0;
    bool asked_web = false;
    bool cites = false;    // its text may have citations; and the entries' generation it was last drawn with
    u64 asked_cites = 0;
    // A note's: the notes it embeds, as last drawn; what those and the
    // folder were then (NoteLinksFeature::showing_gen); and when it was, if
    // a file it names was not there: looked for again a while after.
    std::vector<std::string> embeds, results;  // (and its live results: their blocks)
    u64 asked_notes = 0, missing_ns = 0;
    std::string of;  // (the file it is of, whole, as it was drawn last)
    u64 renders = 0;
    bool fresh = false;
    // The raised and lowered characters its font can draw (markdown.hpp),
    // and the font that was asked of.
    static constexpr u8 kNoGlyphs = 0x80;
    u8 glyphs = kNoGlyphs;
    std::string glyphs_font;
    std::string base;               // the folder its pictures are found from
    std::vector<std::string> pics;  // the pictures its text names (their files)
    std::map<std::string, std::shared_ptr<const MdDiagramPicture>> diagrams;  // its diagrams' and formulas' pictures, by name
    const ThemeColors* coloured = nullptr;  // the theme its colours were taken from
    float coloured_bg[3] = {-1, -1, -1};
    u32 top = 0;           // the first row shown
    u64 followed = ~0ull;  // the source's line it was last scrolled to
    u64 start = ~0ull;     // in place of its file: the line at the file's top then, to be at its own (until rows come)
    u32 placed = 0;        // and the row that was put there
    u32 slide = 0;         // presenting: the row its last slide starts at, as last gone through
    double wheel = 0;      // a touchpad's fractions of a row, kept
    // As drawn: the cells, where, and the links in them.
    TextBox box;
    u64 key = 0;
    int x = 0, y = 0, pad_x = 0, pad_y = 0;
    u32 cols = 0, shown = 0;
    float palette[32][4] = {};
    float tones[8][4] = {};
    struct Hit {
        u32 row, c0, c1;
        std::string link;
    };
    std::vector<Hit> hits;
};

namespace {

constexpr u32 kMargin = 2;  // columns kept clear at either side
constexpr u64 kLookAgain = 2'000'000'000;  // how long after a note's picture was not found it is looked for again
constexpr u64 kPieces = NoteResultsFeature::kSplit;  // (a split's pieces to the worker, beside the previews' tabs)
constexpr u32 kTop = 1;     // rows kept clear above the text (it does not start against the tab bar)

// The theme's colour for the first of these captures it gives one to (else `otherwise`).
Rgb pick(const ThemeColors& tc, std::initializer_list<const char*> captures, Rgb otherwise) {
    for (const char* c : captures) {
        const Rgb col = tc.syntax_style(c).color;
        if (col.r != tc.foreground.r || col.g != tc.foreground.g || col.b != tc.foreground.b) return col;
    }
    return otherwise;
}

void colours(const ThemeColors& tc, const float* bg, MdView& v) {
    auto set = [&](u32 i, Rgb c) {
        v.palette[i][0] = c.r, v.palette[i][1] = c.g, v.palette[i][2] = c.b, v.palette[i][3] = 1;
    };
    set(kMdText, tc.foreground);
    // The headings' colours: the one the theme names for that level
    // (markup.heading.2) where it does. Most name one for all headings, or
    // none: then the first level has it, and each level under it the first of
    // a few of the theme's other colours that no level above has, so that
    // the levels can be told apart.
    Rgb heads[4];
    int levels = 0;
    auto heading = [&](const char* capture, std::initializer_list<const char*> others, Rgb otherwise) {
        Rgb c = otherwise;
        const auto own = std::ranges::find_if(tc.syntax, [&](const ThemeColors::Entry& e) { return e.capture == capture && e.has_color; });
        if (own != tc.syntax.end()) {
            c = own->color;
        } else {
            for (const char* o : others) {
                const Rgb t = tc.syntax_style(o).color;
                const bool is_text = t.r == tc.foreground.r && t.g == tc.foreground.g && t.b == tc.foreground.b;
                const bool taken = std::any_of(heads, heads + levels, [&](const Rgb& h) { return std::abs(h.r - t.r) + std::abs(h.g - t.g) + std::abs(h.b - t.b) < 0.15f; });
                if (is_text || taken) continue;
                c = t;
                break;
            }
        }
        return heads[levels++] = c;
    };
    set(kMdHeading1, heading("markup.heading.1", {"markup.heading", "keyword"}, tc.accent));
    set(kMdHeading2, heading("markup.heading.2", {"function", "type", "keyword", "string"}, tc.info));
    set(kMdHeading3, heading("markup.heading.3", {"type", "string", "constant", "function", "keyword"}, tc.hint));
    set(kMdHeading, heading("markup.heading.4", {"keyword", "constant", "string", "type", "function"}, tc.warning));
    set(kMdCode, pick(tc, {"markup.raw", "string"}, tc.foreground));
    set(kMdLink, pick(tc, {"markup.link.url", "markup.link", "string.special.url", "function"}, tc.info));
    set(kMdQuote, pick(tc, {"markup.quote", "comment"}, tc.muted));
    set(kMdMuted, tc.muted);
    set(kMdAccent, tc.accent);
    set(kMdBorder, pick(tc, {"type", "function"}, tc.accent));
    set(kMdEdge, tc.muted);
    set(kMdLabel, pick(tc, {"string", "constant"}, tc.hint));
    set(kMdError, tc.error);
    set(kMdSlice0, pick(tc, {"function"}, tc.info));
    set(kMdSlice1, pick(tc, {"string"}, tc.warning));
    set(kMdSlice2, pick(tc, {"type"}, tc.hint));
    set(kMdSlice3, pick(tc, {"keyword"}, tc.error));
    set(kMdCodeKeyword, pick(tc, {"keyword"}, tc.accent));
    set(kMdCodeString, pick(tc, {"string"}, tc.foreground));
    set(kMdCodeComment, pick(tc, {"comment"}, tc.muted));
    set(kMdCodeFunction, pick(tc, {"function"}, tc.foreground));
    set(kMdCodeType, pick(tc, {"type"}, tc.foreground));
    set(kMdCodeConstant, pick(tc, {"number", "constant", "boolean"}, tc.foreground));
    set(kMdCodeOperator, pick(tc, {"operator", "punctuation"}, tc.foreground));
    set(kMdCodePlain, tc.foreground);
    set(kMdAnsiGreen, pick(tc, {"string", "markup.inserted"}, tc.hint));
    set(kMdAnsiYellow, tc.warning);
    set(kMdAnsiBlue, tc.info);
    set(kMdAnsiMagenta, pick(tc, {"keyword", "constant"}, tc.accent));
    set(kMdAnsiCyan, pick(tc, {"type", "function"}, tc.info));
    // (a diff's added lines in the Git views' colour: the theme's for them, else its blue)
    const Rgb plus = tc.syntax_color("diff.plus");
    set(kMdAdded, plus.r == tc.foreground.r && plus.g == tc.foreground.g && plus.b == tc.foreground.b ? tc.info : plus);
    // Backgrounds: the text's own, a little towards its colour (an
    // error's, towards the theme's colour for errors).
    auto tone = [&](u32 i, float k, u32 to = kMdText) {
        for (int c = 0; c < 3; ++c) v.tones[i][c] = bg[c] + (v.palette[to][c] - bg[c]) * k;
        v.tones[i][3] = 1;
    };
    tone(kMdCodeTone, 0.07f);
    tone(kMdHeaderTone, 0.12f);
    tone(kMdNodeTone, 0.05f);
    tone(kMdErrorTone, 0.12f, kMdError);
    tone(kMdMarkTone, 0.3f, kMdAnsiYellow);  // (a highlighter's)
}

// The preview's ink for a capture of a highlight query: by the first part
// of its name, the few kinds of token it tells apart.
u8 code_ink(std::string_view capture) {
    const std::string_view head = capture.substr(0, capture.find('.'));
    static const struct {
        std::string_view name;
        u8 ink;
    } kinds[] = {
        {"keyword", kMdCodeKeyword}, {"conditional", kMdCodeKeyword}, {"repeat", kMdCodeKeyword}, {"include", kMdCodeKeyword},
        {"exception", kMdCodeKeyword}, {"preproc", kMdCodeKeyword}, {"storageclass", kMdCodeKeyword},
        {"string", kMdCodeString}, {"character", kMdCodeString}, {"escape", kMdCodeString},
        {"comment", kMdCodeComment},
        {"function", kMdCodeFunction}, {"method", kMdCodeFunction}, {"constructor", kMdCodeFunction},
        {"type", kMdCodeType}, {"module", kMdCodeType}, {"namespace", kMdCodeType}, {"attribute", kMdCodeType},
        {"number", kMdCodeConstant}, {"float", kMdCodeConstant}, {"boolean", kMdCodeConstant}, {"constant", kMdCodeConstant},
        {"operator", kMdCodeOperator}, {"punctuation", kMdCodeOperator}, {"delimiter", kMdCodeOperator},
    };
    for (const auto& k : kinds)
        if (head == k.name) return k.ink;
    return kMdCodePlain;
}

}  // namespace

bool markdown_code_colours(std::string_view word, std::string_view code, std::span<const GrammarSource> grammars, const SyntaxOptions& opt, std::vector<u8>* inks) {
    const std::string lang = Syntax::language_named(word, grammars, opt);
    std::vector<u8> styles;
    std::vector<std::string> names;
    if (lang.empty() || !Syntax::highlight_text(lang, code, opt, &styles, &names)) return false;
    std::vector<u8> by_style(names.size(), kMdCodePlain);
    for (size_t s = 1; s < names.size(); ++s) by_style[s] = code_ink(names[s]);
    inks->resize(styles.size());
    for (size_t k = 0; k < styles.size(); ++k) (*inks)[k] = styles[k] < by_style.size() ? by_style[styles[k]] : static_cast<u8>(kMdCodePlain);
    return true;
}

namespace {

// The size of a picture known to the worker: read (and its own size), or
// not to be shown (being read, or it cannot be).
struct PicSize {
    bool ready = false;
    int w = 0, h = 0;
    bool failed = false;
};

// A notebook's pictures in blit's cache not shown for 30 days, let go of
// (each one shown has its time set again when it is kept: those in use stay).
void prune_pictures(const std::string& dir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::file_time_type old = fs::file_time_type::clock::now() - std::chrono::days(30);
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->path().filename().string().starts_with("nb-")) continue;
        std::error_code e;
        if (const fs::file_time_type t = it->last_write_time(e); !e && t < old) fs::remove(it->path(), e);
    }
}

// A notebook's picture (an output's bytes) kept in blit's cache, named by
// what is in it: its file ("" if it cannot be written). Written once, and
// put in place whole (a reader never sees half of it, nor another blit's
// half). (On the worker; the first time in a run, those long unused go.)
}  // namespace

std::string markdown_keep_picture(std::string_view bytes, std::string_view kind) {
    if (bytes.empty()) return {};
    u64 h = 1469598103934665603ull;
    for (const char c : bytes) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    char name[48];
    std::snprintf(name, sizeof name, "nb-%016llx.%.*s", static_cast<unsigned long long>(h), static_cast<int>(kind.size()), kind.data());
    const std::string dir = cache_dir();
    if (dir.empty()) return {};
    static std::once_flag pruned;
    std::call_once(pruned, [&] { prune_pictures(dir + "/pictures"); });
    const std::string path = dir + "/pictures/" + name;
    if (fs_kind(path) == 1) {
        std::error_code e;
        const auto now = std::filesystem::file_time_type::clock::now();
        if (const auto t = std::filesystem::last_write_time(path, e); !e && t < now - std::chrono::days(1)) std::filesystem::last_write_time(path, now, e);
        return path;
    }
    std::string err;
    const std::string part = path + ".part" + std::to_string(::getpid());
    if (!fs_mkdirs(dir + "/pictures", &err) || !fs_write(part, bytes, &err) || std::rename(part.c_str(), path.c_str()) != 0) {
        std::remove(part.c_str());
        return {};
    }
    return path;
}

namespace {

void wake() {
    post_wake(Wake::kMarkdown);
}

}  // namespace

// The preview's inks for a theme, `ink` kMdInkCount of them (the table
// tab's charts, drawn as its diagrams are).
void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]) {
    MdView v;
    colours(tc, bg, v);
    for (u32 i = 0; i < kMdInkCount; ++i) std::copy(v.palette[i], v.palette[i] + 3, ink[i]);
}

struct MarkdownFeature::Worker {
    // A piece of a file drawn by itself: its text, or a formula in a line, in an ink.
    struct PieceAsk {
        std::string text;
        bool formula = false;
        u8 ink = kMdText;
        u32 indent = 0;  // (columns fewer than the rest has)
        auto operator<=>(const PieceAsk&) const = default;
    };
    struct PieceDone {
        PieceAsk of;
        std::vector<MdRow> rows;
        MdPic pic;  // a formula's (no columns: it cannot be drawn)
        std::map<std::string, std::shared_ptr<const MdDiagramPicture>> diagrams;
        std::vector<std::string> results;  // the live results in it
    };
    struct Job {
        u64 view = 0;  // the preview's document
        u64 rev = 0, pictures = 0;
        u32 width = 0, tall = 0;
        std::string text, base;
        bool web = false;  // pictures on the web fetched (markdown.web_pictures)
        std::shared_ptr<NoteSources> notes;  // a note of the notes folder: what it embeds is found with these (null: it is none)
        std::string note;                    // (and which it is)
        CiteLook cites;    // the entries its citations name (citations.hpp; no book: there are none yet)
        double density = 1;
        int cw = 1, ch = 1, baseline = 0;
        std::map<std::string, PicSize> known;  // pictures asked about before
        // Code blocks coloured (not the first time: then it is drawn in
        // the frame, and comes again coloured), and where grammars are.
        bool colour = false;
        SyntaxOptions syntax;
        std::vector<GrammarSource> grammars;
        // A notebook's view: the text is the script of its cells, these
        // their outputs (notebook.hpp), its code in this language.
        std::shared_ptr<const std::vector<NotebookCell>> notebook;
        std::shared_ptr<const std::map<std::string, std::string>> widgets;  // (its widgets in a line each)
        std::string lang;
        // Diagrams: the colours, the font (its file, and its size in pixels),
        // and the fonts for characters it lacks.
        DiagramPalette palette;
        std::string font_path;
        int font_index = 0;
        std::vector<FontFile> fallbacks;
        float font_px = 26;
        u8 glyphs = kMdAllGlyphs;  // the raised and lowered characters the font can draw
        u64 look = 0;  // (all of those, in a number)
        std::vector<PieceAsk> pieces;  // pieces of the text to draw by themselves, not all of it (`rev` what they are drawn with)
    };
    struct Done {
        u64 view = 0, rev = 0, pictures = 0;
        u32 width = 0, tall = 0;
        std::vector<MdRow> rows;
        std::vector<u32> heads;  // a notebook's: each cell's first line
        std::vector<std::string> wanted;  // pictures it names that were not known yet
        std::vector<std::string> embeds, results;  // the notes shown in it, and its live results
        bool missing = false;             // a file it names was not found
        std::map<std::string, std::shared_ptr<const MdDiagramPicture>> diagrams;
        std::vector<PieceDone> pieces;
    };
    std::mutex mu;
    std::condition_variable_any cv;
    std::map<u64, Job> todo;  // the newest for each preview (an older one not drawn yet is not drawn at all)
    u64 busy = 0;             // the preview being drawn (0: none)
    u64 posted = 0;           // how many have been handed over (for md_wait)
    std::vector<Done> done;
    // Code blocks coloured lately, by language and text, with their inks:
    // typing in a file redraws all of it, and its code blocks are mostly
    // as they were. Only the worker uses it.
    std::map<std::string, std::vector<u8>> coloured;
    std::map<u64, NbCache> notebooks;  // (each notebook view's: its cells as drawn last)
    // Diagrams drawn lately, by all that went into them; the font they
    // are drawn in (the worker's own). Only the worker uses them.
    std::map<u64, std::shared_ptr<MdDiagramPicture>> drawn;
    u64 asked = 0;
    // Formulas drawn lately, as diagrams are (one that cannot be drawn with
    // nothing in it, not tried again): those the last text drawn has, and
    // more while they are not many.
    struct Formula {
        MdPic pic;
        u64 used = 0;
    };
    std::map<u64, Formula> formulas;
    size_t formula_bytes = 0;
    std::atomic<u64> laid = 0;  // how many it has laid out (for the tests: not one again when it has not changed)
    std::atomic<i64> day = kDiagramNoDay;  // the date the tests say it is (else the clock's)
    i64 today() const {
        const i64 d = day.load();
        return d != kDiagramNoDay ? d : diagram_today();
    }
    DiagramFont font;
    std::stop_token stop;  // (the worker's: a diagram being laid out gives up when blit quits)
    std::jthread worker;

    Worker() {
        worker = std::jthread([this](std::stop_token st) { run(st); });
    }
    ~Worker() {
        worker.request_stop();
        cv.notify_all();
        if (worker.joinable()) worker.join();
    }
    // The rows of a job's text. A picture's size: one of its pixels to a
    // point (or the size the text asks for), made smaller to fit across,
    // and to fit in the view.
    // A diagram's picture: the one drawn before, if nothing that went into
    // it has changed; else laid out and drawn now, as wide as the room
    // across (at most), at the display's density.
    std::shared_ptr<MdDiagramPicture> diagram(const Job& j, std::string_view src, u32 room, u64* key) {
        u64 h = 1469598103934665603ull;
        auto mix = [&](const void* p, size_t n) {
            for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const u8*>(p)[i]) * 1099511628211ull;
        };
        const float room_px = static_cast<float>(room) * static_cast<float>(j.cw);
        mix(src.data(), src.size());
        mix(&j.palette, sizeof j.palette);
        mix(j.font_path.data(), j.font_path.size());
        mix(&j.font_index, sizeof j.font_index), mix(&j.font_px, sizeof j.font_px), mix(&room_px, sizeof room_px), mix(&j.density, sizeof j.density);
        for (const FontFile& f : j.fallbacks) mix(f.path.data(), f.path.size() + 1), mix(&f.index, sizeof f.index);
        // (a Gantt chart that marks today: another picture each day)
        const i64 date = diagram_dated(src) ? today() : kDiagramNoDay;
        mix(&date, sizeof date);
        *key = h;
        ++asked;
        if (const auto it = drawn.find(h); it != drawn.end()) {
            it->second->used = asked;
            return it->second;
        }
        font.open(j.font_path, j.font_index, j.fallbacks);
        ++laid;
        const float density = static_cast<float>(std::max(1.0, j.density));
        DiagramStyle st;
        st.font = &font;
        st.size = j.font_px / density;
        st.room = room_px / density;
        st.palette = j.palette;
        st.stop = stop;
        st.today = date;
        Drawing d;
        auto pic = std::make_shared<MdDiagramPicture>();
        const u8 made = diagram_make(src, st, &d, &pic->error);  // (a kind not drawn: why, in error)
        if (stop.stop_requested()) return nullptr;  // (blit is quitting: nothing kept)
        if (made == kDiagramDrawn) {
            // As wide as it is, or the room; and no side more than a picture may have.
            float scale = std::min(1.0f, st.room / std::max(1.0f, d.w)) * density;
            scale = std::min({scale, 4096 / std::max(1.0f, d.w), 4096 / std::max(1.0f, d.h)});
            RasterImage img(std::max(1, static_cast<int>(std::ceil(d.w * scale))), std::max(1, static_cast<int>(std::ceil(d.h * scale))));
            diagram_paint(d, scale, font, &img);
            pic->w = img.w(), pic->h = img.h();
            pic->rgba = std::move(img.pixels());
        }
        pic->used = asked;
        // At most so many kept (the least lately asked for let go first).
        size_t bytes = pic->rgba.size();
        for (const auto& [k, p] : drawn) bytes += p->rgba.size();
        while (!drawn.empty() && (drawn.size() >= 48 || bytes > (96u << 20))) {
            auto oldest = drawn.begin();
            for (auto it = drawn.begin(); it != drawn.end(); ++it)
                if (it->second->used < oldest->second->used) oldest = it;
            bytes -= oldest->second->rgba.size();
            drawn.erase(oldest);
        }
        drawn[h] = pic;
        return pic;
    }

    // A formula's picture (mathdraw.hpp), in one of the preview's inks, on
    // the text's baseline. False when it cannot be drawn: it is text then.
    bool math(const Job& j, std::string_view tex, bool display, u32 room, u8 ink, MdPic* out) {
        u64 h = 1469598103934665603ull;
        auto mix = [&](const void* p, size_t n) {
            for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const u8*>(p)[i]) * 1099511628211ull;
        };
        const float* const rgb = j.palette.ink[ink < kMdInkCount ? ink : static_cast<u8>(kMdText)];
        const int cells[5] = {j.cw, j.ch, j.baseline, display, static_cast<int>(room)};
        mix(tex.data(), tex.size());
        mix(cells, sizeof cells), mix(rgb, sizeof(float) * 3), mix(&j.font_px, sizeof j.font_px);
        const auto [it, fresh] = formulas.try_emplace(h);
        Formula& f = it->second;
        f.used = asked;
        if (fresh) {
            MathLook look;
            look.em = j.font_px, look.cell_w = j.cw, look.cell_h = j.ch, look.baseline = j.baseline, look.room = room;
            std::copy(rgb, rgb + 3, look.ink);
            MathPicture m;
            std::string why;
            if (math_picture(tex, display, look, &m, &why)) {
                auto pixels = std::make_shared<MdDiagramPicture>();
                pixels->w = m.w, pixels->h = m.h, pixels->rgba = std::move(m.rgba);
                formula_bytes += pixels->rgba.size();
                char name[40];
                std::snprintf(name, sizeof name, "math:%016llx", static_cast<unsigned long long>(h));
                f.pic.src = name;
                f.pic.cols = m.cols, f.pic.rows = m.rows, f.pic.text_row = m.text_row;
                f.pic.w = static_cast<u32>(m.w), f.pic.h = static_cast<u32>(m.h), f.pic.dx = m.dx, f.pic.dy = m.dy;
                f.pic.made = std::move(pixels);
            }
        }
        *out = f.pic;
        return out->cols != 0;
    }
    // After a text's rows: the formulas it has not, let go of when there are many.
    void math_tidy_up() {
        if (formulas.size() > 4096 || formula_bytes > (32u << 20))
            std::erase_if(formulas, [&](const auto& kv) {
                if (kv.second.used == asked) return false;
                if (kv.second.pic.made) formula_bytes -= kv.second.pic.made->rgba.size();
                return true;
            });
    }

    static Done draw(Job& j, std::map<std::string, std::vector<u8>>* coloured = nullptr, Worker* self = nullptr, NbCache* nb = nullptr) {
        Done d;
        d.view = j.view, d.rev = j.rev, d.pictures = j.pictures, d.width = j.width, d.tall = j.tall;
        const NbPictureFn sized = [&](const std::string& s, u32 room, u32 want_w, u32 want_h, MdPic* out) {
            const std::string path = picture_source(j.base, s, j.web);
            if (path.empty()) return kNbPictureFailed;
            const auto it = j.known.find(path);
            if (it == j.known.end()) {
                d.wanted.push_back(path);
                j.known[path] = {};
                return kNbPictureWaiting;
            }
            if (it->second.failed) return kNbPictureFailed;
            if (!it->second.ready || it->second.w <= 0 || it->second.h <= 0) return kNbPictureWaiting;
            double pw = it->second.w, ph = it->second.h;
            if (want_w && want_h) pw = want_w, ph = want_h;
            else if (want_w) ph = ph * want_w / pw, pw = want_w;
            else if (want_h) pw = pw * want_h / ph, ph = want_h;
            pw *= j.density, ph *= j.density;
            const double k = std::min({1.0, static_cast<double>(room) * j.cw / pw, static_cast<double>(std::max<u32>(j.tall, 4) - 2) * j.ch / ph});
            out->w = static_cast<u32>(std::max(1.0, std::round(pw * k)));
            out->h = static_cast<u32>(std::max(1.0, std::round(ph * k)));
            out->cols = (out->w + static_cast<u32>(j.cw) - 1) / static_cast<u32>(j.cw);
            out->rows = (out->h + static_cast<u32>(j.ch) - 1) / static_cast<u32>(j.ch);
            return kNbPictureReady;
        };
        const MdPictureFn size = [&](const std::string& s, u32 room, u32 want_w, u32 want_h, MdPic* out) { return sized(s, room, want_w, want_h, out) == kNbPictureReady; };
        const MdCodeFn colour = [&](std::string_view word, std::string_view code, std::vector<u8>* inks) {
            const std::string lang = Syntax::language_named(word, j.grammars, j.syntax);
            if (lang.empty()) return false;
            std::string key = lang + '\n';
            key += code;
            if (const auto it = coloured->find(key); it != coloured->end()) {
                *inks = it->second;
                return true;
            }
            if (!markdown_code_colours(word, code, j.grammars, j.syntax, inks)) return false;
            if (coloured->size() >= 1024) coloured->clear();  // (a notebook's cells each a block)
            coloured->emplace(std::move(key), *inks);
            return true;
        };
        // Diagrams: drawn on the worker only (the first, quick drawing shows their code).
        const MdDiagramFn diagram = [&](std::string_view src, u32 room, MdPic* out, std::string* note) -> u8 {
            if (!self) return kMdDiagramLater;
            u64 key = 0;
            const std::shared_ptr<MdDiagramPicture> pic = self->diagram(j, src, room, &key);
            if (!pic) return kMdDiagramLater;  // (blit is quitting)
            if (!pic->error.empty() || pic->rgba.empty()) {
                *note = pic->error.empty() ? "nothing to draw" : pic->error;
                return kMdDiagramError;
            }
            char name[40];
            std::snprintf(name, sizeof name, "diagram:%016llx", static_cast<unsigned long long>(key));
            out->src = name;
            out->w = static_cast<u32>(pic->w), out->h = static_cast<u32>(pic->h);
            out->cols = (out->w + static_cast<u32>(j.cw) - 1) / static_cast<u32>(j.cw);
            out->rows = (out->h + static_cast<u32>(j.ch) - 1) / static_cast<u32>(j.ch);
            d.diagrams[name] = pic;
            return kMdDiagramPicture;
        };
        // Formulas too.
        const MdMathFn math = [&](std::string_view tex, bool display, u32 room, u8 ink, MdPic* out) { return self && self->math(j, tex, display, room, ink, out); };
        if (self) ++self->asked;
        // The rows done: the pictures made for them, with them.
        auto finish = [&] {
            for (const MdRow& r : d.rows)
                for (const MdPic& p : r.pics)
                    if (p.made) d.diagrams.try_emplace(p.src, p.made);
            if (self) self->math_tidy_up();
        };
        if (j.notebook) {
            NbLook look;
            look.width = j.width;
            look.lang = j.lang;
            look.colour = j.colour && coloured ? colour : MdCodeFn{};
            look.picture = sized;
            look.keep = markdown_keep_picture;
            look.math = math;
            look.widgets = j.widgets;
            look.glyphs = j.glyphs;
            // (the rows kept depend on the pictures known, and the room they have)
            look.key = std::to_string(j.pictures) + " " + std::to_string(j.tall) + " " + std::to_string(j.cw) + "x" + std::to_string(j.ch) + " " + std::to_string(j.density) + (j.colour ? " c" : "") + " g" + std::to_string(j.glyphs) + " " + std::to_string(j.look);
            d.rows = nb_render(j.text, *j.notebook, look, nb);
            for (const CellLines& c : notebook_cell_lines(j.text)) d.heads.push_back(static_cast<u32>(c.head));
            finish();
            return d;
        }
        const auto text = [&] { draw_text(j, d, size, j.colour && coloured ? colour : MdCodeFn{}, diagram, math, self != nullptr), finish(); };
        if (j.pieces.empty()) {
            text();
            return d;
        }
        for (PieceAsk& p : j.pieces) {
            PieceDone one;
            if (p.formula) {
                math(p.text, false, 0, p.ink, &one.pic);
                if (one.pic.made) one.diagrams.emplace(one.pic.src, one.pic.made);
            } else {
                j.text = p.text;
                const u32 all = j.width;
                j.width = all > p.indent ? all - p.indent : 1;
                text();
                j.width = all;
                one.rows = std::exchange(d.rows, {});
                one.diagrams = std::exchange(d.diagrams, {});
                one.results = std::exchange(d.results, {});
            }
            one.of = std::move(p);
            d.pieces.push_back(std::move(one));
        }
        return d;
    }
    // A text's rows (and what they show), as Markdown or a note's.
    static void draw_text(Job& j, Done& d, const MdPictureFn& size, const MdCodeFn& colour, const MdDiagramFn& diagram, const MdMathFn& math, bool whole) {
        // A note: what it embeds, its pictures and its links as Markdown.
        // (Drawn in the frame, the first time: a file is not looked for in
        // the whole folder yet.)
        // (The job's own text stays: the worker is given the same job after.)
        NoteShown shown;
        if (j.notes) {
            NoteSources of = *j.notes;
            if (!whole) of.named = nullptr;
            shown = note_shown(j.text, j.note, note_lookup(std::move(of)));
            for (std::string& e : shown.embeds)
                if (std::ranges::find(d.embeds, e) == d.embeds.end()) d.embeds.push_back(std::move(e));
            for (std::string& r : shown.results)
                if (std::ranges::find(d.results, r) == d.results.end()) d.results.push_back(std::move(r));
            d.missing |= shown.missing;
        }
        if (!j.notes) shown.text = note_outputs_marked(j.text);  // (what its cells said, out of date or not)
        const std::string& text = shown.text;
        // Its citations written out first, and each row's line then the file's own again.
        if (CitedText cited; j.cites.book && citations_write(text, *j.cites.book, j.cites.style, &cited)) {
            d.rows = md_render(cited.text, j.width, size, colour, diagram, j.glyphs, math);
            for (MdRow& r : d.rows) r.line = shown.line_of(cited.line_of(r.line));
            return;
        }
        d.rows = md_render(text, j.width, size, colour, diagram, j.glyphs, math);
        for (MdRow& r : d.rows) r.line = shown.line_of(r.line);
    }
    static void fill(const MarkdownFeature& f, Job& j, MdView& v, u64 look);
    static void pieces_done(MarkdownFeature& f, Done& d);
    void run(std::stop_token st) {
        stop = st;
        for (;;) {
            Job j;
            {
                std::unique_lock l(mu);
                if (!cv.wait(l, st, [&] { return !todo.empty(); })) return;
                const auto it = todo.begin();
                j = std::move(it->second);
                todo.erase(it);
                busy = j.view;
            }
            if (j.notebook && !notebooks.contains(j.view) && notebooks.size() >= 8) notebooks.clear();  // (views gone, mostly)
            Done d = draw(j, &coloured, this, j.notebook ? &notebooks[j.view] : nullptr);
            {
                std::lock_guard l(mu);
                busy = 0;
                done.push_back(std::move(d));
            }
            wake();
        }
    }
};

// A split's pieces of its file, drawn by themselves.
struct MarkdownFeature::Pieces {
    struct One {
        std::vector<MdRow> rows;
        MdPic pic;
        std::map<std::string, std::shared_ptr<const MdDiagramPicture>> diagrams;
        std::vector<std::string> results;
        u64 key = 0;   // what it was drawn with (0: not drawn yet)
        u64 used = 0;  // (the frame it was last asked for in)
    };
    MdView v;  // (its colours, its glyphs, its pictures, the notes it embeds)
    std::map<Worker::PieceAsk, One> all;
    std::vector<Worker::PieceAsk> want;  // the last asked for first
    u64 key = 0, seen = 0;  // what they are drawn with now, counted, and what that was made from
    u64 gen = 0, frame = 0;
    u64 look = 0, notes = 0;
    u32 width = 0, tall = 0;
    std::string note;
    bool out = false;  // the worker has some of them

    One* ask(Worker::PieceAsk&& of, bool* later) {
        const auto [it, fresh] = all.try_emplace(std::move(of));
        One& one = it->second;
        one.used = frame;
        *later |= one.key != key;
        if (one.key != key && std::ranges::find(want, it->first) == want.end()) want.push_back(it->first);
        return one.key ? &one : nullptr;
    }
};

// Rows the worker has drawn, into their previews; pictures they name, asked for.
void MarkdownFeature::sync() {
    if (!worker_) return;
    std::vector<Worker::Done> done;
    {
        std::lock_guard l(worker_->mu);
        done.swap(worker_->done);
    }
    for (Worker::Done& d : done) {
        if (d.view & kPieces) {
            Worker::pieces_done(*this, d);
            continue;
        }
        Doc* doc = docs_.find_doc(d.view);
        if (!doc || !doc->md) continue;
        MdView& v = *doc->md;
        v.rows = std::move(d.rows);
        v.heads = std::move(d.heads);
        v.diagrams = std::move(d.diagrams);
        if (d.embeds != v.embeds) v.asked_notes = 0;  // (drawn again with what those of them open say, not saved yet)
        v.embeds = std::move(d.embeds);
        if (!d.results.empty() || !v.results.empty()) results_.want(d.view, d.results, v.of);
        v.results = std::move(d.results);
        v.missing_ns = d.missing ? now_ns() : 0;
        for (const auto& [name, pic] : v.diagrams)  // (a formula's when it is on show: there may be thousands)
            if (name.starts_with("diagram:")) panels_.picture_made(name, pic->rgba.data(), pic->w, pic->h);
        ++v.renders;
        v.fresh = true;
        for (const std::string& path : d.wanted) {
            if (std::ranges::find(v.pics, path) != v.pics.end()) continue;
            v.pics.push_back(path);
            // (one read already, by another preview or a tab: drawn again with it now)
            if (views_.picture(path)->state != PictureInfo::kReading) v.asked_pictures = ~0ull;
        }
        status_.redraw();
    }
    // A diagram's pictures that no preview shows any more (each version of
    // one being typed in is a picture of its own, megabytes on the GPU),
    // let go of now rather than a minute later.
    if (!done.empty()) unmade();
}

// The hover over a formula in a Markdown file: the file's math, read when
// it has changed since it was last asked for, and the formula shown.
struct MarkdownFeature::Hovered {
    u64 doc = 0, rev = ~0ull;
    std::vector<NoteMath> math;
    std::string name;
    MdDiagramPicture picture;
    u64 made = 0;  // (how many it has drawn: each a picture of its own name)
};

// Whether a picture made in memory is a preview's: "math:...", or
// "diagram:" and its key (a diagram's own tab names its "diagram:TAB:...").
static bool own_picture(const std::string& name) {
    return name.starts_with("math:") || (name.starts_with("diagram:") && name.find(':', 8) == std::string::npos);
}

// The diagrams' pictures no preview names, let go of.
void MarkdownFeature::unmade() {
    std::vector<const MdView*> views;
    layout_.each_tab([&](Doc& d, bool) {
        if (d.md) views.push_back(d.md.get());
    });
    for (const auto& [split, p] : pieces_) views.push_back(&p->v);
    views_.pictures_unmade([&](const std::string& name) { return !own_picture(name) || (hovered_ && hovered_->name == name) || std::ranges::any_of(views, [&](const MdView* v) { return v->diagrams.count(name) != 0; }); });
}

bool MarkdownFeature::math_at(u64 at, u32 cols, u32 rows, MathHover* out) {
    Doc* const d = docs_.front_doc();
    if (!d || d->drawn_over() || docs_.front_language() != "markdown") return false;
    if (!hovered_) hovered_ = std::make_shared<Hovered>();
    Hovered& h = *hovered_;
    if (h.doc != d->id || h.rev != d->ed.revision()) {
        h.math = note_read(d->ed.buf.text(0, d->ed.buf.size())).math;
        h.doc = d->id, h.rev = d->ed.revision();
    }
    const auto it = std::ranges::find_if(h.math, [&](const NoteMath& m) { return at >= m.from && at < m.to; });
    if (it == h.math.end()) return false;
    if (!out) return true;
    const Font& font = frame_.font();
    MathLook look;
    look.em = font.px(), look.cell_w = font.cell_w(), look.cell_h = font.cell_h(), look.baseline = font.baseline(), look.room = cols;
    std::copy(frame_.frame_theme().palette[0], frame_.frame_theme().palette[0] + 3, look.ink);
    *out = {};
    out->from = it->from, out->to = it->to;
    out->said = md_math_text(it->tex);
    // (As on lines of its own: a fraction in a line of text is hard to read,
    // which is what the hover is for.)
    MathPicture m;
    if (!math_picture(it->tex, true, look, &m, &out->why)) return true;
    if (m.rows > rows) {
        look.em *= static_cast<float>(rows) / static_cast<float>(m.rows);
        if (!math_picture(it->tex, true, look, &m, &out->why)) return true;
    }
    if (m.rows * static_cast<u32>(look.cell_h) < static_cast<u32>(m.h + look.cell_h / 4)) ++m.rows, m.dy += look.cell_h / 2;  // (off the box's edges)
    h.name = "math:hover:" + std::to_string(++h.made);
    h.picture.w = m.w, h.picture.h = m.h, h.picture.rgba = std::move(m.rgba);
    out->picture = h.name;
    out->cols = m.cols, out->rows = m.rows, out->dx = m.dx, out->dy = m.dy, out->w = m.w, out->h = m.h;
    unmade();  // (the one it showed before)
    return true;
}

u32 MarkdownFeature::math_image(const std::string& picture) {
    if (!hovered_ || hovered_->name != picture) return 0;
    const MdDiagramPicture& p = hovered_->picture;
    if (panels_.picture_made(picture, p.rgba.data(), p.w, p.h)->state != PictureInfo::kReady) return 0;
    return views_.picture_gpu(picture, p.w, p.h);
}

// For the tests: frames until every preview's text has been drawn as it is now (10 s at most).
void MarkdownFeature::wait() {
    // (A preview drawn asks for its next rows, and for the pictures in
    // them, as it is drawn: until the worker has drawn all it was asked
    // for, the pictures asked for have come, and a frame asks for no more.)
    tasks_.settle_until([&] { return !busy() && !cites_.busy() && !notes_.showing_busy() && !results_.busy() && !views_.pictures_busy() && !frame_.redraw_due(); }, 20'000);
    frame_.frame_now();  // (the rows that came, put in the cells: what a click lands on)
}

MarkdownFeature::MarkdownFeature(CiteFeature& cites, NoteLinksFeature& notes, NoteResultsFeature& results, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status,
                                 Workspace& workspace, NotebookAccess& notebooks, PerfAccess& perf, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
                                 ViewAccess& views)
    : cites_(cites), notes_(notes), results_(results), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), notebooks_(notebooks), perf_(perf), frame_(frame),
      layout_(layout), input_(input), views_(views) {}
MarkdownFeature::~MarkdownFeature() = default;

u64 MarkdownFeature::page(u64 tab, const std::string& title, MdPage page) {
    Doc* d = tab ? docs_.find_doc(tab) : nullptr;
    const auto fill = [&](Doc& fresh) {
        fresh.title = title;
        fresh.md = std::make_shared<MdView>();
        fresh.md->source = fresh.id;
    };
    if ((!d || !d->md) && page.beside) {
        Pane* const editing = input_.keys_split();
        Pane* into = nullptr;
        layout_.each_tab_split([&](Pane* p, Doc& x, bool) {  // (where a preview is, if there is one)
            if (p != editing && x.md && !layout_.split_floating(p)) into = p;
        });
        if (!into) into = layout_.split_beside(editing);
        d = layout_.new_doc_in(into ? into : editing);
        d->read_only = true;
        fill(*d);
        input_.keys_back(editing);
    } else if (!d || !d->md) {
        d = layout_.view_tab_add(fill);
    }
    MdView& v = *d->md;
    if (!v.page || v.page->text != page.text || v.page->path != page.path) {
        ++v.pages;
        if (!page.stay) v.top = 0;
    }
    v.page = std::make_shared<const MdPage>(std::move(page));
    status_.redraw();
    return d->id;
}

u64 MarkdownFeature::source_of(const Doc& view) const { return view.md && !view.md->notebook ? view.md->source : 0; }

MarkdownFeature::Worker& MarkdownFeature::worker() {
    if (!worker_) worker_ = std::make_shared<Worker>();
    return *worker_;
}

// A tab that shows a view of `source`'s (a notebook's view only, or any), first found (0: none).
static u64 view_of(LayoutAccess& layout, u64 source, bool notebook) {
    u64 found = 0;
    layout.each_tab([&](Doc& d, bool) {
        if (!found && d.md && d.md->source == source && (!notebook || d.md->notebook)) found = d.id;
    });
    return found;
}

// The front file shown drawn, in a tab in a split to its right (or that
// tab brought to the front, if there is one); from the preview, back to its file.
void MarkdownFeature::open() {
    Doc* const front = docs_.front_doc();
    if (!front) return;
    Doc& src = *front;
    // A Graphviz file (.dot, .gv), a block design (.bd), a memory map (.memmap,
    // a linker script's) or a diagram language's (.puml, .d2, .mmd...): drawn natively
    // beside it, in a diagram tab of its own (appdiagramview.cpp).
    if (src.diagram || diagram_file(src.ed.path)) return panels_.diagram_beside();
    if (src.md) {
        Pane* p = nullptr;
        size_t at = 0;
        if (layout_.tab_find(src.md->source, &p, &at)) layout_.tab_focus_at(p, at);
        return;
    }
    if (const u64 shown = layout_.preview_here() ? 0 : view_of(layout_, src.id, false)) {
        layout_.tab_to_front(shown);
        status_.redraw();
        return;
    }
    const u64 id = src.id;
    const bool notebook = src.nb != nullptr;
    const std::string name = src.ed.path.empty() ? std::string("untitled") : src.ed.path.substr(src.ed.path.find_last_of('/') + 1);
    Pane* const editing = input_.keys_split();
    Pane* into = nullptr;
    if (notebook && !layout_.preview_here())  // (with another notebook's view: beside it)
        layout_.each_tab_split([&](Pane* p, Doc& d, bool) {
            if (p != editing && d.md && d.md->notebook && !layout_.split_floating(p)) into = p;
        });
    if (!into) into = layout_.split_beside(editing);
    if (!into) into = editing;
    Doc* d = layout_.new_doc_in(into);
    d->title = (notebook ? "Notebook: " : "Preview: ") + name;
    d->read_only = true;
    d->md = std::make_shared<MdView>();
    d->md->source = id;
    d->md->notebook = notebook;
    input_.keys_back(editing);
    status_.redraw();
}

// The notebook a tab is of: itself, or the one a notebook's view shows (null: neither).
Doc* MarkdownFeature::nb_of(Doc& d) {
    if (d.nb) return &d;
    if (!d.md || !d.md->notebook) return nullptr;
    Doc* src = docs_.find_doc(d.md->source);
    return src && src->nb ? src : nullptr;
}

// Escape in a notebook's script (Jupyter's way out of edit mode): the
// keyboard to its view, if it has one open, in command mode there.
bool MarkdownFeature::nb_command_mode() {
    const Doc* const d = docs_.front_doc();
    if (!d || !d->nb) return false;
    Pane* p = nullptr;
    size_t at = 0;
    const u64 view = view_of(layout_, d->id, true);
    if (!view || !layout_.tab_find(view, &p, &at)) return false;
    layout_.tab_focus_at(p, at);
    status_.redraw();
    return true;
}

// Cmd+Shift+V in a notebook (its script, or its view): the view shown
// beside the script if it is not, else closed.
void MarkdownFeature::nb_view_toggle() {
    const Doc* const d = docs_.front_doc();
    if (!d) return;
    const u64 source = d->md ? d->md->source : d->id;
    if (view_of(layout_, source, true)) return nb_view_close(source);
    open();
}

// The views of a notebook closed (their split too, if nothing else is in
// it); the keyboard stays where it was, if that is still there.
void MarkdownFeature::nb_view_close(u64 source) {
    std::vector<u64> views;
    layout_.each_tab([&](Doc& d, bool) {
        if (d.md && d.md->notebook && d.md->source == source) views.push_back(d.id);
    });
    layout_.tabs_close(views);
}

// The theme's colours in a view (looked up when it changes), and how its
// diagrams look, in a number.
u64 MarkdownFeature::look_now(MdView& v) {
    const ThemeColors& tc = frame_.theme_colors();
    if (v.coloured != &tc || !std::equal(frame_.theme_bg(), frame_.theme_bg() + 3, v.coloured_bg)) {
        colours(tc, frame_.theme_bg(), v);
        v.coloured = &tc;
        std::copy(frame_.theme_bg(), frame_.theme_bg() + 3, v.coloured_bg);
    }
    const Font& font = frame_.font();
    u64 look = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        for (size_t i = 0; i < n; ++i) look = (look ^ static_cast<const u8*>(p)[i]) * 1099511628211ull;
    };
    mix(v.palette, sizeof v.palette), mix(frame_.theme_bg(), sizeof(float) * 3), mix(font.path().data(), font.path().size());
    const float px = font.px();
    const float dens = frame_.density();
    mix(&px, sizeof px), mix(&dens, sizeof dens);
    static const u64 fallbacks = [] {  // (the same while blit runs: worked out once, not each frame)
        u64 k = 1469598103934665603ull;
        for (const FontFile& f : font_fallbacks())
            for (const char c : f.path + '\n' + std::to_string(f.index)) k = (k ^ static_cast<u8>(c)) * 1099511628211ull;
        return k;
    }();
    mix(&fallbacks, sizeof fallbacks);
    return look;
}

// What a job is drawn with, but for its text: the pictures known, the
// grammars, the font and the colours as they are now.
void MarkdownFeature::Worker::fill(const MarkdownFeature& f, Job& j, MdView& v, u64 look) {
    FrameAccess& frame_ = f.frame_;
    Workspace& workspace_ = f.workspace_;
    ViewAccess& views_ = f.views_;
    Font& font = frame_.font();
    const int cw = font.cell_w(), ch = font.cell_h();
    j.web = workspace_.config().markdown_web_pictures;
    j.density = frame_.density(), j.cw = cw, j.ch = ch, j.baseline = font.baseline();
    for (const std::string& path : v.pics) {
        const PictureInfo* p = views_.picture(path);
        j.known[path] = {p->state == PictureInfo::kReady, p->full_w, p->full_h, p->state == PictureInfo::kFailed};
    }
    j.colour = workspace_.config().syntax;
    j.syntax.parser_dirs = workspace_.config().parser_dirs;
    j.syntax.query_dirs = workspace_.config().query_dirs;
    j.syntax.parsers = grammar_parsers(grammar_list(workspace_.config().grammars));
    j.grammars = workspace_.config().grammars;
    for (u32 i = 0; i < kMdInkCount; ++i) std::copy(v.palette[i], v.palette[i] + 3, j.palette.ink[i]);
    std::copy(frame_.theme_bg(), frame_.theme_bg() + 3, j.palette.bg);
    j.font_path = font.path(), j.font_index = font.index(), j.font_px = font.px();
    j.fallbacks = font_fallbacks();
    if (v.glyphs_font != j.font_path || v.glyphs == MdView::kNoGlyphs) {  // (looked up when the font changes)
        auto all = [&](std::initializer_list<u32> cps) { return std::ranges::all_of(cps, [&](u32 cp) { return font.can_draw(cp); }); };
        v.glyphs = static_cast<u8>((all({0x2070, 0xB9, 0x2074, 0x2079}) ? kMdSuperDigits : 0) | (all({0x2080, 0x2081, 0x2089}) ? kMdSubDigits : 0) |
                                   (all({0x207A, 0x207F, 0x1D43, 0x1D57, 0x1D40}) ? kMdSuperLetters : 0) | (all({0x208A, 0x2090, 0x1D62, 0x209C}) ? kMdSubLetters : 0));
        v.glyphs_font = j.font_path;
    }
    j.glyphs = v.glyphs;
    j.look = look;
}

void MarkdownFeature::layout(FrameDesc& fd) {
    Font& font = frame_.font();
    const int cw = font.cell_w(), ch = font.cell_h();
    struct Shown {
        Pane* split;
        Doc* doc;
        int x, y, w, h;
    };
    std::vector<Shown> shown;
    layout_.each_split([&](Pane* p, Doc& d, int x, int y, int w, int h) {
        if (d.md) shown.push_back({p, &d, x, y, w, h});
    });
    for (const Shown& on : shown)
        if (const std::shared_ptr<const MdPage> page = on.doc->md->page; page && page->frame) page->frame();
    Pane* const keys = input_.keys_split();
    for (const Shown& on : shown) {
        if (fd.popup_count >= std::size(fd.popups)) continue;
        Pane* const pane = on.split;
        MdView& v = *on.doc->md;
        const int x = on.x, y = on.y, w = on.w, h = on.h;
        if (w < cw * 8 || h < ch * 2) continue;
        const u32 cols = static_cast<u32>(w / cw), all_rows = static_cast<u32>(h / ch);
        const u32 rows = all_rows > kTop + 1 ? all_rows - kTop : all_rows;  // (the text's, under the clear row)
        const u32 top_row = all_rows - rows;
        v.x = x, v.y = y, v.cols = cols, v.shown = rows;
        v.pad_x = (w - static_cast<int>(cols) * cw) / 2;
        v.pad_y = (h - static_cast<int>(all_rows) * ch) / 2;
        // Drawn again when the text or the width changes.
        Pane* src_pane = nullptr;
        size_t src_at = 0;
        Doc* src = layout_.tab_find(v.source, &src_pane, &src_at) ? docs_.find_doc(v.source) : nullptr;
        const u32 width = cols > 2 * kMargin + 12 ? cols - 2 * kMargin : cols;
        u64 nb_gen = 0;  // (a notebook's outputs: how many times they have changed)
        if (v.notebook && src) notebooks_.nb_model(*src, &nb_gen);
        const u64 look = look_now(v);  // (how its diagrams look: the colours, the font, the display's density)
        // Its text handed to the worker when it, the width or the height change, a picture comes, a notebook's outputs change, or the diagrams' look changes.
        CiteLook cites;
        if (src && v.cites) cites = cites_.look(*src);  // (its .bib files read again, when they change)
        const std::string of = !src ? std::string() : v.page ? v.page->path : src->ed.path;  // (the file it is of)
        const u64 rev = !src ? 0 : v.page ? v.pages : src->ed.revision();
        const std::string note_path = !v.notebook && !of.empty() ? full_path(of) : std::string();
        const u64 notes_gen = note_path.empty() ? 0 : notes_.showing_gen(note_path, v.embeds) + results_.gen(v.results, note_path);
        if (v.missing_ns && now_ns() - v.missing_ns > kLookAgain) v.missing_ns = 0, v.asked_notes = 0;
        if (src && (rev != v.asked_rev || notes_gen != v.asked_notes || cites.gen != v.asked_cites || width != v.asked_width || rows != v.asked_tall || views_.pictures_gen() != v.asked_pictures || workspace_.config().markdown_web_pictures != v.asked_web ||
                    nb_gen != v.asked_nb || look != v.asked_look)) {
            worker();
            v.base = !of.empty() ? parent_of(full_path(of)) : std::string();
            Worker::Job j;
            j.view = on.doc->id;
            j.rev = rev, j.pictures = views_.pictures_gen(), j.width = width, j.tall = rows;
            j.text = v.page ? v.page->text : src->ed.buf.text(0, src->ed.buf.size());
            const bool cited = v.cites;
            v.cites = !v.notebook && !v.page && !of.empty() && (j.text.contains('@') || !v.embeds.empty());
            if (v.cites != cited) cites = v.cites ? cites_.look(*src) : CiteLook{};
            j.cites = cites, v.asked_cites = cites.gen;
            j.base = v.base;
            v.asked_notes = notes_gen;
            v.of = note_path;
            if (notes_gen) {
                j.notes = std::make_shared<NoteSources>();
                if (!notes_.showing(note_path, &v.embeds, j.text.contains("[[") || j.text.contains(".md"), j.notes.get(), &j.note)) j.notes = nullptr;
                else j.notes->result = results_.shown(note_path);
            }
            Worker::fill(*this, j, v, look);
            if (v.notebook && !notebooks_.nb_model(*src, &nb_gen, &j.notebook, &j.lang, &j.widgets)) j.notebook = std::make_shared<const std::vector<NotebookCell>>();
            v.asked_rev = j.rev, v.asked_width = width, v.asked_tall = rows, v.asked_pictures = j.pictures, v.asked_web = j.web, v.asked_nb = nb_gen, v.asked_look = look;
            // (the first time: at once, so that it opens drawn; its code is
            // coloured on the worker. A notebook's, only there: its pictures
            // are written out as it is drawn.)
            const bool first = v.renders == 0 && v.rows.empty() && !v.notebook;
            if (first) {
                Worker::Done d = Worker::draw(j);
                std::lock_guard l(worker_->mu);
                worker_->done.push_back(std::move(d));
            }
            const bool fences = j.text.find("```") != std::string::npos || j.text.find("~~~") != std::string::npos;
            const bool math = j.text.find('$') != std::string::npos || j.text.find("\\(") != std::string::npos || j.text.find("\\[") != std::string::npos;
            if (!first || v.notebook || math || j.notes || (fences && (j.colour || diagram_fences_in(j.text)))) {
                std::lock_guard l(worker_->mu);
                worker_->todo[j.view] = std::move(j);
                ++worker_->posted;
                worker_->cv.notify_all();
            }
            if (v.renders == 0) sync();
        }
        const bool fresh = v.fresh;
        v.fresh = false;
        // Scrolled to where the file's cursor is, while the file is being worked on (not the preview).
        if (src && src_pane && layout_.split_doc(src_pane) == src && pane != keys && v.notebook) {
            // A notebook's: to the cell the cursor is in, from its top when
            // it fits (and as the cursor moves in it, only when its row is
            // not on show; with rows drawn again, the cell's top kept at
            // the top if it was put there).
            const u64 line = src->ed.buf.line_of(src->ed.cursor());
            if ((line != v.followed || fresh) && !v.rows.empty()) {
                v.followed = line;
                const auto in = std::upper_bound(v.heads.begin(), v.heads.end(), line);
                const u64 head = in == v.heads.begin() ? 0 : *(in - 1);
                u32 first = 0, row = ~0u;
                for (u32 k = 0; k < v.rows.size(); ++k) {
                    if (v.rows[k].line < head) first = k + 1;
                    if (row == ~0u && v.rows[k].line >= line) row = k;
                }
                first = std::min<u32>(first, static_cast<u32>(v.rows.size()) - 1);
                if (row == ~0u || row < first) row = first;
                if (head != v.followed_head || row < v.top || row >= v.top + rows || v.at_cell) {
                    v.at_cell = row - first < rows * 2 / 3;
                    v.top = v.at_cell ? first : row - rows / 3;
                }
                v.followed_head = head;
            }
        } else if (src && !v.page && src_pane && layout_.split_doc(src_pane) == src && pane != keys) {
            const u64 line = src->ed.buf.line_of(src->ed.cursor());
            if (line != v.followed || fresh) {
                const bool moved = line != v.followed;
                v.followed = line;
                u32 row = 0;
                for (u32 k = 0; k < v.rows.size(); ++k)
                    if (v.rows[k].line <= line) row = k;
                if (moved || row < v.top || row >= v.top + rows) v.top = row > rows / 3 ? row - rows / 3 : 0;
            }
        }
        if (v.start != ~0ull && !v.rows.empty()) {
            u32 row = 0;
            for (u32 k = 0; k < v.rows.size() && v.rows[k].line <= v.start; ++k)
                if (k == 0 || v.rows[k].line != v.rows[row].line) row = k;
            v.top = v.start ? row : 0;
            v.start = ~0ull;
            v.placed = std::min(v.top, v.rows.size() > rows / 2 ? static_cast<u32>(v.rows.size()) - rows / 2 : 0);
        }
        const u32 max_top = v.rows.size() > rows / 2 ? static_cast<u32>(v.rows.size()) - rows / 2 : 0;
        // (Presenting, a slide goes to the top however short the last one is.)
        const u32 last_slide = frame_.presenting() && !v.rows.empty() ? std::min(v.slide, static_cast<u32>(v.rows.size()) - 1) : 0;
        v.top = std::min(v.top, std::max(max_top, last_slide));

        u64 key = 1469598103934665603ull;
        auto mix = [&](u64 k) { key = (key ^ k) * 1099511628211ull; };
        mix(cols), mix(rows), mix(font.generation()), mix(v.top), mix(v.renders), mix(src ? 1 : 0);
        for (int c = 0; c < 3; ++c) mix(static_cast<u64>(v.palette[kMdText][c] * 1000));
        if (key != v.key) {
            v.key = key;
            v.box.resize(cols, all_rows);
            v.hits.clear();
            v.row_texts.assign(all_rows, std::string());
            if (!src) v.box.put(font, top_row, kMargin, "The file this showed has been closed.", kMdMuted, 0);
            for (u32 k = 0; src && k < rows && v.top + k < v.rows.size(); ++k) {
                const MdRow& row = v.rows[v.top + k];
                const u32 r = k + top_row;  // (its row in the box)
                u32* line = v.box.cells.data() + static_cast<size_t>(r) * cols;
                if (row.fill)
                    for (u32 c = kMargin + row.fill_from; c < std::min(cols, kMargin + row.fill_to); ++c) line[c] |= kCellSelected | static_cast<u32>(row.fill) << kCellDecoShift;
                u32 c = kMargin;
                for (const MdRun& run : row.runs) {
                    // (A link is underlined, as is <u>; struck-out text has a line through it.)
                    u32 style = (run.style & kMdBold ? Font::kBold : 0) | (run.style & kMdItalic ? Font::kItalic : 0) |
                                (run.style & kMdStrike ? Font::kStrike : 0) | (run.link.empty() && !(run.style & kMdUnderline) ? 0 : Font::kUnderline);
                    if (!font.ensure_style(style)) style &= Font::kFaces - 1;
                    const u32 end = v.box.put(font, r, c, run.text, run.ink, style);
                    if (std::string& rt = v.row_texts[r]; run.text.find("\xE2\x96") != std::string::npos || !rt.empty()) {
                        if (rt.empty() && c) rt.assign(c, ' ');
                        else if (width_of(rt) < c) rt.append(c - width_of(rt), ' ');
                        rt += run.text;
                    }
                    if (run.tone)
                        for (u32 cell = c; cell < end; ++cell) line[cell] = (line[cell] & ~kCellDecoMask) | kCellSelected | static_cast<u32>(run.tone) << kCellDecoShift;
                    if (!run.link.empty()) v.hits.push_back({r, c, end, run.link});
                    c = end;
                }
                for (const MdPic& pic : row.pics)
                    if (!pic.link.empty()) v.hits.push_back({r, kMargin + pic.col, kMargin + pic.col + pic.cols, pic.link});
            }
        }
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = x, q.y = y, q.w = w, q.h = h;
        q.pad_x = v.pad_x, q.pad_y = v.pad_y;
        q.cols = v.box.cols, q.rows = v.box.rows;
        q.cells = v.box.cells.data();
        q.border_px = 0;
        q.bg = frame_.theme_bg();
        q.palette = &v.palette[0][0];
        q.tones = &v.tones[0][0];
        if (UiPaint* const ui = frame_.painter(); ui && ui->ok()) {  // (bars and sparklines of block characters, drawn)
            ui->after(fd.popup_count);
            ui->clip(x, y, x + w, y + h);
            for (u32 r = 0; r < v.row_texts.size() && r < v.box.rows; ++r)
                if (!v.row_texts[r].empty()) frame_.glyph_line(v.row_texts[r], x + v.pad_x, y + v.pad_y + static_cast<int>(r) * ch, cw, ch);
            ui->unclip();
        }
        // The pictures on show, over the rows kept for them (each from its
        // first row, or the first row shown if that is above the view).
        for (u32 k = 0; src && k < rows && v.top + k < v.rows.size(); ++k)
            for (const MdPic& pic : v.rows[v.top + k].pics) {
                if ((pic.part != 0 && k != 0) || fd.picture_count >= std::size(fd.pictures)) continue;
                const u32 r = k + top_row;
                const int clip[4] = {x, y + v.pad_y + static_cast<int>(top_row) * ch, x + w, y + v.pad_y + static_cast<int>(all_rows) * ch};
                picture_put(fd, v, pic, x + v.pad_x + static_cast<int>(kMargin + pic.col) * cw, y + v.pad_y + (static_cast<int>(r) - static_cast<int>(pic.part)) * ch, clip);
            }
    }
}

// A picture of a view's rows, from where its room starts.
void MarkdownFeature::picture_put(FrameDesc& fd, const MdView& v, const MdPic& pic, int left, int top, const int (&clip)[4]) {
    if (fd.picture_count >= std::size(fd.pictures)) return;
    const PictureInfo* p = nullptr;
    std::string path;
    if (const auto made = v.diagrams.find(pic.src); made != v.diagrams.end()) {  // (a diagram's, a formula's)
        path = pic.src;
        p = panels_.picture_made(path, made->second->rgba.data(), made->second->w, made->second->h);
    } else {
        path = picture_source(v.base, pic.src, workspace_.config().markdown_web_pictures);
        if (path.empty()) return;
        p = views_.picture(path);
    }
    if (p->state != PictureInfo::kReady) return;
    const u32 image = views_.picture_gpu(path, pic.w, pic.h);
    PictureDraw& d = fd.pictures[fd.picture_count++];
    d = PictureDraw{};
    d.image = image;
    left += pic.dx, top += pic.dy;
    d.rect[0] = static_cast<float>(left), d.rect[1] = static_cast<float>(top);
    d.rect[2] = static_cast<float>(left + static_cast<int>(pic.w)), d.rect[3] = static_cast<float>(top + static_cast<int>(pic.h));
    std::ranges::copy(clip, d.clip);
    d.after = fd.popup_count;
    d.sharp = !p->vector && static_cast<double>(pic.w) / p->w >= 3;
    d.clear = p->clear;
    if (pic.faint) d.opacity = 0.35f;
}

// ---------------------------------------------------------------- pieces

void MarkdownFeature::pieces_look(u64 split, Doc& src, u32 width, u32 tall) {
    std::shared_ptr<Pieces>& ps = pieces_[split];
    if (!ps || ps->v.source != src.id) {
        if (ps && !ps->v.results.empty()) results_.want(kPieces | split, {});
        ps = std::make_shared<Pieces>(), ps->v.source = src.id;
    }
    Pieces& p = *ps;
    MdView& v = p.v;
    ++p.frame;
    p.look = look_now(v);
    v.base = src.ed.path.empty() ? std::string() : parent_of(full_path(src.ed.path));
    p.note = src.ed.path.empty() ? std::string() : full_path(src.ed.path);
    p.notes = p.note.empty() ? 0 : notes_.showing_gen(p.note, v.embeds);
    if (p.notes) p.notes += results_.gen(v.results, p.note);
    if (v.missing_ns && now_ns() - v.missing_ns > kLookAgain) v.missing_ns = 0, ++v.asked_nb;  // (a file not found: looked for again)
    p.width = width, p.tall = tall;
    u64 seen = 1469598103934665603ull;
    for (const u64 k : {p.look, p.notes, u64{width}, u64{tall}, views_.pictures_gen(), v.asked_nb, u64{workspace_.config().markdown_web_pictures}}) seen = (seen ^ k) * 1099511628211ull;
    if (seen == p.seen && p.key) return;
    p.seen = seen;
    ++p.key;
    p.want.clear();
    for (const auto& [of, one] : p.all) p.want.push_back(of);
    status_.redraw();
}
u64 MarkdownFeature::pieces_gen(u64 split) const {
    const auto it = pieces_.find(split);
    return it == pieces_.end() ? 0 : it->second->gen + it->second->key;
}
u64 MarkdownFeature::pieces_key(u64 split) const {
    const auto it = pieces_.find(split);
    return it == pieces_.end() ? 0 : it->second->key;
}
const std::vector<MdRow>* MarkdownFeature::piece(u64 split, const std::string& text, u32 indent, bool* later) {
    const auto it = pieces_.find(split);
    const Pieces::One* const one = it == pieces_.end() ? nullptr : it->second->ask({text, false, kMdText, indent}, later);
    return one ? &one->rows : nullptr;
}
bool MarkdownFeature::formula(u64 split, std::string_view tex, u8 ink, MdPic* out, bool* later) {
    const auto it = pieces_.find(split);
    const Pieces::One* const one = it == pieces_.end() ? nullptr : it->second->ask({std::string(tex), true, ink, 0}, later);
    if (!one || !one->pic.cols) return false;
    *out = one->pic;
    return true;
}
void MarkdownFeature::pieces_drop(u64 split) {
    const auto it = pieces_.find(split);
    if (it == pieces_.end()) return;
    if (!it->second->v.results.empty()) results_.want(kPieces | split, {});
    pieces_.erase(it);
}
bool MarkdownFeature::piece_follow(u64 split, const std::string& link, u32 line) {
    const auto it = pieces_.find(split);
    return it != pieces_.end() && results_.follow(link, it->second->v.source, line);
}
u8 MarkdownFeature::pieces_glyphs(u64 split) {
    const auto it = pieces_.find(split);
    return it == pieces_.end() || it->second->v.glyphs == MdView::kNoGlyphs ? static_cast<u8>(kMdAllGlyphs) : it->second->v.glyphs;
}
void MarkdownFeature::piece_picture(FrameDesc& fd, u64 split, const MdPic& pic, int left, int top, const int (&clip)[4]) {
    if (const auto it = pieces_.find(split); it != pieces_.end()) picture_put(fd, it->second->v, pic, left, top, clip);
}

void MarkdownFeature::pieces_ask(u64 split) {
    const auto it = pieces_.find(split);
    if (it == pieces_.end() || it->second->out || it->second->want.empty()) return;
    Pieces& p = *it->second;
    constexpr size_t kAtOnce = 64;  // (then those are shown, and the next asked for)
    worker();
    Worker::Job j;
    j.view = kPieces | split;
    j.rev = p.key;
    j.width = p.width, j.tall = p.tall;
    j.base = p.v.base;
    j.pictures = views_.pictures_gen();
    if (p.notes) {
        j.notes = std::make_shared<NoteSources>();
        if (!notes_.showing(p.note, &p.v.embeds, true, j.notes.get(), &j.note)) j.notes = nullptr;
        else j.notes->result = results_.shown(p.note);
    }
    Worker::fill(*this, j, p.v, p.look);
    while (!p.want.empty() && j.pieces.size() < kAtOnce) j.pieces.push_back(std::move(p.want.back())), p.want.pop_back();
    p.out = true;
    std::lock_guard l(worker_->mu);
    worker_->todo[j.view] = std::move(j);
    ++worker_->posted;
    worker_->cv.notify_all();
}

// Those the worker has drawn, kept; those not shown for long let go of.
void MarkdownFeature::Worker::pieces_done(MarkdownFeature& f, Done& d) {
    ViewAccess& views_ = f.views_;
    const auto it = f.pieces_.find(d.view & ~kPieces);
    if (it == f.pieces_.end()) return;
    Pieces& p = *it->second;
    p.out = false;
    ++p.gen;
    for (std::string& e : d.embeds)
        if (std::ranges::find(p.v.embeds, e) == p.v.embeds.end()) p.v.embeds.push_back(std::move(e));
    if (d.missing) p.v.missing_ns = now_ns();
    for (const std::string& path : d.wanted) {
        if (std::ranges::find(p.v.pics, path) != p.v.pics.end()) continue;
        p.v.pics.push_back(path);
        if (views_.picture(path)->state != PictureInfo::kReading) ++p.v.asked_nb;  // (read already: drawn again with it now)
    }
    for (PieceDone& one : d.pieces) {
        Pieces::One& to = p.all[one.of];
        to.key = d.rev;
        to.rows = std::move(one.rows), to.pic = std::move(one.pic), to.diagrams = std::move(one.diagrams), to.results = std::move(one.results);
        for (const auto& [name, pic] : to.diagrams) {
            p.v.diagrams[name] = pic;
            if (name.starts_with("diagram:")) f.panels_.picture_made(name, pic->rgba.data(), pic->w, pic->h);
        }
        if (d.rev != p.key && std::ranges::find(p.want, one.of) == p.want.end()) p.want.push_back(std::move(one.of));
    }
    constexpr u64 kUnused = 600;  // (frames)
    constexpr size_t kMost = 64;
    if (p.all.size() > kMost) {
        const size_t had = p.all.size();
        std::erase_if(p.all, [&](const auto& kv) { return kv.second.key && kv.second.used + kUnused < p.frame; });
        if (p.all.size() != had) {
            p.v.diagrams.clear();
            for (const auto& [of, one] : p.all) p.v.diagrams.insert(one.diagrams.begin(), one.diagrams.end());
        }
    }
    std::vector<std::string> results;
    for (const auto& [of, one] : p.all)
        for (const std::string& r : one.results)
            if (std::ranges::find(results, r) == results.end()) results.push_back(r);
    if (!results.empty() || !p.v.results.empty()) f.results_.want(d.view, results, p.note), p.v.results = std::move(results);
    f.status_.redraw();
}

Doc* MarkdownFeature::hit(int px, int py, Pane** split, u32* row, u32* col, int* bottom) {
    Doc* found = nullptr;
    layout_.each_split([&](Pane* p, Doc& d, int x, int y, int w, int h) {
        if (found || !d.md) return;
        const MdView& v = *d.md;
        if (px < v.x || py < v.y || px >= x + w || py >= y + h || !v.cols) return;
        const int c = (px - v.x - v.pad_x) / frame_.font().cell_w(), r = (py - v.y - v.pad_y) / frame_.font().cell_h();
        found = &d;
        if (split) *split = p;
        *row = static_cast<u32>(std::max(0, r));
        *col = static_cast<u32>(std::max(0, c));
        if (bottom) *bottom = y + h;
    });
    return found;
}

// A notebook's view with the keyboard is in Jupyter's command mode: its
// keys act on the cell the script's cursor is in, done on the script (the
// view follows it). a, b: a cell above, below; d d: delete it; m, y: make
// it Markdown, code; o: its outputs live in the browser; j, k: the next,
// the one before; Shift+Enter: run it
// and on to the next; Ctrl+Enter: run it; z: undo; Enter: edit it (the
// keyboard to the script, at the cell). Escape in the script (not in Vim's
// keys) comes back here.
// Presentation mode on a Markdown file (or its preview): the preview, in
// the file's own split as a tab in front of it, so the window shows the
// rendered document, not its source; its tab is put back after.
u64 MarkdownFeature::present() {
    Doc* const front = docs_.front_doc();
    if (!front || front->md) return 0;  // (the preview in front already)
    Doc& d = *front;
    if (d.drawn_over() || docs_.front_language() != "markdown") return 0;
    const u64 id = d.id;
    Pane* const here = input_.keys_split();
    u64 shown = 0;
    layout_.each_tab_split([&](Pane* p, Doc& t, bool) {  // (its preview a tab of this split already)
        if (!shown && p == here && t.md && t.md->source == id && !t.md->notebook) shown = t.id;
    });
    if (shown) {
        layout_.tab_shown_there(shown);
        return id;
    }
    const std::string name = d.ed.path.empty() ? std::string("untitled") : d.ed.path.substr(d.ed.path.find_last_of('/') + 1);
    Doc* v = layout_.new_doc_in(here);
    v->title = "Preview: " + name;
    v->read_only = true;
    v->over = id;  // (in place of its file: its key and Esc go back, as from any such preview)
    v->md = std::make_shared<MdView>();
    v->md->source = id;
    status_.redraw();
    return id;
}

// A preview in place of its file (apppreview.cpp): begun with that line of
// the file (from 0) at its top; and the line there now, once it has been
// scrolled from where it began (false: it has not, or is no such preview).
void MarkdownFeature::start_at(Doc& view, u64 line) {
    if (view.md) view.md->start = line;
}

bool MarkdownFeature::read_to(const Doc& view, u64* line) const {
    if (!view.md || view.md->rows.empty() || view.md->start != ~0ull || view.md->top == view.md->placed) return false;
    *line = view.md->rows[std::min<size_t>(view.md->top, view.md->rows.size() - 1)].line;
    return true;
}

// Slides: the rows a `---` line starts (a thematic break, outside the
// front matter and code), else those of its headings of the first two
// levels; the preview's top put at the next one, or the one before.
bool MarkdownFeature::slide(Doc& view, int by) {
    MdView& v = *view.md;
    Doc* src = docs_.find_doc(v.source);
    if (!src || v.rows.empty()) return false;
    const std::string text = src->ed.buf.text(0, src->ed.buf.size());
    std::vector<u32> breaks, heads;
    bool fence = false, front = text.starts_with("---\n");
    u32 line = 0;
    for (size_t at = 0; at <= text.size(); ++line) {
        const size_t nl = text.find('\n', at);
        std::string_view l = std::string_view(text).substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        if (l.starts_with("```") || l.starts_with("~~~")) fence = !fence;
        else if (!fence) {
            if (line > 0 && front && (l == "---" || l == "...")) front = false;
            else if (!front && (l == "---" || l == "***" || l == "___")) breaks.push_back(line);
            else if (!front && (l.starts_with("# ") || l.starts_with("## "))) heads.push_back(line);
        }
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    std::vector<u32> starts;  // (the rows each slide starts at)
    const std::vector<u32>& marks = breaks.empty() ? heads : breaks;
    starts.push_back(0);
    for (const u32 m : marks) {
        u32 r = 0;
        while (r < v.rows.size() && (breaks.empty() ? v.rows[r].line < m : v.rows[r].line <= m)) ++r;  // (after the break; at the heading)
        if (r < v.rows.size() && r > starts.back()) starts.push_back(r);
    }
    v.slide = starts.back();
    u32 to = v.top;
    if (by > 0) {
        for (const u32 s : starts)
            if (s > v.top) {
                to = s;
                break;
            }
    } else {
        for (const u32 s : starts)
            if (s < v.top) to = s;
        if (to == v.top) to = 0;
    }
    if (to == v.top) return true;
    v.top = to;
    v.at_cell = false;
    status_.redraw();
    return true;
}

bool MarkdownFeature::key(const SDL_KeyboardEvent& k) {
    Doc* const front = docs_.front_doc();
    if (!front) return false;
    static u64 d_at = 0;  // (when d was last pressed: d d deletes)
    if (k.key == SDLK_D && k.repeat && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) && front->md && front->md->notebook) return panels_.key_taken(), true;  // (d held down is one d)
    const u64 d_before = std::exchange(d_at, 0);  // (any other key between them: not d d)
    if (front->md && front->md->notebook && !(k.mod & (SDL_KMOD_GUI | SDL_KMOD_ALT))) {
        MdView& v = *front->md;
        Pane* p = nullptr;
        size_t at = 0;
        Doc* src = layout_.tab_find(v.source, &p, &at) ? docs_.find_doc(v.source) : nullptr;
        const bool shift = k.mod & SDL_KMOD_SHIFT, ctrl = k.mod & SDL_KMOD_CTRL;
        const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
        // (Done on the script, in its split, the keyboard staying here.)
        auto on_script = [&](auto fn) {
            if (!src || !p) return false;
            Pane* const view = input_.keys_split();
            if (front->over && p == view) {  // (in place of the script: that in front for as long as it takes)
                const u64 id = front->id;
                layout_.tab_focus_at(p, at);
                fn();
                layout_.tab_shown_there(id);
                panels_.key_taken();
                status_.redraw();
                return true;
            }
            if (layout_.split_doc(p) != src) return false;
            layout_.split_lend(p);
            fn();
            layout_.split_lend(view);
            panels_.key_taken();
            status_.redraw();
            return true;
        };
        if (enter && shift && !ctrl) return on_script([&] { notebooks_.nb_run_cell(); });
        if (enter && ctrl && !shift) return on_script([&] { notebooks_.nb_cell(CellOp::kRunStay); });
        if (enter && !shift && !ctrl) {  // (edit mode: the script, at the cell)
            if (!src || !p) return false;
            layout_.tab_focus_at(p, at);
            if (workspace_.config().modal) docs_.vim_attach();
            return true;
        }
        if (!ctrl) {
            const u64 now = SDL_GetTicks();
            switch (k.key) {
                case SDLK_A: return !shift && on_script([&] { notebooks_.nb_cell(CellOp::kInsertAbove); });
                case SDLK_B: return !shift && on_script([&] { notebooks_.nb_cell(CellOp::kInsertBelow); });
                case SDLK_M: return !shift && on_script([&] { notebooks_.nb_cell(CellOp::kMarkdown); });
                case SDLK_O: return !shift && on_script([&] { notebooks_.nb_cell(CellOp::kBrowser); });
                case SDLK_Y: return !shift && on_script([&] { notebooks_.nb_cell(CellOp::kCode); });
                case SDLK_J: return !shift && on_script([&] { notebooks_.nb_cell(CellOp::kNext); });
                case SDLK_K: return !shift && on_script([&] { notebooks_.nb_cell(CellOp::kPrevious); });
                case SDLK_Z: return !shift && on_script([&] { src->ed.undo(); });
                case SDLK_D:
                    if (shift) return false;
                    if (d_before && now - d_before < 1000) return on_script([&] { notebooks_.nb_cell(CellOp::kDelete); });
                    d_at = now;
                    panels_.key_taken();
                    return true;
                default: break;
            }
        }
    }
    if (front->md)
        if (const std::shared_ptr<const MdPage> page = front->md->page; page && page->key && page->key(k)) {
            panels_.key_taken();
            status_.redraw();
            return true;
        }
    if (!front->md || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    // (Presenting: a slide at a time, as a presentation's keys go.)
    if (frame_.presenting() && !front->md->notebook) {
        switch (k.key) {
            case SDLK_RIGHT:
            case SDLK_PAGEDOWN:
            case SDLK_SPACE:
            case SDLK_N:
                if (slide(*front, (k.key == SDLK_SPACE && (k.mod & SDL_KMOD_SHIFT)) ? -1 : 1)) return panels_.key_taken(), true;
                break;
            case SDLK_LEFT:
            case SDLK_PAGEUP:
            case SDLK_BACKSPACE:
            case SDLK_P:
                if (slide(*front, -1)) return panels_.key_taken(), true;
                break;
            default: break;
        }
    }
    MdView& v = *front->md;
    const u32 page = v.shown > 3 ? v.shown - 2 : 1;
    const u32 last = static_cast<u32>(v.rows.size());
    switch (k.key) {
        case SDLK_UP:
        case SDLK_K: v.top = v.top ? v.top - 1 : 0; break;
        case SDLK_DOWN:
        case SDLK_J: v.top = std::min(v.top + 1, last); break;
        case SDLK_PAGEUP:
        case SDLK_B: v.top = v.top > page ? v.top - page : 0; break;
        case SDLK_PAGEDOWN:
        case SDLK_SPACE: v.top = std::min(v.top + page, last); break;
        case SDLK_HOME: v.top = 0; break;
        case SDLK_G:
            v.top = k.mod & SDL_KMOD_SHIFT ? last : 0;
            break;
        case SDLK_END: v.top = last; break;
        case SDLK_ESCAPE: {  // back to its file
            Pane* p = nullptr;
            size_t at = 0;
            if (!layout_.tab_find(v.source, &p, &at)) return false;
            layout_.tab_focus_at(p, at);
            break;
        }
        default: return false;
    }
    panels_.key_taken();  // (a letter's text is not typed after it)
    v.at_cell = false;
    status_.redraw();
    return true;
}

bool MarkdownFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    u32 row = 0, col = 0;
    Doc* const d = hit(static_cast<int>(mx), static_cast<int>(my), nullptr, &row, &col, nullptr);
    if (!d) return false;
    MdView& v = *d->md;
    const bool precise = w.y != std::floor(w.y);
    v.wheel -= w.y * (precise ? 1.0 : static_cast<double>(workspace_.config().scroll_lines));
    const int step = static_cast<int>(v.wheel);
    v.wheel -= step;
    v.top = static_cast<u32>(std::clamp(static_cast<i64>(v.top) + step, i64{0}, static_cast<i64>(v.rows.size())));
    v.at_cell = false;  // (scrolled by hand: where it is left)
    status_.redraw();
    return true;
}

// A click on the preview gives it the keyboard; on a link, follows it: a
// web address in the browser, a file beside the source in a tab.
bool MarkdownFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    u32 row = 0, col = 0;
    int bottom = 0;
    Doc* const d = hit(static_cast<int>(b.x * frame_.density()), static_cast<int>(b.y * frame_.density()), &pane, &row, &col, &bottom);
    if (!d) return false;
    MdView& v = *d->md;
    status_.redraw();
    const bool on_link = std::ranges::any_of(v.hits, [&](const MdView::Hit& h) { return h.row == row && col >= h.c0 && col < h.c1; });
    if (v.notebook && b.button == SDL_BUTTON_LEFT && !on_link) {
        // A notebook's cell: the script's cursor to the line it is of (its
        // first, for its outputs and what is between cells), the keyboard
        // to the script, the view staying where it is.
        const u32 all_rows = static_cast<u32>((bottom - v.y) / frame_.font().cell_h()), top_row = all_rows > v.shown ? all_rows - v.shown : 0;
        Pane* p = nullptr;
        size_t at = 0;
        Doc* src = layout_.tab_find(v.source, &p, &at) ? docs_.find_doc(v.source) : nullptr;
        if (!src || row < top_row || v.top + row - top_row >= v.rows.size()) return true;
        u64 line = v.rows[v.top + row - top_row].line;
        const auto in = std::upper_bound(v.heads.begin(), v.heads.end(), line);
        const u64 head = in == v.heads.begin() ? 0 : *(in - 1);
        for (const CellLines& c : notebook_cell_lines(src->ed.buf.text(0, src->ed.buf.size())))
            if (c.head == head && (line < c.first || line >= c.end)) line = c.first;
        layout_.tab_focus_at(p, at);
        Editor& ed = src->ed;
        line = std::min<u64>(line, ed.buf.line_count() ? ed.buf.line_count() - 1 : 0);
        if (workspace_.config().modal) docs_.vim_attach();
        ed.move_to(ed.buf.line_start(line), false);
        docs_.cursor_shown();
        v.followed = line, v.followed_head = head, v.at_cell = false;  // (it stays as it is: the click was on what is on show)
        return true;
    }
    input_.keys_back(pane);
    if (b.button != SDL_BUTTON_LEFT) return true;
    for (const MdView::Hit& h : v.hits) {
        if (h.row != row || col < h.c0 || col >= h.c1) continue;
        const std::string& link = h.link;
        if (link.starts_with("http://") || link.starts_with("https://") || link.starts_with("mailto:")) {
            layout_.open_link(link, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0);  // (a documentation page in the Docs tab)
        } else if (link.starts_with('#')) {
            // A place in it, its row to the top: the row of that name (a
            // footnote's text), the first row with a mark of a footnote
            // (back from its text), or a heading.
            const std::string want = percent_decoded(std::string_view(link).substr(1));
            u32 to = ~0u;
            for (u32 k = 0; k < v.rows.size() && to == ~0u; ++k)
                if (v.rows[k].id == want) to = k;
            if (to == ~0u && want.starts_with("fnref-")) {
                const std::string mark = "#fn-" + want.substr(6);
                for (u32 k = 0; k < v.rows.size() && to == ~0u; ++k)
                    if (std::ranges::any_of(v.rows[k].runs, [&](const MdRun& r) { return r.link == mark; })) to = k;
            }
            for (u32 k = 0; k < v.rows.size() && to == ~0u; ++k)
                if (!v.rows[k].heading.empty() && v.rows[k].heading == want) to = k;
            for (u32 k = 0; k < v.rows.size() && to == ~0u; ++k)  // (a heading written as HTML)
                if (MdSlugs().of(md_row_text(v.rows[k])) == want) to = k;
            if (to != ~0u) v.top = to;
        } else if (link.starts_with("trace:") || link.starts_with("cell:")) {
            notebooks_.nb_trace_go(v.source, link, v.top + row < v.rows.size() ? v.rows[v.top + row].line : 0);  // (a notebook's traceback, a note's cell's: the place it names)
        } else if (link.starts_with("blit-arch:")) {
            perf_.arch_link(link);  // (an architecture report's: what is behind a cell or an edge)
        } else if (Doc* src = docs_.find_doc(v.source); src && src->docs && !v.page) {
            layout_.docs_link(*src, link, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0);  // (the Docs tab's: from its page's address, as Enter on it goes)
        } else if (src && !(v.page ? v.page->path : src->ed.path).empty()) {
            const std::string of = full_path(v.page ? v.page->path : src->ed.path);
            if (pdf_link_read(link, nullptr, nullptr)) {  // (a PDF's page, wherever the file is now)
                layout_.open_link(pdf_link_from(link, parent_of(of)), false);
                break;
            }
            if (results_.follow(link, v.source) || notes_.follow_shown(link, of)) break;
            if (link.find("://") != std::string::npos && !is_remote(link) && !link.starts_with("file://")) {  // (another program's address, not a file's name)
                layout_.open_link(link, false);
                break;
            }
            std::string path = link.substr(0, link.find('#'));
            if (!is_remote(path)) path = picture_source(std::string(parent_of(of)), path, false);  // (its %20s read)
            if (path.empty()) break;
            // (file#L12: at its line 12)
            const size_t hash = link.find("#L");
            if (hash != std::string::npos && hash + 2 < link.size() && std::isdigit(static_cast<unsigned char>(link[hash + 2]))) docs_.go_to(path, static_cast<u32>(std::atoi(link.c_str() + hash + 2)), 0);
            else docs_.open_file(path, true);  // (one that is not there: said, not made)
        }
        break;
    }
    return true;
}

// The preview in front of its split (the first there is; `notebook`: a
// notebook's view only), and its split's bottom (null: none on show).
static const MdView* front_view(LayoutAccess& layout, bool notebook, int* bottom = nullptr) {
    const MdView* found = nullptr;
    layout.each_split([&](Pane*, Doc& d, int, int y, int, int h) {
        if (found || !d.md || (notebook && !d.md->notebook)) return;
        found = d.md.get();
        if (bottom) *bottom = y + h;
    });
    return found;
}

// The preview in front (the first there is), its rows as text (for the
// tests); with `how` 1, each run of a row in the colour it is drawn in
// ("[#rrggbb]text"); with 2, in its style, tone and link too
// ("[#rrggbb bi t1 >link]text": bold, italic, struck, underlined), a row
// with an id after that ("#id ").
std::string MarkdownFeature::dump(int how) {
    wait();
    int bottom = 0;
    if (const MdView* const view = front_view(layout_, false, &bottom)) {
        const MdView& v = *view;
        std::string out;
        for (const MdRow& r : v.rows) {
            if (!how) {
                out += md_row_text(r) + "\n";
                continue;
            }
            if (how == 2 && !r.id.empty()) out += "#" + r.id + " ";
            for (const MdRun& run : r.runs) {
                char hex[16];
                const float* c = v.palette[run.ink < 32 ? run.ink : 0];
                auto byte = [](float f) { return static_cast<int>(std::lround(std::clamp(f, 0.0f, 1.0f) * 255)); };
                std::snprintf(hex, sizeof hex, "[#%02x%02x%02x", byte(c[0]), byte(c[1]), byte(c[2]));
                out += hex;
                if (how == 2) {
                    if (run.style) out += ' ';
                    for (int s = 0; s < 4; ++s)
                        if (run.style >> s & 1) out += "bisu"[s];
                    if (run.tone) out += " t" + std::to_string(run.tone);
                    if (!run.link.empty()) out += " >" + run.link;
                }
                out += "]" + (run.pic ? run.pic->said : run.text);
            }
            out += "\n";
        }
        return out;
    }
    return "no preview\n";
}

// For the tests: where the preview in front shows a link that goes to
// `link` (the middle of its first cell, in the window's points; false: none
// on show), and the first row it shows, as text.
bool MarkdownFeature::link_point(std::string_view link, float* x, float* y) {
    int bottom = 0;
    if (const MdView* const view = front_view(layout_, false, &bottom)) {
        const MdView& v = *view;
        for (const MdView::Hit& h : v.hits) {
            if (h.link != link) continue;
            *x = static_cast<float>((v.x + v.pad_x + static_cast<int>(h.c0) * frame_.font().cell_w() + frame_.font().cell_w() / 2) / frame_.density());
            *y = static_cast<float>((v.y + v.pad_y + static_cast<int>(h.row) * frame_.font().cell_h() + frame_.font().cell_h() / 2) / frame_.density());
            return true;
        }
        return false;
    }
    return false;
}

std::string MarkdownFeature::top_dump() {
    int bottom = 0;
    if (const MdView* const view = front_view(layout_, false, &bottom)) {
        const MdView& v = *view;
        return "top " + std::to_string(v.top) + ": " + (v.top < v.rows.size() ? md_row_text(v.rows[v.top]) : std::string()) + "\n";
    }
    return "no preview\n";
}

bool MarkdownFeature::notebook(const Doc& d) { return d.md && d.md->notebook; }

// The columns a notebook's view (the first) draws its outputs in, by the
// width it last had (0: it has none, or has not been drawn yet).
u32 MarkdownFeature::nb_view_room(const Doc& src) {
    u64 gen = 0;
    std::shared_ptr<const std::vector<NotebookCell>> cells;
    if (!notebooks_.nb_model(src, &gen, &cells)) return 0;
    u32 room = 0;
    layout_.each_tab([&](Doc& d, bool) {
        if (!room && d.md && d.md->notebook && d.md->source == src.id && d.md->asked_width) room = nb_room(d.md->asked_width, *cells);
    });
    return room;
}

// For the tests: where the notebook's view shows its row `row` (from 0),
// in the window's points (its middle, a few columns in). False: not on show.
bool MarkdownFeature::nb_view_point(u32 row, float* x, float* y) {
    int bottom = 0;
    if (const MdView* const view = front_view(layout_, true, &bottom)) {
        const MdView& v = *view;
        const u32 all_rows = static_cast<u32>((bottom - v.y) / frame_.font().cell_h()), top_row = all_rows > v.shown ? all_rows - v.shown : 0;
        if (row < v.top || row >= v.top + v.shown) return false;
        *x = static_cast<float>((v.x + v.pad_x + static_cast<int>(kMargin + 12) * frame_.font().cell_w()) / frame_.density());
        *y = static_cast<float>((v.y + v.pad_y + static_cast<int>(row - v.top + top_row) * frame_.font().cell_h() + frame_.font().cell_h() / 2) / frame_.density());
        return true;
    }
    return false;
}

// For the tests: the notebook's view (the first there is, once drawn): the
// first row on show and the script's line it is of, then each row, as the
// line (from 1) it is of and its text (a picture by its file's name).
std::string MarkdownFeature::nb_view_dump() {
    wait();
    int bottom = 0;
    if (const MdView* const view = front_view(layout_, true, &bottom)) {
        const MdView& v = *view;
        std::string out = "top " + std::to_string(v.top) + " @" + std::to_string(v.top < v.rows.size() ? v.rows[v.top].line + 1 : 0) + "\n";
        for (const MdRow& r : v.rows) {
            MdRow named = r;
            for (MdPic& pic : named.pics) pic.src = pic.src.substr(pic.src.find_last_of('/') + 1);
            out += std::to_string(r.line + 1) + ": " + md_row_text(named) + "\n";
        }
        return out;
    }
    return "no notebook view\n";
}

// The date the preview's diagrams are drawn for, from now on (for the
// tests: a Gantt chart's today marker on a day of their own).
void MarkdownFeature::set_today(i64 day) {
    worker().day = day;
}

// The preview in front's Mermaid diagrams, laid out as its worker lays
// them out (for the tests): each one's size in points (or why it is not a
// picture), then where its nodes, subgraphs and labels are, and points
// along each edge, its ends first and last.
std::string MarkdownFeature::diagram_dump() {
    wait();
    int bottom = 0;
    if (const MdView* const view = front_view(layout_, false, &bottom)) {
        const MdView& v = *view;
        const Doc* src = docs_.find_doc(v.source);
        if (!src) return "no file\n";
        DiagramFont f;
        f.open(frame_.font().path(), frame_.font().index(), font_fallbacks());
        DiagramStyle st;
        st.font = &f;
        const float density = std::max(1.0f, static_cast<float>(frame_.density()));
        st.size = frame_.font().px() / density;
        st.room = static_cast<float>(v.asked_width) * static_cast<float>(frame_.font().cell_w()) / density;
        for (u32 i = 0; i < kMdInkCount; ++i) std::copy(v.palette[i], v.palette[i] + 3, st.palette.ink[i]);
        std::copy(frame_.theme_bg(), frame_.theme_bg() + 3, st.palette.bg);
        st.today = worker_ ? worker_->today() : diagram_today();
        std::string text = src->ed.buf.text(0, src->ed.buf.size());
        std::string out = "laid out " + std::to_string(worker_ ? worker_->laid.load() : 0) + "\n", block;
        // The pictures on show: their sizes and a hash of their pixels (the
        // same on every system, for the same font file).
        std::vector<std::string> pics;
        for (const auto& [name, pic] : v.diagrams) {
            if (!name.starts_with("diagram:")) continue;  // (a formula's)
            u64 h = 1469598103934665603ull;
            for (const u8 b : pic->rgba) h = (h ^ b) * 1099511628211ull;
            char line[80];
            std::snprintf(line, sizeof line, "picture %dx%d %016llx\n", pic->w, pic->h, static_cast<unsigned long long>(h));
            pics.emplace_back(line);
        }
        std::sort(pics.begin(), pics.end());
        for (const std::string& l : pics) out += l;
        out += "kept " + std::to_string(views_.pictures_unmade([](const std::string&) { return true; })) + "\n";  // (made pictures held, none let go)
        const DiagramLanguage* in = nullptr;
        int n = 0;
        for (size_t at = 0; at < text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            const std::string_view raw = std::string_view(text).substr(at, nl - at), line = diagram_trim(raw);
            at = nl + 1;
            if (!in) {
                if (line.starts_with("```") || line.starts_with("~~~")) in = diagram_fence(line.substr(3, line.find(' ') - 3));
                block.clear();
                continue;
            }
            if (!line.starts_with("```") && !line.starts_with("~~~")) {
                block += std::string(raw) + "\n";  // (as it is: a mindmap nests by indentation)
                continue;
            }
            for (const DiagramSaid& said : in->read(block)) {
                Drawing d;
                DiagramGeometry geo;
                std::string err = said.why;
                const u8 made = said.mermaid.empty() ? static_cast<u8>(kDiagramError) : diagram_make(said.mermaid, st, &d, &err, &geo);
                char head[96];
                std::snprintf(head, sizeof head, "diagram %d ", ++n);
                out += head;
                if (made == kDiagramDrawn) {
                    std::snprintf(head, sizeof head, "%.0fx%.0f\n", static_cast<double>(d.w), static_cast<double>(d.h));
                    out += head + geo.dump();
                    for (const std::string& left : said.left_out) out += "left out " + left + "\n";
                } else {
                    out += made == kDiagramError ? "error: " + (said.mermaid.empty() ? err : diagram_mistake(said.mermaid, said.lines, err)) + "\n" : std::string("cells\n");
                }
            }
            in = nullptr;
        }
        return out;
    }
    return "no preview\n";
}

bool MarkdownFeature::busy() const {
    if (!worker_) return false;
    std::lock_guard l(worker_->mu);
    return !worker_->todo.empty() || worker_->busy || !worker_->done.empty();  // (done: drawn, not yet taken: the view is still the old one)
}

}  // namespace blit
