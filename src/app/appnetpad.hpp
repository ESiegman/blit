#pragma once
// Network requests written as text (appnetpad.cpp): the one at the cursor
// of a .http file sent, over HTTP, a WebSocket, TCP or UDP, its answer in a
// tab beside the file; a scratchpad of them; the secrets they name kept in
// the keychain. What a file says is nettext.hpp's to read, a conversation
// nettalk.hpp's.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "nettalk.hpp"
#include "nettext.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

struct FrameDesc;
class TcpClient;

class NetPadFeature {
public:
    // agent: what blit calls itself to a server.
    NetPadFeature(BufferAccess& docs, FrameAccess& frame, InputAccess& input, LayoutAccess& layout, PanelHost& panels, Status& status, TaskRunner& tasks, std::string agent);
    ~NetPadFeature();

    // The commands.
    void open_scratchpad();
    void send();  // the request at the cursor; in a message of one that is open, that message
    void stop();
    void secret_keep();
    void secret_forget();
    bool key(const SDL_KeyboardEvent& k);  // (Cmd+Enter in a .http file)

    static bool net_doc(const Doc* d);

    void marks(FrameDesc& fd);  // each request's faults and its last answer, after its line
    int wait_ms() const;        // until tick() has something to do (-1: it has not)
    void tick();
    std::string dump(const std::string& until);  // (the tests: the answer's tab, once `until` is in it)

private:
    using Values = std::map<std::string, std::string, std::less<>>;
    struct Run {  // a file's last request
        u64 doc = 0, tab = 0;
        std::string head;  // its line in the file, to find it there again
        NetAsk ask;
        std::stop_source stop;
        std::unique_ptr<NetTalk> talk;
        std::unique_ptr<TcpClient> line;
        bool going = false, bad = false, met = false;  // (met: the talk was told it is connected)
        std::string said;       // after its line: "200 OK, 1.2 KB, 34 ms"
        i64 shown_ms = 0, show_at = 0, leave_at = 0;  // (its tab written then; to be again; the line dropped then, whatever is unsent)
    };
    struct Seen {  // a file as it was last read
        struct Part {
            u64 line_at = 0;
            std::string head = {}, fault = {};
            u64 fault_at = 0;
        };
        u64 revision = ~0ull;
        std::vector<Part> parts;
    };

    const Seen& seen(const Doc& d);
    void secrets_then(u64 doc, const NetPlan& plan, std::function<void(const Values&)> then);
    void secret_ask(const NetSecret& s, std::function<void()> then);
    void secret_pick(const std::string& prompt, std::function<void(const NetSecret&)> then);
    void start(u64 doc, const std::string& head, NetAsk ask);
    void ask_http(const std::shared_ptr<Run>& r);
    void talk_news(const std::shared_ptr<Run>& r);
    bool talk_out(Run& r);
    void end(Run& r, const std::string& why);
    void tab_open(Run& r);
    void show(Run& r, bool now);
    void fill(Run& r, const ViewText& v, bool follow);

    BufferAccess& docs_;
    FrameAccess& frame_;
    InputAccess& input_;
    LayoutAccess& layout_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    std::string agent_;

    std::map<u64, std::shared_ptr<Run>> runs_;  // (by the file's tab)
    std::string asked_;                         // the last secret asked for (what the tests read)
    std::map<u64, Seen> seen_;

    struct Note {
        std::vector<u32> cells;
        u64 font = 0;
    };
    std::map<std::string, Note> notes_;  // (each text's cells, kept from frame to frame)
    std::vector<std::vector<GridNote>> note_views_;
    std::vector<std::vector<GridDeco>> deco_views_;
};

}  // namespace blit
