#pragma once
// Workspace: where blit is working. The settings and its version, the
// folders worked in (the build's, the file tree's, git's, the ones added
// beside it) and whether there is a window.
// One of the narrow interfaces AppCore is made of (appcore.hpp): a
// feature that needs no more than these takes them, not the whole of
// AppCore. App lends it (App::Lent, appcore.cpp); calls are from the
// main thread.
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct Config;
class NoteFolders;

class Workspace {
public:
    virtual ~Workspace() = default;

    // The settings as they are now (every layer: init.lua, overrides.conf,
    // the named workspace's, the profiles that apply, the project's
    // .blit/init.lua; App::all_settings), to be read; this blit's version.
    virtual const Config& config() = 0;
    virtual std::string version() = 0;

    // The folder worked in (the build's, else the file tree's), "" for none;
    // the build's (else the file in front's); the file tree's (null: none
    // is open); the git repository's ("" for none); where a terminal starts
    // with no folder open (the file in front's, else home).
    virtual std::string work_root() = 0;
    virtual std::string build_root() = 0;
    virtual const std::string* open_folder() = 0;
    virtual std::string git_root() = 0;
    virtual std::string default_workdir() = 0;

    // The folders added beside the file tree's in the session, and those set
    // (the file tree shown with them).
    virtual std::vector<std::string> extra_folders() = 0;
    virtual void set_extra_folders(const std::vector<std::string>& paths, bool show) = 0;
    // Folders of the open one to be heard of too when something in them
    // changes, though the file tree has not read them.
    virtual void hear_folders(const std::vector<std::string>& folders) = 0;
    // With folders added beside: the session folder the file in front is in,
    // else the one it was last (a tab of no file's keeps it). Without them,
    // the file tree's folder; "" with none open.
    virtual std::string front_folder() = 0;
    // The folders on this machine opened lately that are still there, the
    // last first; the code windows' in the Notes window too.
    virtual std::vector<std::string> recent_folders() = 0;
    // Those on other machines ("ssh://box/work"), the last first.
    virtual std::vector<std::string> recent_remote_folders() = 0;
    // Whether blit has a window (false: a test run's, which starts nothing
    // apart).
    virtual bool windowed() = 0;
    // The notes folder this window is the Notes window of (blit --notes),
    // its whole path; "" for a code window.
    virtual const std::string& notes_window() = 0;
    // The folders of notes open: notes.folder's (or the Notes window's), and
    // those beside it (notefolders.hpp).
    virtual const NoteFolders& notes_folders() = 0;
    // Whether blit may run programs for a file: its cells, a language server
    // or a formatter that reads it. Not for one in a folder of notes that
    // has not been let run (`why`: said).
    virtual bool may_run(const std::string& path, std::string* why = nullptr) = 0;
};

}  // namespace blit
