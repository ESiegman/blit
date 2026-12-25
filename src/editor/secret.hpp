#pragma once
// Secrets kept by the system rather than in blit's own files: the login
// keychain on macOS (the `security` program), the Secret Service elsewhere
// (`secret-tool`, GNOME Keyring's or KWallet's), each under the service
// "blit" and a key of blit's ("ssh box Password:", or a plugin's own).
// Each call runs that program and waits for it (the system may ask the
// person first, the first time a program reads a keychain's item, or to
// unlock the keyring): a look-up belongs on a thread, and `stop` ends the
// program.
#include <stop_token>
#include <string>

namespace blit {

// The secret kept under `key`: false (and why, "" when there is just none)
// when there is none, or no store to ask.
bool secret_get(const std::string& key, std::string* out, std::string* why, std::stop_token stop = {});
// Kept under `key` (another in its place); false and why when it cannot be.
bool secret_set(const std::string& key, const std::string& value, std::string* why);
// Taken out (true when there was none too).
bool secret_delete(const std::string& key, std::string* why, std::stop_token stop = {});
// The program that keeps them here ("security", "secret-tool", the stand-in).
const char* secret_program();

}  // namespace blit
