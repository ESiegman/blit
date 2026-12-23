#pragma once
// The canvas a system of blocks is drawn on (appsyscanvas.cpp): the diagram
// tab beside a .blocks file (sysblocks.hpp reads and draws it), whose
// blocks are added, moved, wired and renamed there, by keys or the mouse.
// Every edit is an edit of the file's text, one undo step, and the tab is
// drawn again from that text: there is nothing else to save.
// Keys: h j k l choose, H J K L move, a adds a block, p a port, w a wire,
// Enter goes in (a block's ports, a port's wire, a wire's other end) and
// Esc out, e changes what is chosen, x takes it out, u and U undo and redo,
// o lays the blocks out, ] [ go through what does not match.
// A feature of its own, over the diagram tabs (appdiagramview.hpp) and the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class DiagramViewFeature;
struct Doc;
struct SysEdit;
struct SysEnd;

class SysCanvasFeature {
public:
    SysCanvasFeature(DiagramViewFeature& tabs, BufferAccess& docs, PanelHost& panels, Status& status, LayoutAccess& layout, Workspace& workspace);
    ~SysCanvasFeature();
    SysCanvasFeature(const SysCanvasFeature&) = delete;
    SysCanvasFeature& operator=(const SysCanvasFeature&) = delete;

    void open();  // "Open the block canvas": the file in front's, or a new file's
    void sync();  // each frame: what the mouse holds, drawn where it is
    bool key(const SDL_KeyboardEvent& k);
    // The mouse on a diagram tab's picture (window pixels): pressed (true: a
    // canvas's, and it took it), moved, let go of.
    bool canvas(const Doc& d) { return text_of(d) != nullptr; }
    bool down(Doc& d, float px, float py, int clicks);
    bool motion(float px, float py);
    bool up();

private:
    struct Read;
    struct Drag;
    Doc* text_of(const Doc& canvas);
    const Read& read(const Doc& text);
    void make(u64 canvas, const SysEdit& e);
    void hold();
    void add_block(u64 canvas, int x, int y);
    void add_port(u64 canvas, const std::string& block);
    void change(u64 canvas, const std::string& id);
    void wire(u64 canvas, SysEnd from, int to_block);

    DiagramViewFeature& tabs_;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    LayoutAccess& layout_;
    Workspace& workspace_;
    std::unique_ptr<Read> read_;
    std::unique_ptr<Drag> drag_;
    std::string from_;  // the port a wire was gone to from
};

}  // namespace blit
