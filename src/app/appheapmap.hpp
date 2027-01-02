#pragma once
// A heap as a live map (appheapmap.cpp): a program run with blit's
// allocator, the heap of the board being debugged, and a GPU's memory at the
// cursor of a trace, each in a tab of its own; and a program's map as it was
// kept with its run (appheapkept.hpp), opened again. heapmap.hpp is the model, heapfile.hpp and heaptarget.hpp read it,
// heapdraw.hpp draws it. A feature of its own, through the parts of AppCore
// it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "frameaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
class HeapKept;
class UiPaint;
struct FrameDesc;
struct Theme;

class HeapMapFeature {
public:
    HeapMapFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame, BuildAccess& build, DebugAccess& debug, PerfAccess& perf);
    ~HeapMapFeature();

    void run_ask();  // "Run the program with a live heap map…"
    void board();    // "Show the board's heap as a map"
    void trace();    // "Show the GPU's memory at the trace's cursor as a map"
    void compare();  // "Compare with another heap map…"

    void stopped(bool stopped);  // (a board's session stopped, or ended)
    u64 board_tab_on_show();     // (0: it is not: kept on show as the session ends)
    void tick();                 // (once a turn of the loop)
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    bool wheel(const SDL_MouseWheelEvent& w);
    bool pinch(float by);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    void mouse_motion(const SDL_MouseMotionEvent& m);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) the map, under the lines at its top
    std::string dump(const std::string& arg);  // (the tests)

private:
    struct Tab;
    struct Program;
    struct Board;
    struct Trace;
    struct Kept;
    std::vector<std::shared_ptr<Tab>> tabs() const;
    Tab* front();
    std::shared_ptr<Tab> on_show_at(float x, float y);
    void run(const std::string& command, const std::string& cwd);
    void program_known();
    void program_read();
    void program_named();
    void open_kept(const std::string& path);
    void board_layout(std::function<void()> then);
    void board_read();
    void board_round();
    void board_live();
    void trace_read();
    void trace_step(int by);
    void show(Tab& t, std::shared_ptr<const struct HeapView> v);
    void fill(Tab& t);
    void draw(const std::shared_ptr<Tab>& t);
    void pick(Tab& t, const struct HeapSpot& s);
    void zoom(Tab& t, int by, u64 about, int about_y);
    void stack(const Tab& t);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    FrameAccess& frame_;
    BuildAccess& build_;
    DebugAccess& debug_;
    PerfAccess& perf_;
    std::shared_ptr<Program> program_;
    std::shared_ptr<Board> board_;
    std::shared_ptr<Trace> trace_;
    std::unique_ptr<HeapKept> keeper_;
    std::vector<Kept> kept_;
    int busy_ = 0;
};

}  // namespace blit
