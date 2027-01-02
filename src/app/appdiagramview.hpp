#pragma once
// The diagram tabs (appdiagramview.cpp): a feature's diagrams (a block
// design, an import graph, a trace as a sequence diagram...: diagrampage.hpp)
// each in a tab of its own, laid out and painted by blit on a thread
// (diagramtab.hpp) and shown as a picture (the picture tab's zoom and
// moving about), with no Markdown page between; and a Graphviz file's, a
// block design's, a memory map's (appmemmap.hpp) or a system of blocks'
// (appsyscanvas.hpp: edited there by its own keys) picture beside it,
// painted again as it is edited, and any of them saved as a PNG or an SVG
// (diagramsave.hpp) or as its text. Keys:
// j k (Tab) choose a node, Enter goes into the diagram it holds or else to
// its lines, the code generated from it or its source (s: those last two), Backspace back out, ] [ the
// page's other diagrams, t its tables. The lines a chosen node has in tabs
// on show are lit there, and brought into view.
// A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "diagram.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct DiagramNode;
struct DiagramPage;
struct DiagramView;
struct Doc;
struct FrameDesc;

class DiagramViewFeature {
public:
    DiagramViewFeature(BufferAccess& docs, PanelHost& panels, Status& status, LayoutAccess& layout, InputAccess& input, ViewAccess& views, PerfAccess& perf,
                       TaskRunner& tasks, Workspace& workspace, WriteAccess& writes)
        : docs_(docs), panels_(panels), status_(status), layout_(layout), input_(input), views_(views), perf_(perf), tasks_(tasks), workspace_(workspace), writes_(writes) {}
    DiagramViewFeature(const DiagramViewFeature&) = delete;
    DiagramViewFeature& operator=(const DiagramViewFeature&) = delete;

    // A page in a tab of its own (the tab of the same title, if one is
    // open, shows it from now): that tab. Its page given again, as what it is
    // of changed: the diagram on show and the node chosen are kept.
    u64 open(DiagramPage page);
    void again(u64 tab, DiagramPage page);
    // The front tab's file drawn as a diagram beside it (diagram_file: a
    // Graphviz file, a block design, a memory map), painted again as it is
    // edited; from that diagram tab, back to the file. The diagram's tab (0: none, or back).
    u64 beside();
    // "Save the diagram as a picture or text…": the one on show, as a PNG or
    // an SVG, or its Mermaid text to edit (.mmd, or added to a .md).
    // A schematic's or a netlist's tab (Doc::drawn): as a PNG or an SVG.
    void save();
    void save_schematic();
    // For what is not a diagram tab's (the waves on show): what `draw` puts
    // in the drawing, on a worker, written to a .svg or a .png, and said.
    void save_drawing(std::shared_ptr<FileWrite> w, std::function<bool(const DiagramStyle&, Drawing*, std::string*)> draw);
    u64 follows(std::string* node);  // the file's tab the front one follows (0: none), the node chosen in it

    // Each frame: the files followed that changed, and a new theme or font,
    // painted again.
    void sync();
    void marks(FrameDesc& fd);  // (the chosen node's lines, in the other splits)
    bool key(const SDL_KeyboardEvent& k);
    bool tables_key(const SDL_KeyboardEvent& k);  // (Enter in its tables' tab: before the other views', which read a word under the cursor)
    bool click(Doc& d, float px, float py);  // (window pixels) the node there chosen
    bool busy() const;

    // For a feature that edits what a diagram tab shows (appsyscanvas.cpp):
    // the file's tab it follows (0: none); the node chosen, by its id, one
    // chosen, and one to choose once the file, just edited, is drawn again;
    // whether it is being painted; where a point of the window is on its
    // grid, in cells, the cells it shows, and the line there (-1: none).
    u64 follows(const Doc& d) const;
    std::string chosen(const Doc& d) const;
    std::string chosen_about();  // (the front tab's: what is said of it)
    void choose_id(Doc& d, const std::string& id, bool show = true);
    void choose_next(Doc& d, std::string id);
    bool painting(const Doc& d) const;
    bool grid_at(const Doc& d, float px, float py, float* x, float* y) const;
    bool grid_shown(const Doc& d, int* x0, int* y0, int* x1, int* y1) const;
    int line_at(const Doc& d, float px, float py) const;
    std::string dump();  // the diagram tab in front, as the tests see it

private:
    struct Ui;
    struct Painted;
    // What a diagram is drawn in: the font, the theme's colours.
    struct Look {
        DiagramPalette palette;
        std::string font_path;
        int font_index = 0;
        std::vector<FontFile> fallbacks;
        float size = 13, density = 1;
    };
    Look look_now();
    Ui& ui();
    void paint(Doc& d);
    void painted(Painted& r);
    void choose(Doc& d, int node, bool show);
    void footer(Doc& d);
    std::string save_text(const std::string& path, std::string source);
    bool to_lines(const DiagramNode& n);
    bool to_code(const DiagramNode& n);
    void to_part(Doc& d, size_t part, int chosen);
    void tables(Doc& d);
    void tables_again(DiagramView& v);

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    LayoutAccess& layout_;
    InputAccess& input_;
    ViewAccess& views_;
    PerfAccess& perf_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    WriteAccess& writes_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit
