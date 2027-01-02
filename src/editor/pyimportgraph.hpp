#pragma once
// A Python project's import graph (pydeps' picture, import-linter's
// contracts): which of its modules import which, put together at a depth
// of the dotted names ("pkg.sub"), its import cycles with what to cut in
// each (archcycles.hpp), and the contracts an .importlinter (or setup.cfg's or
// pyproject.toml's [tool.importlinter]) keeps: layers, each importing only
// those under it, and forbidden imports, but for the imports they ignore.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "archcycles.hpp"
#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

struct PyImport {
    std::string from, to;  // modules, dotted
    std::string path;      // the importing file (relative)
    u32 line = 0;
    std::string why;       // the line
};

struct PyContract {
    std::string name, type;  // "layers", "forbidden"
    std::vector<std::string> layers;              // highest first
    std::vector<std::string> containers;          // (layers: the packages the layers are in, each with its own; none: the layers' names are whole)
    std::vector<std::string> sources, forbidden;  // (forbidden)
    std::vector<std::pair<std::string, std::string>> ignored;  // ignore_imports: "a.b -> c.*" (*: one name of a module's, **: one or more)
};
// The contracts in an import-linter configuration (INI: .importlinter,
// setup.cfg; TOML: pyproject.toml's [[tool.importlinter.contracts]]).
std::vector<PyContract> py_contracts(std::string_view text, bool toml);

struct PyGraph {
    std::vector<std::string> modules;  // (at the depth)
    std::map<std::pair<std::string, std::string>, std::vector<PyImport>> edges;
    std::vector<ArchCycle> cycles;  // of the modules; an edge that breaks a contract is cut before one that does not
    std::vector<std::pair<std::string, PyImport>> broken;  // a contract's name, and the import that breaks it
    std::vector<std::pair<std::string, PyImport>> accepted;  // (the same, of those its ignore_imports names)
};
// `depth`: the dotted name's parts kept (0: whole).
PyGraph py_graph(const std::vector<PyImport>& imports, int depth, const std::vector<PyContract>& contracts);
// The graph in a diagram tab (each module's node: its imports, and where it
// first imports), its cycles and contracts as its tables.
DiagramPage py_graph_page(const PyGraph& g, const std::vector<PyContract>& contracts, int depth, const std::string& root);

}  // namespace blit
