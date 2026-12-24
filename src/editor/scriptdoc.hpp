#pragma once
// The address of a document a script provides (blit.doc.provide):
// lua://NAME/REST, NAME the provider's and REST its own to read, as text: a
// table's name, a page's path, a search. No Lua here.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct ScriptAddress {
    std::string name, rest;
    std::string text() const { return "lua://" + name + "/" + rest; }  // (the one way it is written: "lua://a" is "lua://a/")
    // What its tab is called: the end of REST, or NAME.
    std::string title() const;
};

// Whether that is meant as one (it starts with lua://).
bool script_address(std::string_view text);
// Whether a provider may be called that: letters, digits, - _ and .
bool script_address_name(std::string_view name);
// One read; false: `why` it is none.
bool script_address_read(std::string_view text, ScriptAddress* out, std::string* why);

}  // namespace blit
