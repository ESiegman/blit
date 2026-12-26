#pragma once
// Living on a desktop (appdesktopfeature.cpp): a file blit's user cannot write
// saved as root (pkexec, sudo, a Mac's administrator prompt; on another
// machine, its sudo), the system's own
// dialogs for opening and saving (files.native_dialogs), an input method's
// text being composed drawn at the cursor (fcitx5, IBus), whether the desktop
// asks for less motion, and its keys that are blit's commands' too. A feature
// of its own, through the parts of AppCore it takes. (blit --doctor, a file
// changed on disk under it and the questions a save asks stay App's:
// appdesktop.cpp.)
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;

// A short command's first line of output ("" if it could not run); whether
// the desktop asks for less motion (1 yes, 0 no; $BLIT_REDUCE_MOTION says so
// in its place). (blit --doctor reports them too.)
std::string first_output_line(std::vector<std::string> argv);
int system_reduces_motion();
// What "Save with sudo" writes a file as root with: $BLIT_SUDO if set
// ("pkexec", "sudo", or a program run as pkexec is), else on a Mac the
// system's administrator prompt ("osascript"), elsewhere pkexec where there
// is a desktop to show its prompt on and sudo otherwise.
std::string sudo_way();

class DesktopFeature {
public:
    DesktopFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
                   SessionAccess& session);
    DesktopFeature(const DesktopFeature&) = delete;
    DesktopFeature& operator=(const DesktopFeature&) = delete;

    // "Save with sudo": the file in front written as root, on a worker;
    // whether one is under way; a save
    // refused for want of permission (saving as root offered: false if
    // that was not why).
    void save_sudo();
    bool sudo_busy() const;
    // (over: it was to be written whatever is on disk; why: what another machine said, for a file there)
    bool save_denied(const Doc& d, bool over = false, const std::string& why = {});

    // What the system's dialog is for (App's kFindOpen, kFindSave, kFindFolder).
    enum : int { kOpen = 2, kSave = 3, kFolder = 4 };

    // Open a file, Open a folder or Save as asked in the system's own
    // dialog (kOpen, kFolder, kSave: false if blit's box is to
    // ask); its answers acted on (Wake::kDesktop).
    bool native_dialog(int mode);
    void dialogs_done();
    bool dialogs_busy() const;  // (a system dialog shown and not answered, or its answer not yet acted on)

    // The desktop asked again whether it wants less motion (on a thread);
    // what it said (1: reduced; 0: not; -1: not known yet).
    void probe();
    int system_motion() const { return system_motion_; }

    // The desktop's and the input method's keys that are blit's commands'
    // too, a line each (Linux: GNOME's, IBus's).
    std::string key_clashes();

    // An input method's text being composed: what it says; given up (or
    // committed); where the cursor of the text is this frame (px; none);
    // drawn there, the system told where it is; what it holds (tests).
    void ime_edit(const SDL_TextEditingEvent& e);
    void ime_clear() { ime_text_.clear(); }
    void ime_cursor(int x, int y, int h) { ime_px_[0] = x, ime_px_[1] = y, ime_px_[2] = h; }
    void ime_layout(FrameDesc& fd);
    std::string ime_dump() const;

    struct Ui;  // (named outside: the system's dialogs' answers come on SDL's thread)

private:
    struct SavedAsRoot;
    void sudo_there(Doc& d, bool over);
    static void write_there(SavedAsRoot* x, std::string text, const std::stop_token& stop);
    void sudo_done(const SavedAsRoot& x);

    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    std::shared_ptr<Ui> ui_;
    Ui& ui();

    int sudo_pending_ = 0;    // (saves as root under way)
    int system_motion_ = -1;  // (what the desktop said last)
    bool motion_probing_ = false;

    std::string ime_text_;             // (empty: nothing being composed)
    i32 ime_start_ = 0, ime_len_ = 0;  // (the part the method has chosen, in characters)
    int ime_px_[3] = {-1, -1, 0};      // the text's cursor as laid out this frame: x, y, height (px); -1: none
    SDL_Rect ime_area_{-1, -1, 0, 0};  // where the system was last told it is (points)
    std::vector<u32> ime_cells_;       // (its cells, as drawn this frame)
};

}  // namespace blit
