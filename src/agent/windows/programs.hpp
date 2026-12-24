#pragma once
// What the Windows agent does with programs beyond pty.hpp's functions
// (programs.cpp has both).
#include <string>
#include <vector>

namespace blit::win {

// A program started apart from this one, with no input or output, to
// outlive it and the connection. (sshd there ends all that a connection
// started once it has gone, whatever it started in turn: such a one is
// started by the system instead.) False with why where it cannot be.
bool start_apart(const std::vector<std::string>& argv, const std::vector<std::string>* base, std::string* err);
// A second name for a program beside it, for it to be run by: NAME.exe,
// which is `out`'s.
bool second_name(const std::string& program, const std::string& name);
// The environment Visual Studio's own command prompt has, looked for in the
// background, so that it is there when the first build asks for it.
void look_for_visual_studio();

// (machine.cpp)
std::string home_folder();  // the person's: "/C:/Users/me"
// The folder of the agent's sockets, made if need be: this user's, which
// only they and the system can enter ("" where it cannot be so). `named`:
// that one, rather than blit's own.
std::string private_folder(const std::string& named);
bool peer_is_mine(int fd);  // whether what connected to such a socket is this user's
std::string parent_name();  // of the program that started this one

}  // namespace blit::win
