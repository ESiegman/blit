#pragma once
// The diagram tabs (appdiagramview.cpp): a feature's diagrams (a block
// design, an import graph, a trace as a sequence diagram...: diagrampage.hpp)
// each in a tab of its own, laid out and painted by blit on a thread
// (diagramtab.hpp) and shown as a picture (the picture tab's zoom and
// moving about), with no Markdown page between; and a Graphviz file's, a
// block design's or a memory map's picture beside it, painted again as it is edited. Keys:
// j k (Tab) choose a node, Enter goes into the diagram it holds or else to
// its lines or its source (s: its source), Backspace back out, ] [ the
// page's other diagrams, t its tables. The lines a chosen node has in tabs
// on show are lit there, and brought into view.
// A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "viewaccess.hpp"

namespace blit {

struct DiagramNode;
struct DiagramPage;
struct DiagramView;
struct Doc;
struct FrameDesc;

class DiagramViewFeature {
public:
    DiagramViewFeature(BufferAccess& docs, PanelHost& panels, Status& status, LayoutAccess& layout, InputAccess& input, ViewAccess& views, PerfAccess& perf)
        : docs_(docs), panels_(panels), status_(status), layout_(layout), input_(input), views_(views), perf_(perf) {}
    ~DiagramViewFeature();
    DiagramViewFeature(const DiagramViewFeature&) = delete;
    DiagramViewFeature& operator=(const DiagramViewFeature&) = delete;

    // A page in a tab of its own (the tab of the same title, if one is
    // open, shows it from now): that tab. Its page given again, as what it is
    // of changed: the diagram on show and the node chosen are kept.
    u64 open(DiagramPage page);
    void again(u64 tab, DiagramPage page);
    // The front tab's file drawn as a diagram beside it (diagram_file: a
    // Graphviz file, a block design, a memory map), painted again as it is edited; from
    // that diagram tab, back to the file.
    void beside();
    u64 follows(std::string* node);  // the file's tab the front one follows (0: none), the node chosen in it

    // Each frame: the files followed that changed, and a new theme or font,
    // painted again. A picture painted (Wake::kDiagram).
    void sync();
    void done();
    void marks(FrameDesc& fd);  // (the chosen node's lines, in the other splits)
    bool key(const SDL_KeyboardEvent& k);
    bool tables_key(const SDL_KeyboardEvent& k);  // (Enter in its tables' tab: before the other views', which read a word under the cursor)
    bool click(Doc& d, float px, float py);  // (window pixels) the node there chosen
    bool busy() const;
    std::string dump();  // the diagram tab in front, as the tests see it

private:
    struct Ui;
    Ui& ui();
    void paint(Doc& d);
    void choose(Doc& d, int node, bool show);
    void footer(Doc& d);
    bool to_lines(const DiagramNode& n);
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
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit
