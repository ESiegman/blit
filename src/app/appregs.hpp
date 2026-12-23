#pragma once
// A board's registers in the source, why it last reset, and its memory kept
// and compared (appregs.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct MemSnapshot;  // (memsnap.hpp)
struct SvdRegister;  // (svd.hpp)
struct RegMacro;     // (regsource.hpp)
using RegMacros = std::map<std::string, RegMacro, std::less<>>;

class RegsFeature {
public:
    RegsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, FrameAccess& frame);
    ~RegsFeature();
    void source_toggle();  // "Show registers in the source (or hide them)"
    void reset_show();     // "Show why the chip last reset"
    void snapshot_take();  // "Take a memory snapshot…"
    void snapshot_compare();  // "Compare two memory snapshots…"
    void stopped(bool stopped);  // (a board's stop; false: its session ended)
    void marks(FrameDesc& fd, size_t window);  // the registers' values after the lines that name them (a frame of one of blit's windows)
    bool register_at(const Doc& d, u64 line, size_t at, std::string* periph, std::string* reg);  // (the hover's)
    void tick();                 // (the reset cause's tab, as it is read anew)
    bool key(const SDL_KeyboardEvent& k);
    std::string dump(const std::string& what);  // (the tests: "regs", "reset" or "snap")

private:
    struct RegsUi;
    bool on() const;
    bool index_ready();
    void need(const std::vector<const SvdRegister*>& regs);
    const RegMacros& macros_of(const Doc& d);
    void want();
    void reset_plan_make();
    void reset_fill();
    void snapshot_read(const std::string& name, u64 addr, u64 len, std::function<void(MemSnapshot)> then);
    void snapshot_keep(const MemSnapshot& s);
    void compare_with(MemSnapshot older);
    void compare_fill(i64 line);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    FrameAccess& frame_;
    std::unique_ptr<RegsUi> ui_;
};

}  // namespace blit
