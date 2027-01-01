#pragma once
// What a debug bundle must not carry, taken out of what goes in it
// (appbundle.cpp): keys and tokens by their shapes (secretscan.hpp), the
// values of what is named a secret (redact.hpp), those values again
// wherever else they are (a Wi-Fi password in secrets.h is in the program,
// in the log and in a variable too), private keys, and who and where the
// bundle is from: home folders, the user's and the machine's names. A
// program's bytes keep their length, so that its addresses and its debug
// information stay right. What was taken out is counted, never said.
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// What a text is, and so how it gives something named a secret its value.
enum class CleanAs : u8 {
    kLog,     // "password=x" and "token: x" anywhere in a line
    kSource,  // #define WIFI_PASS "x", char psk[] = "x", .password = "x", u8 aes_key[] = { 0x2b, ... }
    kConfig,  // KEY=x, key: x, "key": "x", and a source's ways
};
CleanAs clean_as(std::string_view path);  // (a project's file, by its name)

// The values a text gives to what is named a secret: those long enough (6
// bytes) to look for elsewhere, each as it is in a program (its escapes
// read, an array of numbers its bytes) and as it is written.
void secret_values(std::string_view text, CleanAs as, std::set<std::string>* out);
// Whether a project's file is looked through for them, by its name.
bool secret_values_in(std::string_view path);
// Whether a name says it holds a secret: redact.hpp's words, and a wireless
// network's and a cipher's (psk, aes_key).
bool secret_name(std::string_view name);

// Something in what was cleaned already that a person should look at: where
// (a byte of it) and what it seems to be, never the thing itself.
struct CleanLeft {
    size_t at = 0;
    const char* what = "";
};

class BundleCleaner {
public:
    std::set<std::string> values;   // secrets known (secret_values)
    std::vector<std::string> also;  // words the user wants left out too (debug.bundle_leave_out)
    std::string home;               // this user's home folder
    std::string root;               // the project's folder: put as "<project>"
    std::vector<std::string> users, machines;  // names, those that say nothing ("root", "localhost") passed over

    // A text (a log, a source, a page): secrets put as "[left out]", home
    // folders as "~", the names as "user" and "machine".
    std::string text(std::string_view s, CleanAs as);
    // One value of a variable, a register or a field called `name`.
    std::string value(std::string_view name, std::string_view s);
    // What stands for a value known to be one, counted.
    std::string gone();
    // A JSON text: each value by its key, all of an environment's ("env").
    // False: it is not JSON.
    bool json(std::string_view s, std::string* out);
    // A program's bytes, as many as they were: each secret and name in it
    // written over with 'x'. (Its debug information unpacked first:
    // elf_unpack_debug, elfunpack.hpp.)
    void bytes(std::string* b);
    // A cleaned text or program looked at once more, in a way of its own, for
    // what the above leave: a secret known, and a name or a folder written in
    // other capitals or as a part of a longer name ("BENCH_7", "casey2").
    // In order; a name of three letters or fewer is not looked for.
    std::vector<CleanLeft> left(std::string_view s) const;

    // What was taken out, by what it was ("a value named as a secret": 3).
    const std::map<std::string, u32>& left_out() const { return left_out_; }

private:
    void count(const std::string& what, u32 n = 1) { left_out_[what] += n; }
    void known(std::string* s, bool same_length);
    void places(std::string* s, bool same_length);
    void keys_blocks(std::string* s, bool same_length);
    std::map<std::string, u32> left_out_;
};

}  // namespace blit
