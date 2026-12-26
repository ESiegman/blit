#pragma once
// Secrets kept by the system rather than in blit's own files: the login
// keychain on macOS (the `security` program), the Secret Service elsewhere
// (`secret-tool`, GNOME Keyring's or KWallet's), each under the service
// "blit" and a key of blit's ("ssh box Password:", or a plugin's own).
// Each call runs that program and waits for it (the system may ask the
// person first, the first time a program reads a keychain's item, or to
// unlock the keyring): a call belongs on a thread, and `stop` ends the
// program. The main thread uses the ones that end in _soon. The changes of
// one secret are made in the order they were asked for, and a look-up waits
// for those asked for before it.
#include <stop_token>
#include <string>

namespace blit {

// The secret kept under `key`: false, and why: "" when there is just none,
// else what kept it from being read (locked, turned down, no store to ask),
// which another try may not find so.
bool secret_get(const std::string& key, std::string* out, std::string* why, std::stop_token stop = {});
// The same for the main thread, which waits no longer than this in all: the
// look-up goes on after that, and the next ask for the key has its answer.
inline constexpr int kSecretSoonMs = 3000;
bool secret_get_soon(const std::string& key, std::string* out, std::string* why);
// Whether such a look-up is still going on.
bool secret_looking(const std::string& key);
// Kept under `key` (another in its place); false and why when it cannot be.
bool secret_set(const std::string& key, const std::string& value, std::string* why, std::stop_token stop = {});
// Taken out (true when there was none too).
bool secret_delete(const std::string& key, std::string* why, std::stop_token stop = {});
// The same two for the main thread, which waits kSecretSoonMs at most: the
// change goes on after that, and asked for again it is the same one.
bool secret_set_soon(const std::string& key, const std::string& value, std::string* why);
bool secret_delete_soon(const std::string& key, std::string* why);
// Whether a change of it is still going on.
bool secret_changing(const std::string& key);
// The program that keeps them here ("security", "secret-tool", the stand-in).
const char* secret_program();

}  // namespace blit
