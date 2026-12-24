#pragma once
// A Windows machine worked on over ssh, and the Linux distributions in its
// WSL: how blit's agent is started where the shell is cmd.exe or PowerShell
// (remote.cpp), how paths are written there, and what `wsl.exe --list` says.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// Whether `uname -s -m` (or the agent) says Windows: "Windows x86_64", or
// what Git for Windows's shell and its like say ("MINGW64_NT-10.0-22631 x86_64").
bool windows_system(std::string_view system);

// The command that starts the agent there, for cmd.exe and PowerShell both:
// remote.cpp's bootstrap written for PowerShell, which every Windows has.
// It says and takes the same lines, but for the copy's sum, a SHA-256. dir: the
// host's agent_dir ("": blit's folder in the user's local AppData).
std::string windows_bootstrap(const std::string& dir);

// Hosts that were found to be Windows, kept from one run to the next, so
// that they are asked in its words first. (Any thread.)
bool windows_host(const std::string& host);
void windows_host_note(const std::string& host, bool is);
std::vector<std::string> windows_hosts();

// A path as blit writes one there, "/C:/Users/me": from Windows's own
// "C:\Users\me", "C:/Users/me" or "\\server\share". Any other is left as it is.
std::string windows_path(std::string_view path);
// A line a program there printed, each whole path in it as blit writes it:
// "C:\\a\\b.cpp(12): error" is "/C:/a/b.cpp(12): error". *at, a place in the line, is moved along.
std::string windows_line(std::string_view line, size_t* at = nullptr);
// Whether a folder (a path there, with no host) is a Windows machine's.
bool windows_folder(std::string_view dir);
// And back, for a person or a program there to read: "C:\Users\me".
std::string windows_native(std::string_view path);

// A Linux distribution in WSL, as `wsl.exe --list --verbose` lists it.
struct WslDistro {
    std::string name, state;  // "Ubuntu", "Running"
    int version = 0;          // 1 or 2
    bool usual = false;       // the one wsl.exe runs when not told which
};
// (Its text in UTF-16, as it writes it, or in UTF-8. The words are the
// system's language's; the columns are not.) Docker's own are left out.
std::vector<WslDistro> wsl_list_parse(std::string_view said);
// Where a distribution has a folder of its Windows machine's ("/C:/Users/me"):
// "/mnt/c/Users/me", its drives where WSL puts them unless told otherwise; "" for no drive's.
std::string wsl_mounted(std::string_view path);
// What a program of Windows's said, as UTF-8: wsl.exe writes UTF-16.
std::string windows_text(std::string_view said);
// A line of what PowerShell writes of itself on its error stream, for another
// PowerShell to read ("#< CLIXML", then its progress as XML): no reason.
bool powershell_aside(std::string_view line);

}  // namespace blit
