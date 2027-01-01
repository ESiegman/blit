#pragma once
// Serial monitors (appserial.cpp, serialtab.hpp): "Open a serial port…",
// the board's port, the commands on the serial or RTT tab in front, the
// numbers in its lines plotted, the ports let go of while a board is
// flashed, and the picker docked along the bottom: a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct FrameDesc;
struct SerialConfig;
struct SerialPortId;
class SerialTab;
class StreamTab;
enum class SerialReturn : u8;

class SerialFeature {
public:
    SerialFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                  BoardAccess& board, TermAccess& terms, FrameAccess& frame, LayoutAccess& layout, DeviceAccess& devices, InputAccess& input, WriteAccess& writes);
    bool busy() const;  // the ports being listed
    void pick();        // "Open a serial port…"
    void board();       // "Open the board's serial monitor"
    SerialPortId port_at(const std::string& path);  // a path typed: ssh://host/dev/... there, a bare one on the project's machine
    // A serial tab opened, its crash dumps decoded with the ELF and patterns
    // of `board` (a run configuration's), else of the run configuration whose
    // port it is, else the newest ELF.
    void open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const BuildTask* board);
    void monitor(const SerialPortId& id);  // one opened as the settings say, or its tab shown where it is open already
    // The serial tab (or the serial or RTT tab: stream_here) in front, else
    // the one on show, else the only one open (say: none is said).
    std::shared_ptr<SerialTab> here(Doc** doc = nullptr, bool say = true);
    std::shared_ptr<StreamTab> stream_here(Doc** doc = nullptr, bool say = true);
    void speed_pick();
    void return_pick();
    void stamps();
    void hex();
    void log_pick(bool raw = false);  // (raw: the device's own bytes, no times)
    void log_stop();
    void watch_pick();  // a pattern the tab's lines are lit and said for
    void watch_stop();
    void plot();       // the numbers in a serial or RTT tab's lines plotted, in a wave tab beside it
    void plot_stop();
    void plot_save();  // as CSV
    void plot_news(const Doc& d);
    void send_pick();
    void send_paced_pick();  // (a line at a time)
    void send_stop();  // the file being sent given up
    void send_lines();  // the editor's selection, or its cursor's line, to the serial or RTT tab
    void line(bool dtr);
    void reset(bool esp);
    void send_break();
    void sequence();  // the serial tab's bytes both ways as a sequence diagram
    void settle();      // (the tests: the listing waited for)
    std::string dump();  // (the tests: the tab in front, and the picker's last rows)
    // The docked picker, along the bottom: the Serial button with no board's port.
    void dock_show(bool on);
    bool dock_on() const;
    int dock_px();
    void dock_layout(int w, int h, FrameDesc& fd);
    bool dock_hover(int px, int py);
    bool dock_mouse_down(int px, int py, int clicks);
    std::string dock_dump();

private:
    struct SerialUi;
    void listed(const std::vector<struct PortRow>& ports, const std::string& why);
    void dock_rescan();
    void dock_open();
    bool dock_in(int px, int py);
    void dock_act(int kind, int arg, int clicks);
    void show(u64 doc);  // (an open one's tab shown, its port taken again if it was let go of)
    static DeviceClaim claim_of(const SerialPortId& id, const std::string& device);  // its port, at the desk
    std::shared_ptr<SerialTab> tab_of(u64 doc);
    Doc* port_doc(u64 doc);
    void file_pick(const std::string& what, std::function<void(Doc& to, const std::string& path, std::string bytes)> send);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BoardAccess& board_;
    TermAccess& terms_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    DeviceAccess& devices_;
    InputAccess& input_;
    WriteAccess& writes_;
    std::shared_ptr<SerialUi> serialui_;  // (made the first time)
    std::string line_wait_ = "20";        // (what was last waited for after each line of a file)
};

}  // namespace blit
