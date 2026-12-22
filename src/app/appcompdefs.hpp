#pragma once
// Compiler definition files (compdefsask.hpp): "Go between a compiler
// definition and its generated code", "Show what the compiler definition
// expands to", "Go to a compiler definition" and Go to the definition in
// one (appcompdefs.cpp): a feature of its own, through the parts of AppCore
// it takes.
#include <string>

#include "bufferaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct DefAnswer;
struct DefAsk;

class CompDefsFeature {
public:
    CompDefsFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace) : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace) {}
    void go();      // from an entry to the code generated from it, or back
    void expand();  // what the entry at the cursor expands to, in a tab
    void find();    // every entry listed, to go to one
    // Where the name at a byte of the file in front (~0: at the cursor) is
    // defined; false if the file is no definition file.
    bool definition(u64 at);
    bool busy() const { return asked_ != told_; }

private:
    bool ask(DefAsk* a, u64 at, bool generated_too, bool say);
    bool newest(u64 n);
    void answered(const DefAnswer& r, const std::string& what);

    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    u64 asked_ = 0, told_ = 0;  // the newest question's number, and the last told: an older one's answer is dropped
};

}  // namespace blit
