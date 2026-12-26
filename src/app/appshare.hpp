#pragma once
// Two blits editing the same files (appshare.cpp, over share.hpp): live
// sharing, the host's and a guest's, the others' cursors drawn, following one,
// the terminal shown to the guests: a feature of its own, through the parts of
// AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "scriptaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;
struct TextEdit;

// How "Share this session" listens: a port of this machine's loopback (0:
// one the system gives), every address (lan), a Unix socket, or another
// machine's loopback through ssh.
struct ShareHow {
    u16 port = 0;
    bool lan = false, unix_socket = false;
    std::string ssh;  // a host: its loopback reaches the listener here (through blit's agent there)
};

class ShareFeature {
public:
    ShareFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, ScriptAccess& scripts, FrameAccess& frame,
                 LayoutAccess& layout, InputAccess& input, SessionAccess& session)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), scripts_(scripts), frame_(frame), layout_(layout), input_(input),
          session_(session) {}
    void pick();
    bool start(const ShareHow& how);
    void join_pick();
    bool join(const std::string& join);
    void stop();
    void follow_pick();
    void follow(const std::string& name);  // ("": no longer)
    void term();     // the terminal in front shown to the guests, read only (or no longer)
    // At the host: a guest chosen and removed, or made to read only (or let
    // edit again); those done to one by name.
    void guest_pick(bool remove);
    void guest_remove(const std::string& name);
    void guest_read_only(const std::string& name, bool on);
    void copy_join();
    std::string join_string() const;  // (the host's; "" while not known)
    void sync();     // (Wake::kShare: guests come, messages, links gone)
    void tick();     // (each turn: what changed here sent, the files shared now)
    void follow_step();  // (between frames: the view taken to the one followed)
    void marks(FrameDesc& fd);  // the others' cursors and selections, with their names
    void edited(u64 doc, const TextEdit& e);
    bool save(Doc& d);           // a guest's copy saved: the host asked to save it
    bool owned(const Doc& d) const;  // a guest's copy of a host's file (its saving is the host's)
    std::string word() const;    // (the status bar's)
    std::string dump();          // (the tests: who, what files, where each is)
    std::string file_text(const std::string& name);  // (the tests: a shared file's text here)
    bool settled(const std::string& want);
    void hold(bool on);  // (the tests: messages left waiting, to make edits concurrent)
    void state(std::string* role, std::string* join, std::string* host, std::vector<std::string>* peers, std::vector<std::string>* files) const;  // (blit.share.state)

private:
    struct Ui;
    struct Listen;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    ScriptAccess& scripts_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    std::shared_ptr<Ui> share_;  // (made the first time)
};

}  // namespace blit
