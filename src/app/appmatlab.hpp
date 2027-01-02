#pragma once
// The MATLAB kept running, for runs and at its prompt for blit's own MATLAB
// features (matlab.hpp, matlabsession.hpp): the command window, the workspace,
// the path, figures, a script's %% sections, live scripts, its debugger's
// stops: a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "matlab.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct Doc;
struct FrameDesc;
struct TextView;
struct Theme;
struct MatlabSaid;

class MatlabFeature {
public:
    struct MatlabUi;
    MatlabFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, MatlabAccess& matlab,
                  LayoutAccess& layout, InputAccess& input, ViewAccess& views, WriteAccess& writes)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), matlab_(matlab), layout_(layout), input_(input),
          views_(views), writes_(writes) {}
    long pid() const;  // (the MATLAB kept running's process, 0 none)
    // A live script's tab (.mlx): its text (mlxedit.hpp) in place of the
    // bytes just read into it; the file its text makes, and written to it.
    void mlx_load(Doc& d);
    // App Designer's apps (appmlapp.cpp).
    void app_load(Doc& d);
    void app_drop(Doc& d);  // (its tab a plain text's from here on)
    bool app_bytes(Doc& d, std::string* bytes, std::string* why);
    bool app_save(Doc& d, std::string* err, unsigned flags);
    static bool app_file(const Doc& d);
    static bool app_fixed(const Doc& d);
    void app_refused();
    void app_tick();
    static void app_layout(const Doc& d, const Theme& theme, int cell_h, FrameDesc& fd, const TextView& v);
    static std::string app_dump(const Doc& d);
    static std::string code_of(std::string_view bytes, const std::string& path);
    static bool live(const Doc& d);
    bool mlx_bytes(Doc& d, std::string* bytes, std::string* why);
    bool mlx_save(Doc& d, std::string* err, unsigned flags);
    void mlx_make();  // the script (.m) in front as a live script
    MatlabUi& ui();
    void tick();
    int wait_ms() const;
    std::string warm(const std::string& cmd, const std::string& dir) const;
    std::string dump() const;
    void settle(u64 limit_ms);
    void answered(u64 limit_ms);
    std::string eval(const std::string& code, std::function<void(const MatlabSaid&)> each);
    void question(const std::string& what, const std::vector<std::string>& args, std::function<void(const std::string& json, const std::string& why)> done);
    void interrupt();
    void console();
    void command(const std::string& line, bool shown = true, std::function<void(int status)> ended = {});
    void console_enter(const std::string& typed);
    bool console_key(const SDL_KeyboardEvent& k);
    bool console_text(const char* text);
    void send_lines();
    std::string console_dump() const;
    void workspace();
    void path();
    void path_add();
    void path_save();
    void shadows();
    void stop_on(int what);  // 0 errors, 1 warnings, 2 NaN or Inf: on or off
    void release_pick();
    void restart();
    void figure_asked(long pid);
    void export_figure();
    void publish(const std::string& format);
    void import_mlx();
    void mlx_live();  // the .mlx in front as a plain-text live script
    void viewer(int what);  // 0 an LTI system's responses, 1 a filter's or a signal's
    void test_diff_show(const std::string& name, const std::string& message);

    std::string running() const;  // the command or section it is running, its first line ("" none)
    bool idle() const;            // at its prompt, nothing asked of it
    u64 workspace_stamp();  // (0: no workspace of the user's on this machine)
    bool workspace_copy(const std::string& file, const std::string& paths, const std::vector<std::string>& names, std::function<void(bool ok)> done);
    void vars_stale();  // (the workspace's variables asked for again: a notebook's cell ran)

    void value(const std::string& name, const std::string& slice = {});  // (a variable, or an expression, opened as a table)
    bool console_doc(const Doc& d) const;  // its console: what is typed goes to its program

private:
    void stop();
    void start_far(const std::string& host, const std::string& root);  // (the project's MATLAB on another machine, over SSH)
    bool far_figure(std::string& at);  // (false: being copied here)
    const Doc* octave_doc(const std::string& cmd) const;  // the tab of the script a `matlab -batch` command runs, null if none
    void octave_ran(const Doc* d) const;  // (a run is Octave's, for want of a MATLAB: said, with what it lacks for the file in front)
    std::string octave_live(const Doc* d) const;  // a live script (.mlx) as a .m, which Octave reads: its folder
    MatlabRunner runner() const;  // what blit's own features use: what runs, else what would
    std::string there(const std::string& path) const;  // a path as blit's MATLAB names it (another machine's: without ssh://host)
    std::string here(const std::string& path) const;   // and back, as blit names it
    void take();
    void fail(const std::string& why);
    void fail_said(const std::string& why);
    void busy_look();
    void pump();
    void far_ask(const std::string& id, const std::string& code, const std::string& line);
    void stops_again();
    void raw(const std::string& line, std::function<void(const MatlabSaid&)> each);  // a debugger's command, as it is
    void stopped();  // (it has stopped in its debugger: where, said)
    void console_fill(bool to_input);
    void console_state();
    void console_said(const std::string& text, u8 style, const std::string& link = {});
    void main_pane();
    void place_go(const std::string& place);
    void complete();
    static void read_history(MatlabUi& u);
    void workspace_shown(const std::string& json);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    MatlabAccess& matlab_;
    LayoutAccess& layout_;
    InputAccess& input_;
    ViewAccess& views_;
    WriteAccess& writes_;
    std::string app_said_;  // (why an app just opened is read only: said on the next frame)
    u64 app_refused_ns_ = 0;
    std::shared_ptr<MatlabUi> matlabui_;  // (made on the first frame)
    mutable std::set<std::string> octave_said_;  // the files whose runs in Octave have been told of
};

}  // namespace blit
