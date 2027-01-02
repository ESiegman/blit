#pragma once
// A file's past as one list by time: the states of its undo tree
// (editor.hpp), the versions its local history kept (history.hpp) and its
// recovered text that was discarded (discarded.hpp). The three stay where
// they are; this is the list made from them, what each row says, and how
// far each text is from the one now (apphistory.cpp shows it).
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "discarded.hpp"
#include "editor.hpp"
#include "history.hpp"

namespace blit {

struct PastText {
    enum Kind : u8 { kUndo, kSaved, kTyped, kDiscarded };
    Kind kind = kUndo;
    i64 when_ms = 0;   // (milliseconds since 1970)
    u64 hash = 0;      // the text's, as the local history has it (0: not known)
    u64 state = 0;     // an undo state: its number,
    u32 step = 0;      // its steps from the first (0: the first, whose time is not known),
    bool now = false;  // and whether the text is in it now
    std::string file;  // a version's file; a discarded text's name in its folder
    // Lines the text now has and this one has not, and the other way, once
    // they were counted (`counted`: against the text as it is now; else what
    // they were before). kUnread: it cannot be read.
    static constexpr i64 kNotYet = -1, kUnread = -2;
    i64 added = kNotYet, removed = kNotYet;
    bool counted = false;
};

// Which text a row is of, whenever the list is made.
std::string past_key(const PastText& t);

// The list, the newest first. A state whose text a version has (by
// `hashes`, a state's by its number) has no row of its own: the version is
// it. A text that has not been changed has no states to go to.
std::vector<PastText> past_list(std::span<const Editor::UndoState> states, const std::unordered_map<u64, u64>& hashes, std::span<const HistoryEntry> versions, std::span<const DiscardedText> discarded);
// The states' hashes, from the one the text is in back: until `most` bytes
// of text have been read for them (a state left out has a row of its own).
std::unordered_map<u64, u64> past_hashes(const Editor::UndoTexts& texts, u64 most);
// How many lines went in and out from one text to another (line_hashes of each).
void past_count(PastText* t, std::span<const u64> was, std::span<const u64> now);

// What a row says: what the text is of ("saved", "undo step 3, now"), when
// to the second ("" for the first state), and what has gone in and out since
// ("+3 −1", "as now"; "" until it is counted).
std::string past_what(const PastText& t);
std::string past_clock(const PastText& t);
std::string past_change(const PastText& t);

}  // namespace blit
