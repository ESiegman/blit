#pragma once
// "Show the C++ written out plainly beside the file" (appexpand.cpp): the
// front file with its lambdas, range loops, implicit conversions and
// temporaries written out as a compiler reads them (cxxexpand.hpp), in a tab
// linked to it line by line. A feature of its own, through the parts of
// AppCore it takes.
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "cxxexpand.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class ExpandFeature {
public:
    // How a file's compile command is asked for (AsmFeature::compile_command).
    using Compile = std::function<void(const std::string& path, std::function<void(bool, std::vector<std::string>, std::string, std::string)> then)>;

    ExpandFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, LspAccess& code, LayoutAccess& layout, InputAccess& input)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), code_(code), layout_(layout), input_(input) {}
    void open(Compile compile);  // the front file's, as its own compiler reads it
    void other();                // as the next of the compilers there reads it

private:
    struct Shown {
        u64 source = 0, tab = 0;            // the file's tab, and this one
        std::string path;                   // the file's
        Compile compile;
        const CxxReader* by = nullptr;      // whose reading it is (null: its own compiler's, not known yet)
        std::vector<const CxxReader*> can;  // those there is a compiler for
        bool asking = false, again = false;
    };
    // One made: its text so far, and the commands it is made and checked with.
    struct Work;

    Shown* of(u64 tab);
    Shown* front();
    void ask(Shown& s);
    void look(Shown& s, std::vector<std::string> argv, std::string dir);
    void dump(Shown& s, std::shared_ptr<Work> w);
    void check(std::shared_ptr<Work> w);
    void checked(const std::shared_ptr<Work>& w, bool compiles);
    void show(Shown& s, const Work& w);
    void ended(Shown& s);
    void failed(Shown& s, const std::string& why);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    LspAccess& code_;
    LayoutAccess& layout_;
    InputAccess& input_;
    std::list<Shown> all_;
};

}  // namespace blit
