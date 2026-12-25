#pragma once
// Lua's cells in a note: a Lua that runs them one after another, keeping
// what they set. Here it is blit's own Lua in a process of its own
// (blit --lua-cells), which has nothing of blit's in it (no `blit`): a cell
// that never ends holds nothing up. On another machine it is the lua there.
// The program is src/editor/cells/blit_lua_cells.lua. Pure, but for the main.
#include <string>
#include <string_view>

#include "celltalk.hpp"

namespace blit {

class LuaTalk : public FramedTalk {
public:
    using FramedTalk::FramedTalk;
    // The words that start it, for sh. `blit`: this program's path, whose
    // Lua it is ("": the machine's own). $LUA, where the project's
    // environment sets it, is the one run instead.
    std::string command(const std::string& blit) const;
    std::string variables(u64 id) override { return asked({Asked::kVars, id}, {}); }

protected:
    std::string body(u64 cell, std::string_view code) override;
    std::vector<std::pair<std::string, u64>> bodies(const std::vector<Later>& cells) const override;
};

// A cell's code with its own `local`s made globals, on the same lines and,
// but for one given no value, in the same columns: "local x = 1" in one
// cell is there in the next. Those inside a function, a loop or a block stay.
std::string lua_cell_code(std::string_view code);

// blit --lua-cells: the program on standard input, run by blit's Lua, which
// Ctrl+C stops as an error in the cell (luacells.cpp).
int lua_cells_main(const char* program);

}  // namespace blit
