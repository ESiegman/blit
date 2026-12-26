#pragma once
// A Sphinx inventory read (objects.inv: appdocs.cpp fetches it and opens
// the page a name of Python, C or C++ is on).
#include <map>
#include <string>
#include <string_view>

namespace blit {

// What an inventory has: by the domain a name is of ("py", "c", "cpp"), its
// page's address (from the base).
struct SphinxNames {
    std::map<std::string, std::map<std::string, std::string, std::less<>>, std::less<>> domains;
    bool read = false;  // it has entries, of these domains or of others
    const std::string* find(std::string_view domain, std::string_view name) const;  // (null: none)
};

bool sphinx_inventory(std::string_view bytes);  // whether it starts as one does (a login page kept in its place does not)
// Its zlib part read ("name domain:role priority uri dispname" a line, $ in
// uri standing for the name). A function's parameters are not names of their own.
SphinxNames sphinx_read(const std::string& bytes);

}  // namespace blit
