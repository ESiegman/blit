#pragma once
// What a C++ compiler made of the front file (appcxxlayout.cpp): what each
// coroutine keeps in its frame and why, a class's virtual tables, and what
// exceptions add to each function, each as a table. What is read, and how,
// is cxxobject.hpp's. A feature of its own, through the parts of AppCore it
// takes.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "cxxobject.hpp"
#include "ir.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"

namespace blit {

class CxxLayoutFeature {
public:
    // How a file's compile command is asked for (AsmFeature::compile_command;
    // a header's: that of a source that includes it).
    using Compile = std::function<void(const std::string& path, std::function<void(FileCompile)> then)>;

    CxxLayoutFeature(BufferAccess& docs, ViewAccess& views, TaskRunner& tasks, Status& status) : docs_(docs), views_(views), tasks_(tasks), status_(status) {}
    void show(CxxLayout what, const Compile& compile);
    // (The tests: whether one is being made; the last table's title, what was said of it, and its rows.)
    bool busy() const { return busy_; }
    std::string dump() const;

private:
    // (note: what a heading says of the compiler and the options set for the file.)
    void compiled(CxxAsk ask, const std::string& host, const std::string& dir, u32 line, const std::string& note);
    void open(const std::shared_ptr<const CxxShown>& shown, const CxxTable& t, const std::string& host, const std::string& note);

    BufferAccess& docs_;
    ViewAccess& views_;
    TaskRunner& tasks_;
    Status& status_;
    u64 asked_ = 0;      // (a later one asked for: the earlier is not shown)
    bool busy_ = false;
    std::string last_;
};

}  // namespace blit
