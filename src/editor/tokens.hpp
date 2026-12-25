#pragma once
// The tokens of the services blit's tools sign in to (GitHub's for gh,
// GitLab's for glab, Wokwi's for wokwi-cli), kept in the system's keychain
// (secret.hpp) under "token:NAME", and handed to the tool blit starts in
// its environment only: never on its command line, never written to a
// file, never shown. A Gitea's or a Forgejo's is blit's own to send
// (appgitea.cpp): one for each server, under "token:gitea:ADDRESS", and
// sent to that address only. The keychain is read once a session for each (what
// it said kept in memory, none too; where it could not be read, locked say,
// it is asked again a few minutes later), and only when blit's own
// environment does not have the variable already.
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct TokenKind {
    const char* id;        // "github"
    const char* name;      // "GitHub (gh: pull requests, issues, CI)"
    const char* env;       // the variable the tool reads: "GH_TOKEN"
    const char* program;   // the tool: "gh"
    const char* stand_in;  // the variable a test names a stand-in for it with: "BLIT_GH"
};

// Every one blit knows.
std::span<const TokenKind> token_kinds();
const TokenKind* token_by_id(std::string_view id);
// The keychain's key for it: "token:github".
std::string token_key(const TokenKind& t);
// Each token a command needs: a program of the table's named in it as a
// word ("gh pr list", "cd x && wokwi-cli --timeout 0 ."), or its stand-in
// (the program's whole path, as $BLIT_GH names it).
std::vector<const TokenKind*> tokens_named_in(std::string_view command);
// "GH_TOKEN=..." for each of those the keychain keeps and blit's own
// environment does not set: to add to the program's environment. The
// keychain may wait for the person: with no `stop` (the main thread) it is
// waited for a few seconds only (secret_get_soon); a worker gives its own,
// and waits as long as it takes. *why: what to tell the person of one the
// keychain has not given, left alone where there is just none.
std::vector<std::string> token_env(std::string_view command, std::string* why = nullptr, const std::stop_token* stop = nullptr);
// Whether the program will have it: from blit's environment or the keychain
// (why, as above, "" for none kept; for the main thread).
bool token_available(const TokenKind& t, std::string* why = nullptr);
// Kept in the keychain (and remembered for the session), or forgotten.
bool token_keep(const TokenKind& t, const std::string& value, std::string* why);
bool token_forget(const TokenKind& t, std::string* why);
// A server's own token, by the server's address ("https://codeberg.org",
// gitea_address's form): "" when none is kept. (May wait for the keychain:
// for a worker.) Kept and forgotten as the others are.
std::string server_token(const std::string& address, const std::stop_token& stop = {});
bool server_token_keep(const std::string& address, const std::string& value, std::string* why);
bool server_token_forget(const std::string& address, std::string* why);
// What is remembered of the keychain forgotten (the tests, after they
// change the stand-in's store).
void token_cache_clear();
// How long one that could not be read is not asked for again (the tests).
void token_ask_again_after(int ms);

}  // namespace blit
