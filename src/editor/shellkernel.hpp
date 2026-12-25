#pragma once
// A shell that runs a note's cells one after another (kernel.hpp starts it
// and reads it): what is written to it, and what it says read back. Pure.
//
// The shell is an interactive one (bash, zsh, or whatever sh is) with no
// terminal, because an interactive shell lives on after a syntax error, an
// unset ${x:?} and Ctrl+C. What tells blit that a cell is done is the
// shell's own prompt, set to a mark no output has by chance, with the
// number of the run and the cell's exit status: the shell prints it however
// the cell ended. A cell is a line, "eval" with the cell quoted, so that a
// quote or a bracket left open is that cell's mistake alone.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "celltalk.hpp"
#include "common.hpp"

namespace blit {

class ShellTalk : public CellTalk {
public:
    // `token`: letters and digits, another for each shell started.
    explicit ShellTalk(std::string token) : token_(std::move(token)) {}

    // The words that start `shell` ("bash", "zsh", "sh"; "" the first there
    // is of bash and sh), for sh.
    static std::string command(std::string_view shell);

    // Each thing asked of it is a line. They may be written one after
    // another without waiting: it reads each once it has run the one before.
    std::string hello() override;
    std::string run(u64 cell, std::string_view code) override;
    std::string variables(u64 id) override;
    std::vector<Said> heard(std::string_view bytes) override;
    std::string ask() const override { return "{ __blit_n="; }
    std::string done() const override;
    const std::string& token() const override { return token_; }
    void recalled() override { last_ += 2 * kLater; }
    void later(std::vector<Later>* cells) const override;

protected:
    void again(const Noted& a, std::string_view code) override;

private:
    struct Asked {
        enum Kind : u8 { kHello, kBefore, kCell, kVars } kind = kHello;
        u64 id = 0;
        bool started = false;
    };
    std::string set_line(Asked a);  // (its number, set in the shell at the start of the line that runs it)

    std::string number_line(u64 n) const;
    std::string eval_line(std::string_view code) const;

    std::string token_, text_;  // (heard, and not yet said: a mark may be starting in it)
    std::map<u64, Asked> asked_;  // by its number
    u64 last_ = 0;                // the number last given
    bool bash3_ = false;  // a Mac's bash, 3.2, which leaves $? at 0 after code it cannot read
    std::string end_;     // (its: the end of what the cell has printed)
    std::map<std::string, std::string> before_;  // the variables it began with
};

// What a shell's `set` prints ("name=value", the value quoted as that shell
// quotes it, over several lines if it has them), read: each variable with
// its value as `set` wrote it.
std::map<std::string, std::string> shell_set_read(std::string_view text);

// One of those values as it is without its quotes ('it'\''s', $'a\nb',
// "x"), or a list's words between brackets as they stand; *words: how many
// a list has (-1: it is not one).
std::string shell_value_read(std::string_view quoted, int* words);

}  // namespace blit
