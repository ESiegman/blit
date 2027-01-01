#pragma once
// "Find the lines that lose precision" (appprecision.cpp, over
// precision.hpp): the program run under a checker of its arithmetic, on this
// machine or the one it is on, the lines found marked and listed, and a bad
// result followed back to the operation that caused it. A feature of its
// own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
struct FeedRun;
struct FrameDesc;
struct PrecisionChecker;
struct PrecisionPlace;
struct PrecisionReport;
struct PrecisionTarget;

class PrecisionFeature {
public:
    PrecisionFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build);
    ~PrecisionFeature();
    void find(bool choose);  // "Find the lines that lose precision", and "…with…": the checker chosen
    void stop();
    void show();             // the report's tab
    void follow();           // from the result at the cursor to what caused it
    void marks(FrameDesc& fd, Font& font);  // the notes after the lines
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump(const std::string& what);  // (the tests: "precision" the tab, "precisionnotes" the notes drawn in front)

private:
    struct Data;
    struct Asked;
    void look(const Asked& a, bool choose, const std::string& with = {});  // (with: the checker of that id)
    void rerun(const FeedRun& r);  // (one of Recent runs)
    void begin(const Asked& a, const PrecisionChecker& checker, const std::string& valgrind);
    void take(PrecisionReport report);
    void fill();
    void causes(size_t result);
    void go(const PrecisionPlace& p);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit
