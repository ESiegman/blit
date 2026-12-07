#pragma once

namespace blit {

// Started from the Finder or the Dock, blit has launchd's PATH
// (/usr/bin:/bin:/usr/sbin:/sbin), which has none of Homebrew's programs,
// nor clangd, pyright, cmake or uv; started from a Linux desktop's launcher
// (no terminal of its own), the desktop session's, without what the
// account's shell files add (~/.cargo/bin, nvm's node, ~/.local/bin, a
// GOPATH). It takes the environment a login shell has instead: its PATH,
// and the variables it sets that blit's has not got (the session's own
// stay as they are); the one kept from the last time at once, and the shell
// asked again in a process of its own for the next time (only the first
// time is waited for, up to three seconds). Started from a terminal, blit
// keeps the terminal's. BLIT_LOGIN_ENV=1 asks the shell whatever started
// it, 0 never. Call before any thread starts.
void adopt_login_path();

}  // namespace blit
