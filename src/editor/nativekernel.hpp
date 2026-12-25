#pragma once
// C and C++ cells in a note, run as Python's are: each once, in a program
// that keeps what those before it made. No compiler's own interpreter is
// needed, only a compiler ($CXX or $CC, else the first there is of c++, g++
// and clang++; cc, gcc and clang), here or on another machine.
//
// A cell is made a whole source file (cell_split says what is in it): the
// earlier cells' types, and their functions and variables as something
// defined elsewhere; then its own; then a function with its statements,
// which src/editor/cells/blit_cellhost.c compiles as a library, loads and
// calls. A name defined again is another from there on, and what was made
// with the one before keeps that:
//   C++  each cell is in a namespace inside that of the cell before it, so
//        the nearest is found; variables and functions are `inline`, which
//        makes the one first loaded everybody's;
//   C    each cell's names have its number in the library; an earlier
//        item that a new one takes the place of is left out, and so is what
//        was made with a type that is another now.
// Pure: text in, text out.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "celltalk.hpp"
#include "cellsplit.hpp"

namespace blit {

class NativeTalk : public FramedTalk {
public:
    NativeTalk(std::string token, bool cpp) : FramedTalk(std::move(token)), cpp_(cpp) {}
    // The words that start it, for sh, in the folder the cells work in.
    std::string command() const;
    std::string variables(u64 id) override;

    std::string source(u64 cell, std::string_view code);  // (the file it is made: run's; for the tests)

protected:
    // (A cell is made for what the cells before it have left: asked for
    // only once the one before is done.)
    std::string body(u64 cell, std::string_view code) override { return source(cell, code); }
    std::vector<std::pair<std::string, u64>> bodies(const std::vector<Later>& cells) const override;
    u64 more() const override { return layer_; }
    void sent_before(u64 cell, std::string_view code, u64 more) override;
    void ended(Said* s) override;
    std::string warned(u64 cell, std::string text) override;

private:
    struct Piece {
        u64 cell = 0, layer = 0;
        CellItem item;
        std::string text;    // as every later cell has it
        std::string source;  // the code it is of
    };
    std::string look_source() const;
    static std::string plain(u64 cell, std::string_view said);
    static std::string closed(const std::vector<Piece>& all, u64 own, const std::string& before, const std::string& does);
    static std::string layered(const std::vector<Piece>& all, u64 own);
    std::string cpp_source(u64 cell, std::string_view code, const std::vector<CellItem>& items);
    std::string c_source(u64 cell, std::string_view code, const std::vector<CellItem>& items);

    bool cpp_ = false;
    std::vector<Piece> kept_, next_;  // what the cells so far have left; and with the one that runs
    std::map<std::string, std::string> stale_, next_stale_;  // C's names left out, and the type each was made with
    bool running_ = false;  // (next_ is what one that has not ended leaves, if it ends well)
    u64 layer_ = 0;  // (the last cell's own number here, which no other run of it has)
};

}  // namespace blit
