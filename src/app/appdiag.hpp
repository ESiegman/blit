#pragma once
// What blit says about itself (appdiag.cpp): what it is doing and how much
// memory it holds (the self-diagnostics view, with the log of what held its
// main thread too long), what it has asked of the network, and the language
// servers (each one's state and log, the files they could not read): a feature
// of its own, through the parts of AppCore it takes.
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "scriptaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

u64 resident_bytes();       // this process's resident memory now, and the most it has been (0: not known here)
u64 peak_resident_bytes();
u64 own_memory_bytes();     // resident, without files' pages mapped (a Mac's footprint)

class DiagFeature {
public:
    DiagFeature(BufferAccess& docs, Status& status, Workspace& workspace, LspAccess& code, ScriptAccess& scripts, LayoutAccess& layout,
                SessionAccess& session)
        : docs_(docs), status_(status), workspace_(workspace), code_(code), scripts_(scripts), layout_(layout), session_(session) {}
    void slow_note(const std::string& what, u64 ns);  // the main thread held `ns` by `what`: logged past diag.slow_ms
    void state_show();     // "Show blit's own state"
    void net_log_show();   // "Show the network log"
    void servers_show();   // "Show the language servers"
    void servers_choose(); // a language server's log, chosen and opened
    void failures_show();  // the files the language servers could not read

private:
    std::string state_text();
    std::string net_log_text();
    std::string servers_text();
    std::string failures_text();

    BufferAccess& docs_;

    Status& status_;

    Workspace& workspace_;

    LspAccess& code_;

    ScriptAccess& scripts_;

    LayoutAccess& layout_;

    SessionAccess& session_;
    struct SlowOp {
        i64 when_ms = 0;
        double ms = 0;
        std::string what;
    };
    std::vector<SlowOp> slow_ops_;  // (the last 200)
};

}  // namespace blit
