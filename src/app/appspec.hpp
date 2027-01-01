#pragma once
// "Check the specification" (appspec.cpp, over spec.hpp): a design written
// in Quint, TLA+ or Alloy given to a checker of its language, on the machine
// its file is on; what it says of each property in a tab, with the run that
// breaks one as steps and as a diagram; and its errors in the Problems list
// as the file is opened and saved. A feature of its own, through the parts
// of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FeedRun;
struct SpecChecker;
struct SpecPlace;
struct SpecRecord;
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

    // ---- for a report made elsewhere and shown here (appspecrun.cpp)

    // What a report is of, and what its tab does with it.
    struct Shown {
        std::string front, language;  // the specification or its configuration, as blit names it
        u64 tab = 0;                  // the tab it was asked for in
        std::string faults;           // the file whose errors are the report's, in the Problems list
        std::function<void()> again;  // r ("": the check of the specification)
        std::function<void(const SpecReport&, size_t)> go;  // Enter on what was recorded: which of its events
    };
    // Whether a check may begin (else it is said that one goes on).
    bool free();
    // Whether its tab is in front, or its diagram or the checker's output.
    bool in_front() const;
    const std::function<void()>& again() const;  // (of the report shown)
    std::string front() const;                   // (the same: Shown::front)
    // The checkers a machine has, by their ids.
    void tools(const std::string& host, std::function<void(const std::map<std::string, SpecTool>&)> then);
    void missing(const std::string& language, const std::string& host);
    // Work on the feature's thread, said to go on in the status bar and the
    // tab; what it returns is done here at its end (nothing, where it was
    // stopped): take(), or could_not(). `run`: the check as Recent runs
    // keeps it (finishedruns.hpp), of the project that `dir` is in.
    using Doing = std::function<void(const std::string&)>;
    void work(const std::string& started, const std::string& host, const std::string& dir, FeedRun run, std::function<std::function<void()>(std::stop_token, const Doing&)> job);
    void take(const Shown& of, SpecReport report, const std::string& why);
    void could_not(const std::string& why);  // the checker did not run: said

private:
    struct Data;
    struct Asked;
    bool asked(Asked* a);
    void read(const Asked& a, std::function<void(Asked)> then);
    void look(const Asked& a);
    void pick(const Asked& a);
    void pick_property(Asked a);
    void begin(const Asked& a);
    void rerun(const FeedRun& r);
    void no_config(const Asked& a);
    void faults(const std::string& file, const std::string& checker, SpecReport* r);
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
