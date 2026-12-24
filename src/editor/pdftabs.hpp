#pragma once
// The PDF tabs: each a PDF document in a tab of its own (pdftabs.cpp says
// how it is read, drawn, found in and chosen from). This is what they show
// and what they are asked; the app around them (apppdf.cpp) has the tabs,
// the splits and the main loop, and is the Host: what they ask of it.
//
// A tab's view (PdfView) is the app's to keep, with its tab; it is opaque
// to it, and given back here to be drawn and asked. What changes wakes the
// main loop as Wake::kPdf.
#include <SDL3/SDL_events.h>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "look.hpp"

namespace blit {

class Renderer;
struct FrameDesc;
struct PdfPassage;
struct PdfView;

class PdfTabs {
public:
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual float scroll_lines() = 0;  // lines a notch of the mouse wheel
        virtual void redraw() = 0;
        virtual void copy(const std::string& text) = 0;     // into the system's clipboard
        virtual void open_url(const std::string& url) = 0;  // with the system's opener
        virtual void say(const std::string& what) = 0;
        // A passage chosen, to be saved to a note (`ask`: to one the user chooses).
        virtual void save(const std::string& path, const PdfPassage& passage, const std::string& text, bool ask) = 0;
    };

    PdfTabs(Host& host, Renderer& gpu);
    ~PdfTabs();
    PdfTabs(const PdfTabs&) = delete;
    PdfTabs& operator=(const PdfTabs&) = delete;

    static bool is_pdf_path(std::string_view path);
    static i64 file_stamp(const std::string& path);  // a file here: its change time (0 there, or none)

    // A view of the PDF at `full` for tab `doc`, being read from now.
    std::shared_ptr<PdfView> open(const std::string& full, u64 doc);
    // What the reader has done: documents read, pages drawn, text read and found.
    void sync(std::span<PdfView* const> all);
    // Those whose files have changed read again (another machine's looked at there first).
    void recheck(std::span<PdfView* const> all);
    // The views on show, each where its tab is, drawn; what they want drawn asked of the reader.
    struct Placed {
        PdfView* view;
        int x, y, w, h;
    };
    void layout(std::span<const Placed> on_show, FrameDesc& fd);
    static bool hit(const PdfView& v, int px, int py);  // (in pixels: as last laid out)

    // What it is asked: a key, text typed (its password, or what to find),
    // the mouse (in pixels).
    enum class Key {
        kNotMine,
        kText,     // taken, its text to come (text())
        kTook,     // taken
        kTookKey,  // taken, and the key's text is not typed after it
    };
    Key key(PdfView& v, const SDL_KeyboardEvent& k);
    // How many pages it has (0: not read, or locked); one gone to (from 0), as a jump Ctrl-O comes back from.
    static int pages(const PdfView& v);
    static int page(const PdfView& v);  // the one on show, from 0 (-1: not read, or locked)
    static bool locked(const PdfView& v);  // it asks for its password: what is typed is that
    static void go_page(PdfView& v, int page);
    // A place on a page (from 0; y in points down from its top) shown a
    // third of the way down the view (SyncTeX's forward search).
    void go_point(PdfView& v, int page, double y);
    // The page under the point (px, py) of the window, and where on it, in
    // points from its top left corner (SyncTeX's inverse search).
    static bool point_at(const PdfView& v, float px, float py, int* page, double* x, double* y);
    // A page shown (from 0), with what is looked for in it found (and the
    // first found on it or after it chosen); before it is read, once it is.
    void show(PdfView& v, int page, const std::string& find);
    // A passage shown, chosen, wherever it is now (at once, or once it is read).
    void show(PdfView& v, const PdfPassage& p);
    // The passages notes have of it, washed over its pages.
    void passages(PdfView& v, const std::vector<PdfPassage>& have);
    // The keys 2, P and s (S): two pages side by side, or not; the page on
    // show pinned beside the others, or let go; what is chosen to a note.
    void spread(PdfView& v);
    void pin(PdfView& v);
    void save(PdfView& v, bool ask);
    bool text(PdfView& v, const char* text);
    void wheel(PdfView& v, const SDL_MouseWheelEvent& e, float mx, float my, SDL_Keymod mod);
    void pinch(PdfView& v, float by, float mx, float my);
    void mouse_down(PdfView& v, const SDL_MouseButtonEvent& b, float px, float py);
    static bool held(const PdfView& v);  // the mouse pressed on it: moving the pages, or choosing text
    void mouse_motion(PdfView& v, float px, float py);
    void mouse_up(PdfView& v);

    // Whether anything is still to come: a document read, a page drawn, a find.
    bool busy(std::span<PdfView* const> all) const;

    // (The tests: the tab as they see it; with `what`, what was copied or
    // opened (v may be null), its outline, or where a page's text is; where
    // a page is drawn.)
    std::string dump(const PdfView& v) const;
    std::string dump_more(const PdfView* v, std::string_view what) const;
    static std::string page_rect(const PdfView& v, int page);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
