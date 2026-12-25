#pragma once
// Where a repository is cloned from and to, worked out from what was typed
// ("Git: Clone a repository…"): the address in it, the folder git would make
// for it, the address with no password in it, and the command.
#include <string>
#include <string_view>

namespace blit {

// The address in what was typed or pasted: spaces around it left out, and
// the "git clone" of a whole command copied from a page. "": none.
std::string clone_address(std::string_view typed);

// The folder a clone of it is made in, named as git names it ("blit" of
// "git@github.com:ESiegman/blit.git"). "": the address names none.
std::string clone_name(std::string_view address);

// The address as it is shown and logged: without the user's name and
// password or token a URL may have.
std::string clone_shown(std::string_view address);

// The command for sh, on the machine it is cloned to (`dir`: a path there).
std::string clone_command(std::string_view address, std::string_view dir);

}  // namespace blit
