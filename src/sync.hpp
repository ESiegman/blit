#pragma once
// Sync instead of an agent (.blit/sync.json): the folder is edited here and
// copied to a machine that won't run blit's agent (a locked-down cluster, an
// appliance, a small ARM board) with rsync over ssh. A file is copied as it
// is saved; the whole folder on demand; its build and its program run there
// over ssh, the build's paths there written as the folder's here.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct SyncPlan {
    std::string host;  // as ssh takes it: "me@board", "board"
    std::string port;  // "" ssh's own
    std::string path;  // the folder there: "/home/me/proj" ("~/proj" too)
    std::vector<std::string> exclude = {".git", ".blit", "build", "node_modules", ".venv", "__pycache__"};  // (rsync's patterns; the file's own replace these)
    bool remove = false;  // rsync --delete: what is gone here goes there (a whole sync's only)
    bool on_save = true;  // each file copied as it is saved
    std::string build, run;  // commands run there, in the folder
};
// .blit/sync.json's text; why: what is wrong with it.
bool sync_read(std::string_view json, SyncPlan* p, std::string* why);
// The ssh rsync is given (-e), and that runs the commands there: $BLIT_SSH (the tests'), else ssh.
std::string sync_ssh(const SyncPlan& p);
// The whole folder (root, here) to the machine.
std::string sync_all_command(const SyncPlan& p, const std::string& root);
// One file (rel: its path in the folder) to the machine, its folders made there.
std::string sync_file_command(const SyncPlan& p, const std::string& root, const std::string& rel);
// Whether a file of the folder is left out of syncing (an exclude pattern matches a part of its path).
bool sync_excluded(const SyncPlan& p, std::string_view rel);
// A command run there, in the folder (after the whole folder synced, when sync_first), its output's
// paths there written as the folder's here; its status kept.
std::string sync_remote_command(const SyncPlan& p, const std::string& root, const std::string& command, bool sync_first);

}  // namespace blit
