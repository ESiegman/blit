#pragma once
// What posix.cpp and programs.cpp, the two sides of the Windows agent that
// call Windows itself, share. (Neither is compiled with posix.hpp ahead.)
#include <winsock2.h>
#include <windows.h>

#include <string>
#include <string_view>
#include <vector>

namespace blit::win {

std::wstring wide(std::string_view s);  // from UTF-8
std::string narrow(std::wstring_view s);

// A path as Windows is given it, from any of the ways one is written here
// (posix.hpp): "/C:/x/y", "C:/x/y", "C:\x\y", "/c/x/y" and Git for
// Windows's "/tmp/x", "/usr/bin/x". "/", the folder of the drives, is "".
std::wstring native_path(std::string_view path);
// And as blit writes it: "C:\x\y" is "/C:/x/y".
std::string posix_path(std::wstring_view path);
// A word for a program of Windows's: each "/C:/" in it as "C:/" ("-I/C:/x",
// "--dir=/C:/x"; not a URL's, "file:///C:/x").
std::string native_word(std::string_view word);
// The same for a script of sh's ("sh -c" and what blit writes after it): and
// no login shell in it, and "/c/x" in the PATH it exports.
std::string native_script(std::string_view script);

// Where Git for Windows is ("C:\Program Files\Git"; "" for nowhere): its sh
// runs what blit writes for sh, and /usr and the like are its folders.
const std::wstring& git_folder();

int error_number(DWORD error);  // errno's name for GetLastError's, and WSAGetLastError's

// A program's pipe ends as one descriptor (posix.hpp): what is read from
// `from` is read there, and what is written there goes to `to` (either may
// be null). Both are its own from then on. ended, once `from` has ended or
// the descriptor was closed.
int adopt_pipes(HANDLE from, HANDLE to);
// The thread that reads such a descriptor's `from`, for it to be told that
// no more will come (a program that has ended, whose pipe something it
// started still holds): what is in the pipe is read, then it ends.
void no_more_comes(int fd);

// blit's own variables for a new program: this process's as "NAME=value".
std::vector<std::string> own_environment();

DWORD peer_of(int fd);  // the process at the other end of a local socket (0: not said)

void program_ended();  // (a program started here has: SIGCHLD's handler)

}  // namespace blit::win
