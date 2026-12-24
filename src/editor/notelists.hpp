#pragma once
// A note's lists by the keys: the item the cursor is in put under the one
// before it or out of the one it is in, moved past its neighbours, and a
// new one started after it, each with what is under it; numbers counted
// again. Pure: the text and the cursor in, the changes out. (A table's keys:
// markdown_table_go, tableedit.hpp.)
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "textchange.hpp"

namespace blit {

enum class NoteListKey : u8 {
    kIn,     // under the item before it
    kOut,    // out of the item it is under
    kUp,     // before the item before it
    kDown,   // after the item after it
    kEnter,  // a new item from the cursor on; from one with nothing in it, the list ended
};
struct NoteListResult {
    bool found = false;  // the cursor is in a list's item (for kEnter: in what its first line says)
    std::string why;     // it cannot be done, and why
    std::vector<TextChange> changes;
    u64 cursor = 0;      // where the cursor goes, in the text once changed
};
// (tabs: a level is indented by a tab, not by the columns it takes.)
NoteListResult note_list_key(std::string_view text, u64 cursor, NoteListKey key, bool tabs = false);

}  // namespace blit
