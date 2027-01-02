#pragma once
// Other machines (appremote.cpp, appremotemore.cpp; remote.hpp has the
// connections, remotefiles.hpp the threads that read, write and list files
// there): their files in tabs, read and saved on threads, closing and quitting
// waiting for saves; the connections followed, ssh's questions in the box
// (answered from the keychain), the log, the agent stopped; each machine's
// colour; the room left on a disk; Slurm's interactive allocation; copies,
// uploads and downloads: a feature of its own, through the parts of AppCore it
// takes.
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "frameaccess.hpp"
#include "gitaccess.hpp"
#include "hops.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "remotefiles.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct RemoteEntry;

class RemoteFeature {
public:
    RemoteFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo,
                  BoardAccess& board, LspAccess& code, PythonAccess& python, NotebookAccess& notebooks, TermAccess& terms, FrameAccess& frame,
                  LayoutAccess& layout, InputAccess& input, SessionAccess& session, ViewAccess& views, WriteAccess& writes)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), repo_(repo), board_(board), code_(code),
          python_(python), notebooks_(notebooks), terms_(terms), frame_(frame), layout_(layout), input_(input), session_(session), views_(views), writes_(writes) {}
    void start();
    void gone();  // (the files' threads and the connections let go: as blit goes, before the documents)
    void sync();  // (Wake::kRemote)
    bool busy() const;  // files on their way, or copies
    void reconnect();
    void log();
    std::string log_text() const;
    void settings();  // the agent's times and the host table, from the settings, for the connections
    void stop_agent();  // the agent on the front tab's machine stopped, with all it runs (asked first)
    void sequence();    // blit's messages with an agent as a sequence diagram
    void keep_working(bool keep);  // (quitting) what the agents there keep working, kept running or ended
    // A question ssh asks while connecting (remote.hpp), in the box; what
    // its answer is kept by in the keychain; the programs' questions kept
    // there from the box (and one kept there, or taken out).
    void asks();
    bool ask_kept_answer(const RemoteAsk& a);  // (asks) looked up in the keychain: true while that is waited for
    static std::string ask_key(bool program, const std::string& host, const std::string& prompt);
    const std::set<std::string>& asks_kept();
    void ask_kept(const std::string& key, bool kept);
    // A machine's own colour (remote.host_colors), as red, green and blue
    // from 0 to 1: its settings' (remote.hosts.NAME.color), else one made
    // from its name. false: none (this machine, or colours off).
    bool host_rgb(const std::string& host, float rgb[3]) const;
    static std::string doc_host(const Doc& d);  // the machine a tab is on: its file's, its terminal's ("": this one)
    std::string host_colors_dump();  // (tests) each machine of the tabs, with its colour as #RRGGBB
    // A file there: read (again), read for "Compare with disk", saved (the
    // text as it is, written on a thread of its own while typing goes on;
    // over: even if it has changed there since it was read).
    void load(const Doc& d, bool reload);
    void compare(const Doc& d);
    void revert(const Doc& d);  // (its text there put in the tab, whatever was changed here)
    bool save(Doc& d, bool over = false, bool read_only = false);  // (read_only: a read-only file too. false: its encoding cannot hold the text, which is said)
    bool read_only_there(u64 doc) const;  // its last save found its file there read-only, which is still to be asked about
    void read_only_asked(u64 doc);        // (it is being asked)
    bool saving(u64 doc) const;       // a save of it is under way
    bool saving_all(const Doc& d) const;  // and nothing but that has changed it
    void forget(u64 doc);  // its text is about to go: a save of it takes its own copy first
    // Closing its tab, or quitting, waits for saves in a box that says so
    // (true: it waits; Esc calls the close or quit off).
    bool hold_close(const Doc& d);
    bool closing(u64 doc) const;  // its tab closes once it is written there
    bool hold_quit(bool asked);
    // Saves made while a machine could not be reached: kept, and made once
    // it is back (asked first if the file changed there meanwhile).
    // The texts asked to be saved there and not written yet, and what is
    // called as they change, for them to outlive blit (App::snap_save).
    // all: those their tabs still hold too.
    std::vector<RemoteFiles::Unwritten> unwritten(bool all);
    std::function<void()> unwritten_changed;
    bool save_queued(u64 doc) const;
    std::string queue_dump();  // (tests) the files whose saves wait for their machine
    // A folder there, for the box that opens files: true with its entries,
    // false while they are on their way (the box is told when they come).
    bool listing(const std::string& dir, std::vector<RemoteEntry>* out);
    bool listing_busy() const;
    // An errand to another machine for the main thread (a file looked for
    // there, a report read back), run on a thread of its own in the order
    // asked: `work` returns what the main thread then does (false: there
    // are no other machines, and it was not taken).
    bool errand(RemoteErrand work);
    // A commit's or an image's files (treehost.hpp) as a top folder of the
    // Files tab beside the project, once they are read (or why they are not).
    void browse(const std::string& address);
    std::string unreached() const;  // the machine of what was opened while it could not be reached ("": none)
    void unreached_drop(const std::string& opened);  // something else opened: that one is not opened when it can be
    // (appremotemore.cpp) The room left on a machine's disk (df, quota)
    // looked at as it connects; Slurm's interactive allocation, in a
    // terminal; files carried between this machine and another (dropped on
    // the tree, or "Download…").
    void room_check(const std::string& host);
    std::string machine_in_front(std::string* there) const;  // of the tab in front, or the folder ("": this one); there: the folder on it
    void salloc();
    // The one list of machines (machines.hpp): ssh's hosts, and the
    // containers, pods, jobs' nodes, Linux environments and WSL
    // distributions found on this machine, on the one in front and on those
    // connected, the rows of the kind `at` first (none: as they come, ssh's
    // hosts first). The one chosen is opened: at its folder, if its row
    // names one, else machine_go().
    void machines_open(std::optional<MachineGroup> at = {});
    // Straight to a machine of any kind, by its host: the box that opens
    // folders, at its home.
    void machine_go(const std::string& host);
    bool drop(const std::string& file, float x, float y);  // a file dropped on the tree: false if not onto another machine's folder
    void upload(const std::string& from, const std::string& dir);
    void download();
    // A copy of a file saved on another machine, or on this one from another
    // ("Save a copy on…"): read and written on a thread of its own, and said.
    void copy_pick(bool here);
    // (replace: over what is there, which has been asked about.)
    void copy_file(const std::string& from, std::shared_ptr<FileWrite> out, bool replace);

