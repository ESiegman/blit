#pragma once
// How blit talks to a program that runs a note's cells and is no Python
// (kernel.hpp starts it and reads it): what is written to it, and what it
// says read back. A shell (shellkernel.hpp), a C or C++ compiler's
// (nativekernel.hpp), Lua (luakernel.hpp): each writes its own; what they
// share is here. Pure: bytes in, what was said out.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

class CellTalk {
public:
    struct Said {
        enum Kind : u8 { kReady, kStart, kText, kDone, kVariables } kind = kText;
        u64 cell = 0;       // (as run() and variables() were given it)
        int status = 0;     // kDone: 0, or how the cell ended (a shell's: 128 and a signal's number)
        i64 pid = -1;       // kReady: its process
        std::string text;   // kReady: "bash 5.2.21(1)-release"; kText: what the cell printed; kVariables: them, as CSV (name, type, shape, value)
        size_t count = 0;   // kVariables: how many
        std::string error = {};  // kDone: what is said of it ("": its status)
    };
    virtual ~CellTalk() = default;

    // What is written to it first, a cell (its text), and what asks for its
    // variables, each to be read once it has done the one before.
    virtual std::string hello() = 0;
    virtual std::string run(u64 cell, std::string_view code) = 0;
    virtual std::string variables(u64 id) = 0;
    // What it has printed, as it comes (cut anywhere). A character cut in
    // two waits for the rest of it.
    virtual std::vector<Said> heard(std::string_view bytes) = 0;
    // What a line that asks something of it starts with, and what it
    // writes when that is done.
    virtual std::string ask() const = 0;
    virtual std::string done() const = 0;
    virtual const std::string& token() const = 0;
    virtual bool greets() const { return false; }  // (it says so once by itself, when it is ready)

    // What was last asked of it, as a note ("N KIND ID MORE;" each), kept
    // with it (kernelkeep.hpp): another CellTalk of the same token that is
    // given the notes (recall, a cell's with its code), and then what the
    // program said, in the order they were, reads it as this one would
    // have. recalled(): that is all of it, and what is asked from here on
    // has other numbers.
    std::string note() { return std::exchange(note_, {}); }
    void recall(std::string_view note, std::string_view code = {});
    virtual void recalled() = 0;
    // Cells for later, each to be run once the one before has ended well:
    // what the program is given if nobody is there to run them.
    struct Later {
        u64 cell = 0;
        std::string code;
        std::string bytes, note;  // (made)
    };
    virtual void later(std::vector<Later>* cells) const = 0;

protected:
    struct Noted {
        u64 n = 0, kind = 0, id = 0, more = 0;
    };
    static std::string note_of(const Noted& a);
    void noted(const Noted& a) { note_ += note_of(a); }
    virtual void again(const Noted& a, std::string_view code) = 0;
    static constexpr u64 kLater = 1'000'000;  // (more than one blit asks: numbers of its own for what is asked once it has gone)

private:
    std::string note_;  // (of what was asked since it was last taken)
};

inline constexpr char kCellMark = '\x1e';  // (a record separator: a mark's first and last byte)

// How much of a text can be said now: all but its end, where that may be
// the start of `mark`, or a character cut in two.
size_t cell_text_ready(std::string_view text, std::string_view mark);
// A CSV's field, quoted; a value in one short line.
std::string cell_csv(std::string_view s);
std::string cell_line(std::string_view s);

// A program that reads what is asked as "TOKEN run N BYTES", then so many
// bytes, and marks what it says as src/editor/cells/blit_cellhost.c has it.
class FramedTalk : public CellTalk {
public:
    explicit FramedTalk(std::string token);
    std::string hello() override;  // (nothing: it says what it is by itself)
    std::string run(u64 cell, std::string_view code) override;
    std::string ask() const override;
    std::string done() const override;
    const std::string& token() const override { return token_; }
    bool greets() const override { return true; }
    std::vector<Said> heard(std::string_view bytes) override;
    void recalled() override { last_ += 2 * kLater; }
    void later(std::vector<Later>* cells) const override;

protected:
    struct Asked {
        enum Kind : u8 { kHello, kCell, kVars } kind = kHello;
        u64 id = 0;
        bool started = false;
    };
    std::string asked(Asked a, std::string_view body);
    // What a cell is sent as; those for later, one after another; and
    // what of it a note has to have (MORE) for another to know the same.
    virtual std::string body(u64 cell, std::string_view code) = 0;
    virtual std::vector<std::pair<std::string, u64>> bodies(const std::vector<Later>& cells) const = 0;
    virtual u64 more() const { return 0; }
    virtual void sent_before(u64 /*cell*/, std::string_view /*code*/, u64 /*more*/) {}
    void again(const Noted& a, std::string_view code) override;
    // It is ready, a cell has ended or the variables have come: what there is to change
    // in how that is said. And in what a cell was warned of.
    virtual void ended(Said*) {}
    virtual std::string warned(u64 /*cell*/, std::string text) { return text; }

    std::string token_;

private:
    std::string line(u64 n, const Asked& a, std::string_view body) const;
    std::string text_;            // (heard, and not yet said)
    std::string error_;           // an error's text, so far
    bool in_error_ = false;
    std::map<u64, Asked> asked_;  // by its number
    u64 last_ = 1;
};

// "Cell In[7]:3:5: error" (a compiler's, Lua's without the column) as every
// other kernel's errors name a place: "Cell In[7], line 3, column 5: error".
std::string cell_places(std::string_view text);

}  // namespace blit
