#pragma once
// A Sphinx inventory read (objects.inv: appdocs.cpp fetches it and opens
// the page a Python name is on).
#include <map>
#include <string>
#include <string_view>

namespace blit {

// An inventory's entries, name to its page's address (from the base): its
// zlib part read ("name domain:role priority uri dispname" a line, $ in uri
// standing for the name).
// Only Python's (py:) entries.
bool sphinx_inventory(std::string_view bytes);  // whether it starts as one does (a login page kept in its place does not)
std::map<std::string, std::string> sphinx_read(const std::string& bytes);

}  // namespace blit
