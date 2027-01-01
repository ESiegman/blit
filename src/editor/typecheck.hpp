#pragma once
// Python's type checkers ("Check the project's types", apppyenv.cpp): ty,
// mypy, pyright and basedpyright, a row of data each. Another is a row more.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// A script for sh, run in the project's folder with its Python's path as $1:
// a line for each checker to use, its program ("": the project is set up for it,
// and it is not installed), and whether its settings name the files to check.
// Each one the project is set up for (its own file, or its table in
// pyproject.toml), else the first installed: beside that Python, else on the
// PATH. Nothing: none is.
std::string typecheck_find();
struct TypecheckFound {
    std::string name, program;
    bool own_files = false;
};
std::vector<TypecheckFound> typecheck_found(std::string_view said);

// Its command over the whole project, a problem a line.
std::string typecheck_command(const TypecheckFound& found, const std::string& python);
// Of several, one after another in one run, each whatever the one before it
// said: it ends well if all of them did.
std::string typecheck_commands(const std::vector<TypecheckFound>& found, const std::string& python);

}  // namespace blit
