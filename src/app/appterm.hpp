#pragma once
// The terminals (appterms.cpp; termtabs.hpp has what they show and are asked):
// their tabs' engine made and lent the rest of blit (its Host); a new shell's
// environment; the serial, stream and link tabs among them; bytes sent,
// programs stopped, their process and device; their lines, screens and marks
// read (the tests' too); the shell's prompts and a command's output; a paste
// of several lines asked about; typing broadcast; a link Cmd+clicked; a report
// read as problems; the lines as a tab of text; keys and text to the one in
// front, and its predictive echo's next frame. A feature of its own, through
// the parts of AppCore it takes. (The terminals' split along the bottom, where
// a terminal's tab goes, and the mouse on them are App's: appterm.cpp.)
#include <algorithm>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "frameaccess.hpp"
#include "hdlaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

class TermTabs;
struct TermView;
class StreamTab;
class SerialTab;  // (serialtab.hpp)

class TermsFeature {
public:
    TermsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                 DebugAccess& debug, HdlAccess& hdl_tools, TermAccess& terms, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
                 SessionAccess& session);
    ~TermsFeature();
    TermsFeature(const TermsFeature&) = delete;
    TermsFeature& operator=(const TermsFeature&) = delete;

    // The terminals' engine, made the first time; let go of (as blit ends,
    // where App let go of it).
    TermTabs& tabs();
    void gone();

    // What a new terminal's shell is given besides what its login shell
    // sets: the project's environment, the CMake preset's, .env's, the run
    // configuration's (each turned off by its setting).
    std::vector<std::string> env(const std::string& dir);

    // A serial monitor's, a board stream's, any stream's tab, as such;
    // every serial and link tab, hidden ones too; a serial tab's line
    // changes under way; every terminal tab and one by its id (the hidden
    // split's too); the programs still running in them.
    static std::shared_ptr<SerialTab> serial(const Doc& d);
    static std::shared_ptr<LinkTab> link(const Doc& d);
    static std::shared_ptr<StreamTab> stream(const Doc& d);
    std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> links();
    std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> serials();
    bool lines_busy();
    std::vector<Doc*> all();
    Doc* doc(u64 id);
    size_t busy_count();

    // Bytes to its program, as typed; its program's process here and its
    // terminal's device (0, "": there, ended, or none); its program ended
    // (hard: killed), its tab and text kept.
    void send(const Doc& d, std::string_view bytes);
    void send_file(const Doc& d, std::string_view bytes);  // (a serial tab's: typing goes before the rest of it)
    bool send_paced(const Doc& d, const std::string& name, std::string_view text, const LineWait& wait);  // (a text file a line at a time; false: one is being sent)
    size_t file_stop(const Doc& d);                        // the rest of it not sent: how many bytes
    static bool hardware_tab(const TermView& v);  // (a serial port, a board stream, a device link)
    i64 pid(u64 doc);
    std::string tty(u64 doc);
    void let_go(u64 doc);  // (its program, which only held the terminal, is done)
    void stop(u64 doc, bool hard);

    // Its stored lines (taken again if they changed); one of them brought
    // into view; its screen as JSON members (the tests' driver).
    bool lines(const Doc& d, TermLines* out, size_t most = ~size_t{0});
    void view_line(const Doc& d, u64 line);
    std::string state_json(const Doc& d);

    // The terminal in front: the prompt before or after (by), the last
    // command's output selected; its lines as a tab of text; a report in
    // what it printed (or the one given) read as a build's problems.
    void prompt(int by);
    void select_output();
    // Its commands as blocks (TermTabs::fold and the rest): the output of
    // the one asked about folded or shown again, every long one folded, all
    // shown; filtered by a text asked for. Its output kept in a tab of text
    // beside (a pin: until that tab is closed), and compared with a later
    // run's.
    void fold();
    void fold_long();
    void unfold_all();
    void filter();
    void pin();
    void compare_pinned();
    void lines_tab();
    void report_problems(u64 id = 0);

    // A paste of several lines into a shell, asked about first; typing
    // broadcast (0: the one in front toggled, 1 every terminal, -1 none)
    // and what is typed sent on to the others; Cmd+click on a link (OSC 8).
    void paste_ask(u64 doc, const std::string& text);
    void broadcast(int how);
    void broadcast_to(const TermView& from, std::string_view bytes);
    void each_broadcast(const TermView& from, const std::function<void(TermView&)>& to);
    void open_uri(const std::string& uri, const std::string& dir);

    // A key, text, to the terminal in front (true: it took them); a key it
    // took as itself, whose text is not then typed; the wait until its
    // predictive echo's guesses need a frame (-1: none), and one due then.
    bool key(const SDL_KeyboardEvent& k);
    bool text(const char* text);
    bool spare_key(const SDL_KeyboardEvent& k);  // (a chord of the editor's that no command has)
    void key_up(const SDL_KeyboardEvent& k);
    bool drop_text() { return drop_text_ = true; }  // (true: as a key handler that took the key says)
    void keep_text() { drop_text_ = false; }
    bool guesses_due(u64 now) {  // (their frame come: true, once)
        if (!guess_due_ns_ || now < guess_due_ns_) return false;
        guess_due_ns_ = 0;
        return true;
    }
    int guess_wait_ms() const;
    void guess_due(u64 ns) { guess_due_ns_ = guess_due_ns_ ? std::min(guess_due_ns_, ns) : ns; }

    // For the tests: the screen of the terminal in front, its dim rows,
    // its marks; waits for text on it, on its last row, for a program in
    // front of its shell, for its guesses (predictive echo) all gone; a
    // Cmd+click on text in a terminal on show.
    std::string dump();
    std::string dim_dump();
    std::string drawn_dump();
    std::string marks_dump();
    std::string blocks_dump();  // (what is said beside its prompts: TermTabs::blocks_dump)
    bool wait(const std::string& text);
    bool wait_last(const std::string& text);
    bool wait_front(const std::string& text);
    bool wait_unguessed();
    bool click_text(const std::string& text);

private:
    void filter_ask(u64 doc_id, u64 command, const std::string& typed, const std::string& wrong);
    struct Host;
    std::vector<TermView*> on_show();
    // An output pinned: its tab, whose text it is, the command that printed
    // it (its line, and its number in the terminal it ran in), and the tab
    // of the last comparison with it.
    struct Pinned {
        u64 doc = 0, term = 0, id = 0, diff = 0;
        std::string line;
    };
    std::vector<Pinned> pins_;
    std::set<std::string> held_said_;  // (folders not trusted whose variables a terminal was started without, said)
    TermView* asked_terminal();
    Doc* tab_aside(const std::string& title);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    HdlAccess& hdl_tools_;
    TermAccess& terms_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    std::shared_ptr<Host> host_;
    bool drop_text_ = false;
    u64 guess_due_ns_ = 0;
};

}  // namespace blit
