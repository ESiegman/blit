#pragma once
// "Check the specification" (appspec.cpp, over spec.hpp): a design written
// in Quint, TLA+ or Alloy given to a checker of its language, on the machine
// its file is on; what it says of each property in a tab, with the run that
// breaks one as steps and as a diagram; and its errors in the Problems list
// as the file is opened and saved. A feature of its own, through the parts
// of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct SpecChecker;
struct SpecPlace;
struct SpecReport;
struct SpecTool;

class SpecFeature {
public:
    SpecFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace);
    ~SpecFeature();
    void check(bool choose);  // "Check the specification", and "…with…": the checker, the way and the property chosen
    void stop();
    void show();       // what was found, in its tab
    void diagram();    // the run it shows, as a diagram
    void configure();  // a first configuration for a TLA+ module that has none
    void sync();       // each frame: a specification come to the front read for errors, a diagram in the theme's colours
    void saved(const std::string& path);
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump(const std::string& what);  // (the tests: "spec" the tab, "specerrors" once no file is being read)

private:
    struct Data;
    struct Asked;
    bool asked(Asked* a);
    void read(const Asked& a, std::function<void(Asked)> then);
    void look(const Asked& a);
    void missing(const std::string& language, const std::string& host);
    void pick(const Asked& a);
    void pick_property(Asked a);
    void begin(const Asked& a);
    void take(const Asked& a, SpecReport report, const std::string& why);
    void no_config(const Asked& a);
    void faults(const std::string& file, const SpecChecker& c, SpecReport* r);
    void fill(bool front_line = false);
    void go(const SpecPlace& p);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit
