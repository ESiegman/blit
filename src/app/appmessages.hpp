#pragma once
// Binary messages read as a tree beside their bytes (appmessages.cpp):
// Protocol Buffers, CBOR, MessagePack, and any file a Kaitai Struct
// description says how to read (msgtree.hpp). A feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "msgtree.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class MessagesFeature {
public:
    MessagesFeature(BufferAccess& docs, PanelHost& panels, LayoutAccess& layout, TaskRunner& tasks, Status& status, Workspace& workspace, ViewAccess& views, InputAccess& input);
    ~MessagesFeature();
    MessagesFeature(const MessagesFeature&) = delete;
    MessagesFeature& operator=(const MessagesFeature&) = delete;

    void open();  // "Read the bytes as messages…"
    void tick();  // (once a turn of the loop: the value chosen lights its bytes, the byte chosen its value, bytes edited are read again)
    int wait_ms() const;                  // until the bytes edited are read again (-1: none are)
    void saved(const std::string& path);  // (a .proto or a .ksy: what is read by it is read again)
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string at(u64 doc) const;  // the path of the value the cursor is on, and its bytes: the status bar's ("": no such tab)
    std::string dump() const;       // (the tests: what the tree in front, or the last, is of and how it stands)

private:
    struct View;
    struct Row;
    using Shared = std::shared_ptr<View>;
    void choose(const std::string& path, std::shared_ptr<const std::string> bytes, u64 from, u64 cursor);
    void choose_message(MsgAsk ask, const std::string& path);
    void pick(const std::string& prompt, std::vector<Row> rows);
    void start(const std::string& path, MsgAsk ask);
    void read(const Shared& v, bool again);
    void show_first(const Shared& v, bool there);
    void read_more(const Shared& v, u32 all_of);
    void fill(View& v, u32 to = MsgNode::kNone);
    void link(View& v);
    void light(View& v, u32 node, bool go);
    void forget(View& v);
    Shared of_tree(u64 doc) const;
    Shared of_file(const std::string& path) const;
    BufferAccess& docs_;
    PanelHost& panels_;
    LayoutAccess& layout_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    ViewAccess& views_;
    InputAccess& input_;
    std::vector<Shared> open_;
    std::string clip_;  // (what y p, y y copied last: the tests')
};

}  // namespace blit
