#pragma once
// A JavaScript or TypeScript project's folders: where its package.json is,
// the programs its packages bring (node_modules/.bin), and which package
// manager put them there, by its lock file. Files here only.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// The nearest folder at or above `dir` with a package.json, else "".
std::string js_package_dir(const std::string& dir);
// The topmost folder of the project `dir` is in: a workspace's own, above
// its packages. The one with .git, a lock file or the last package.json on
// the way up, else `dir`.
std::string js_top(const std::string& dir);
// The node_modules/.bin folders at and above `dir`, up to js_top's, the
// nearest first, ":" between them: "" if there are none. Those of a folder
// that is not trusted are left out (trust.hpp): programs from there would
// run by themselves.
std::string js_bin_path(const std::string& dir);
// Where a package's program is for a project: in the nearest
// node_modules/.bin that has it, else "" (trusted or not).
std::string js_program(const std::string& dir, std::string_view name);
// A package's own folder for a project: the nearest node_modules that has
// it, else "".
std::string js_package(const std::string& dir, std::string_view name);
// What installs a project's packages: "npm install", or pnpm's, yarn's or
// bun's where the project has that one's lock file.
std::string js_install_command(const std::string& dir);
// Whether a file is one Node runs or compiles to it, by its ending: .js,
// .mjs, .cjs, .jsx, .ts, .mts, .cts, .tsx (not a .d.ts, which has no code).
bool js_file(std::string_view path);

// A package.json, as far as blit needs it.
struct PackageJson {
    std::string name;
    std::vector<std::string> packages;    // what it depends on, for development too
    std::vector<std::string> keys;        // its own top-level keys ("jest": Jest's settings)
    std::vector<std::string> workspaces;  // its packages' folders, "packages/*"
    bool has(std::string_view package) const;
};
bool parse_package_json(std::string_view text, PackageJson* out);

}  // namespace blit
