#pragma once
// "Show why a concept or requires failed" (appconcept.cpp): the errors of the
// front file's compile that are of constraints, the one at the cursor's line
// shown as a tree of its parts (conceptfail.hpp), Enter going to each part's
// place in the source. A feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "conceptfail.hpp"
#include "inputaccess.hpp"
#include "ir.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class ConceptFeature {
public:
    // How a file's compile command is asked for (AsmFeature::compile_command).
    using Compile = std::function<void(const std::string& path, std::function<void(FileCompile)> then)>;

    ConceptFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, LayoutAccess& layout, InputAccess& input)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), layout_(layout), input_(input) {}
    void open(const Compile& compile);
    bool key(const SDL_KeyboardEvent& k);  // Enter, in its tab
    bool busy() const { return asking_; }

private:
    struct Asked {
        std::string path, host, dir;  // (the folder the compiler is run in, there)
        std::string note;             // (the compiler, where it is one of your own, and the options set for the file)
        u32 line = 0;                 // the cursor's, from 1
    };
    void run(Asked a, std::vector<std::string> argv);
    void read(const Asked& a, bool ok, const std::string& out);
    void pick(const Asked& a, std::vector<ConceptFailure> all, const std::string& first_error, bool ok);
    void show(const Asked& a, const ConceptFailure& f);
    void said(const Asked& a, const std::string& text);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    LayoutAccess& layout_;
    InputAccess& input_;
    bool asking_ = false;
    u64 tab_ = 0;
    u64 source_ = 0;                    // the tab of the file it was asked in
    std::vector<ConceptPlace> places_;  // of each of the tab's lines (line 0: none)
};

}  // namespace blit
