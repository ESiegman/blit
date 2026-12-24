#pragma once
// A note's headings with properties of their own: the list right under a
// heading, if each line of it is a name and a value, as front matter has
// them for the whole note:
//
//     ## Method
//     - status: writing
//     - pages: 4
//
// Read, and one put in or taken out, the rest of the text left as it is.
// Pure functions: notequery.hpp lists them ("outline: [[Thesis]]"), and
// appnotetable.cpp edits them.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notemd.hpp"
#include "noteprops.hpp"

namespace blit {

struct NoteOutlineRow {
    NoteHeading heading;
    std::vector<NoteProp> props;  // (their lines and bytes are the note's)
    u32 under = 0;                // the line after the heading: where the first one goes
};
// (Not those in a list or a quote.)
std::vector<NoteOutlineRow> note_outline(std::string_view text);

// The heading `was` (its text, level and line as they were read) as it is
// now: the same one, the nearest to where it was; -1: it is not there.
i32 note_outline_find(const std::vector<NoteOutlineRow>& rows, const NoteHeading& was);

// Why a heading's property cannot be called that ("" it can).
std::string note_outline_name_wrong(std::string_view name);

// As note_prop_put and note_prop_drop, for a heading's.
NotePropEdit note_outline_put(std::string_view text, const NoteOutlineRow& row, std::string_view name, const std::vector<std::string>& values, bool list = false);
NotePropEdit note_outline_drop(std::string_view text, const NoteOutlineRow& row, std::string_view name);

}  // namespace blit