private:
    struct Ui;
    struct Machines;  // (the list of machines, while it is open)
    void machines_list(std::optional<MachineGroup> at, const std::string& wsl_of);  // (wsl_of: a Windows machine whose distributions are wanted, connected to if it is not; "": none)
    void machines_ask(const std::shared_ptr<Machines>& m, const HopKind& kind, const std::string& on, const std::string& there);
    void machines_show(const std::shared_ptr<Machines>& m);
    void machines_chosen(const std::shared_ptr<Machines>& m, int row);
    void saved();
    void hold_box(u8 what, u64 doc);
    void copy_sync();
    void carry_into(const std::string& from, const std::string& dir);
    void carry_as(const std::string& from, const std::string& dir, const std::string& as, std::stop_token stop);
    void carried(bool ok, const std::string& said, const std::stop_token& stop);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    GitAccess& repo_;
    BoardAccess& board_;
    LspAccess& code_;
    PythonAccess& python_;
    NotebookAccess& notebooks_;
    TermAccess& terms_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    ViewAccess& views_;
    WriteAccess& writes_;
    std::shared_ptr<Ui> remote_;
    std::shared_ptr<Machines> machines_;
    std::set<std::string> asks_kept_;
    bool asks_kept_read_ = false;
    std::vector<std::string> room_said_;  // (tests) what the room check said
    std::mutex copy_mu_;
    std::vector<std::pair<std::string, int>> copy_said_;  // (copy_mu_) what each copy that ended has to say, and how loudly
    std::vector<std::shared_ptr<FileWrite>> copy_kept_;   // (copy_mu_) those that took another file's place, to be undone
    std::atomic<int> copies_{0};                          // copies on their way
};

}  // namespace blit
