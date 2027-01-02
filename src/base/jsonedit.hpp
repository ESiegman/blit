#pragma once
// JSON that somebody wrote by hand, changed in one place: a member set or
// taken out, an element added to a list, and every other character of the
// text left as it was (its spaces, its order, its comments, the keys blit
// does not know). json.hpp's Writer makes whole texts; a project's own files
// (.blit/run.json, .blit/sim.json) are changed with these. Comments (// and
// /* */) and a comma before a closing bracket are read past. Pure: text in,
// text out.
//
// A place is a byte offset into the text. An object or a list is named by
// where its bracket is, a member by its value's first byte.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "json.hpp"

namespace blit::json {

// The text as strict JSON has it, at the same places: each comment, a byte
// order mark and each comma before a closing bracket made spaces (the line
// ends stay, so an error's line is the file's).
std::string blanked(std::string_view text);

// A member of an object or an element of a list: where its key starts (its
// value, for an element), and its value's span.
struct Item {
    size_t key = 0, value = 0, end = 0;
    std::string name;  // (a member's key)
};
// Those of the object or list whose bracket is at `open`; *close: where its
// closing one is. False: it does not end, or is not JSON.
bool items_of(std::string_view text, size_t open, std::vector<Item>* out, size_t* close);

size_t root_at(std::string_view text);  // where the text's value starts (npos: there is none)
// Where the value of member `key` of the object at `open` starts (npos: none).
size_t member_at(std::string_view text, size_t open, std::string_view key);
// The element of the list at `open` that is an object whose `key` is the
// string `is` (npos: none; the first of several).
size_t element_at(std::string_view text, size_t open, std::string_view key, std::string_view is);

// The member `key` of the object at `open` set to `value` (JSON text: its
// lines after the first written at the member's depth), put in last if it is
// not there; taken out, with its comma. False: the text is not JSON there.
bool set_member(std::string& text, size_t open, std::string_view key, std::string_view value);
bool remove_member(std::string& text, size_t open, std::string_view key);
// The same for a list: `value` put in last, the element whose value is at
// `at` taken out.
bool add_element(std::string& text, size_t open, std::string_view value);
bool remove_element(std::string& text, size_t open, size_t at);

// What differs between two readings of the object at `open` (`was`: as it
// was understood, `now`: as it is to be) written there: members that are
// gone taken out, new and different ones set, an object in an object the
// same way. What both have alike, and what neither knows, stays as written.
bool change_object(std::string& text, size_t open, Value was, Value now);

// The spaces before a place on its line (*alone: nothing else is before it there).
std::string indent_at(std::string_view text, size_t at, bool* alone = nullptr);
// A value on one line, as people write one: { "a": [1, 2] }.
std::string one_line(Value v);

}  // namespace blit::json
