#pragma once
// A note's properties: what its front matter says of it, a key and a value
// a line ("status: reading", "rating: 4", "paper: [[Groups]]"), read by
// notemd.hpp. Each has a type: the one the note Properties.md at the top of
// its notes folder gives it ("- status: choice (to read, reading, done)"),
// else the one its value looks like. Here: the types read and written, a
// value held against its type, one typed in a few letters written out ("fri"
// a date), and a property put into a note's text or taken out, the rest of
// it left as it is. Pure functions: appnoteprops.cpp shows them as fields,
// notequery.hpp asks for notes by them.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "notemd.hpp"

namespace blit {

// The note that says the types, from the top of the notes folder.
inline constexpr const char* kNotePropsFile = "Properties.md";

struct NotePropType {
    enum Kind : u8 { kAny, kText, kNumber, kDate, kYesNo, kChoice, kLink };  // (kAny: none was given)
    Kind kind = kAny;
    bool many = false;                 // it may have several values
    std::vector<std::string> choices;  // kChoice's, in their order
    bool operator==(const NotePropType&) const = default;
};
// By the properties' names in small letters.
using NotePropTypes = std::map<std::string, NotePropType>;

// A line of Properties.md that says no type, and why.
struct NotePropMistake {
    u32 line = 0;
    std::string why;
};
// The types a Properties.md gives: its list's items, "- name: type".
NotePropTypes note_prop_types(std::string_view text, std::vector<NotePropMistake>* mistakes = nullptr);
// One as it is written there: "choice (to read, reading, done)", "links".
std::string note_prop_type_text(const NotePropType& t);
// The text of Properties.md with the type of a property changed, or added at
// its end ("" becomes a whole one, with a word on what it is for).
std::string note_prop_types_put(std::string_view text, std::string_view name, const NotePropType& t);

// A value as what it is: by the type asked for, or (kAny) by what it looks like.
struct NoteValue {
    NotePropType::Kind kind = NotePropType::kText;  // never kAny or kChoice; kText too for what is not of the type asked for
    std::string text;     // as written; a link's: the note it names, without its brackets
    double num = 0;       // a number; a date's days since 1970, its time of day a part of one; yes 1, no 0
};
NoteValue note_value(std::string_view written, NotePropType::Kind as = NotePropType::kAny);

// What is wrong with a property's values by its type ("" nothing): "“high”
// is no number".
std::string note_prop_wrong(const NoteProp& p, const NotePropType& t);

// What is typed for a value, as it is to be written: a date by a word or a
// step from today ("today", "fri", "+3d", "jan 20"), a yes or a no, a choice
// by its start. False, and why: it is no value of the type.
bool note_prop_typed(std::string_view typed, const NotePropType& t, std::string_view today, std::string* out, std::string* why);
// A day by such a word: "tomorrow", "fri" (the next there is), "+2w", "-1m",
// "jan 20", "2026-01-20"; "" for what is none.
std::string note_day_said(std::string_view typed, std::string_view today);
// The day so many months after one, on its last day where that month is short.
std::string note_months_after(std::string_view day, int months);

// Why a property cannot be called that ("" it can).
std::string note_prop_name_wrong(std::string_view name);

// The change to a note's text that gives a property these values (several,
// or `list`: written as a list; none: its name alone), in the line it has or
// in a new one at the end of the front matter, which is made if there is
// none. And the one that takes its lines out ({0, 0, ""}: it has none).
struct NotePropEdit {
    u32 from = 0, to = 0;
    std::string put;
    bool operator==(const NotePropEdit&) const = default;
};
NotePropEdit note_prop_put(std::string_view text, std::string_view name, const std::vector<std::string>& values, bool list = false);
NotePropEdit note_prop_drop(std::string_view text, std::string_view name);

}  // namespace blit
