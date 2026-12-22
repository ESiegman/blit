#pragma once
// A Rust project as Cargo has it: what its Cargo.toml says (its package, a
// workspace's members, the programs it makes), where Cargo builds
// (target/), and the Build tab's tasks for it, each program a run that F5
// debugs. Its tests are cargotests.hpp's. Reading here, no Cargo run.
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "fsio.hpp"

namespace blit {

struct CargoManifest {
    std::string package;      // [package] name ("" for a workspace with none of its own)
    std::string default_run;  // its default-run
    bool workspace = false;   // it has a [workspace]
    bool autobins = true;     // programs found by their files too (autobins)
    std::vector<std::string> members, exclude;  // the workspace's (folders, or globs of them)
    struct Bin {
        std::string name, path;  // a [[bin]]'s
    };
    std::vector<Bin> bins;
};
CargoManifest parse_cargo_manifest(std::string_view text);

// A TOML file's string at section.key ("build", "target-dir"), for the few
// settings of Cargo's that are read; "" when it is not there.
std::string toml_string(std::string_view text, std::string_view section, std::string_view key);

struct CargoProgram {
    std::string package, name;
    bool chosen = false;  // the package's default-run
};
// The programs a package in `dir` makes: its [[bin]]s, src/main.rs (the
// package's name), src/bin/NAME.rs and src/bin/NAME/main.rs.
std::vector<CargoProgram> cargo_programs(const std::string& dir, const CargoManifest& m);
// The folder Cargo builds in for the project at root: CARGO_TARGET_DIR's,
// .cargo/config.toml's target-dir, else target/ in the workspace the
// package is a member of, else its own target/.
std::string cargo_target_dir(const std::string& root);

// The Build tab's tasks, added to `out` if root has a Cargo.toml (true).
bool find_cargo(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);

}  // namespace blit
