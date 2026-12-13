#pragma once
// A Python module renamed (or moved): the imports of it in another module's
// text, changed to name it as it is now. Reading only: what the edits are.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// An edit of a line's bytes (lines and columns from 0).
struct PyImportEdit {
    u32 line = 0, col = 0, len = 0;
    std::string text;
};

// The dotted module name of a .py file (or a package's folder) under `root`
// ("a/b/c.py": "a.b.c"; a src/ layout's "src/" left off; "a/__init__.py":
// "a"). "" when it is not under root or is no module's name.
std::string python_module_name(const std::string& root, const std::string& path);

// The edits to `text` (the module `self`'s, dotted: "" if not known) for
// module `from` now being `to`: `import from[.x]` and `from from[.x] import`,
// `from parent import leaf` where they share a parent, `from .leaf import`
// in the same package, and `from.x` used in the code of a module that
// imports it whole. Strings and comments are left alone.
std::vector<PyImportEdit> python_import_edits(std::string_view text, const std::string& self, const std::string& from, const std::string& to);

}  // namespace blit
