#pragma once
// The tokens of the services blit's tools sign in to (GitHub's for gh,
// GitLab's for glab, Wokwi's for wokwi-cli), kept in the system's keychain
// (secret.hpp) under "token:NAME", and handed to the tool blit starts in
// its environment only: never on its command line, never written to a
// file, never shown. The keychain is read once a session for each (what
// it said kept in memory, none too), and only when blit's own environment
// does not have the variable already.
#include <span>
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
// environment does not set: to add to the program's environment.
std::vector<std::string> token_env(std::string_view command);
// Whether the program will have it: from blit's environment or the keychain.
bool token_available(const TokenKind& t);
// Kept in the keychain (and remembered for the session), or forgotten.
bool token_keep(const TokenKind& t, const std::string& value, std::string* why);
bool token_forget(const TokenKind& t, std::string* why);
// What is remembered of the keychain forgotten (the tests, after they
// change the stand-in's store).
void token_cache_clear();

}  // namespace blit
