#pragma once
// Simulink models, and generated code (appslx.cpp): "Show the Simulink
// model", "Run the Simulink model (sim)", "Go to the generated code, or back
// to its source" and "Compare fixed point with floating point…". A feature
// of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct GenPlace;
struct SlxCompared;

class SlxFeature {
public:
    SlxFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, MatlabAccess& matlab, TaskRunner& tasks)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), matlab_(matlab), tasks_(tasks) {}
    void show();     // a Simulink model's systems, read without Simulink
    void run();      // sim() in MATLAB, its logged signals plotted
    void go();       // a block or a source line to what was generated from it, or back
    void compare();  // a fixed-point run against a floating-point one, signal by signal
    bool busy() const { return busy_ > 0; }  // (the tests)

private:
    struct Read;
    void pick(std::function<void(const std::string&)> then);  // the .slx in front, else the project's
    std::string code_root(const std::string& path);           // where the code made from a file is looked for
    void open(const std::string& path, std::shared_ptr<SlxCompared> compared);
    void show_read(const std::shared_ptr<Read>& r, const std::shared_ptr<SlxCompared>& compared, size_t chosen);
    void work(std::function<std::function<void()>()> make);   // on a worker, what it gives back then done here
    void to_place(std::vector<GenPlace> places);              // there, or asked which
    void run_twice(const std::string& path);
    bool runs_here(const std::string& path);  // (else said: a model on another machine)
    void tables();
    void compared(const std::string& model, std::shared_ptr<SlxCompared> c);

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    MatlabAccess& matlab_;
    TaskRunner& tasks_;
    std::vector<std::pair<u64, std::shared_ptr<Read>>> shown_;  // the model tabs open, and what each was made from
    std::string tolerance_ = "2 steps";
    int busy_ = 0;
};

}  // namespace blit
