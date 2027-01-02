// "Check the ABI against an earlier commit…" and "…against another
// build…": a library's, a program's or an image's ABI tab in the binary
// inspector (binabitab.cpp), and the one list of earlier builds
// (appbinearlier.cpp) for it; against a commit, the project is built first.
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "appbinary.hpp"
#include "bininspect.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

// The library a command is on: the inspector's in front, the file in
// front, the project's one, else one of them chosen; with none, the program
// the project builds, or a file.
void BinaryFeature::abi_file(const std::string& prompt, std::function<void(const std::string&)> go) {
    std::string here;
    if (front_view(&here) && !here.empty()) return go(here);
    if (here = docs_.front_path(); reads(here)) return go(here);
    const std::string root = workspace_.build_root();
    constexpr const char* kAway = "A library on another machine is not read here: copy it to this one first";
    if (is_remote(root)) return status_.notify(kAway, 1);
    std::vector<std::string> found = files_under(root, {".so"}, 6, 200);
    if (found.size() == 1) return go(found.front());
    if (!found.empty()) {
        std::vector<std::string> rows;
        for (const std::string& f : found) rows.push_back(f.substr(root.size() + 1));
        return status_.choose(prompt, std::move(rows), [found, go](int i) {
            if (i >= 0) go(found[static_cast<size_t>(i)]);
        });
    }
    if (const std::string program = program_here(); !program.empty()) return go(program);
    status_.ask_file(prompt + " (an ELF program, library or object)", root + "/", [root, go](const std::string& typed) -> std::string {
        if (is_remote(typed)) return kAway;
        if (!typed.empty()) go(typed_path(root, typed));
        return {};
    });
}

void BinaryFeature::abi_ask(bool commit) {
    abi_file("Check the ABI of", [this, commit](const std::string& file) {
        const auto start = [this, file] {
            open(file, [this, file](BinView& v) {
                if (!v.tab("ABI")) return status_.notify(std::string(path_base(file)) + ": the ABI checkers read ELF programs, libraries and objects", 1);
                v.show("ABI"), v.key({'c', false, 0, 0});
            });
        };
        // (Against a commit it is the project as it is now that is checked: built first.)
        if (commit && file.starts_with(workspace_.build_root() + "/")) build_.build_first("the ABI check", start);
        else start();
    });
}

}  // namespace blit
