#pragma once
// The devicetrees of a folder, and one read: a Zephyr build's (its board,
// its shields and its overlays, as build_info.yml lists them), a board's
// sources in a Linux or U-Boot tree, or a compiled one. Each way a project
// says its trees is a row of dt_finders() in dtfind.cpp. A tree is made
// anew from its sources, over the C preprocessor, so that what an overlay
// changes shows as it is saved, before a build. Reads files and runs the
// preprocessor: for a worker.
#include <stop_token>
#include <string>
#include <vector>

#include "devicetree.hpp"

namespace blit {

struct DtSource {
    std::string name{};                 // "nrf52840dk/nrf52840, build", "imx8mm-evk.dts"
    std::string kind{};                 // "Zephyr build", "source", "compiled tree"
    std::vector<std::string> files{};   // the board's, then what is laid over it
    std::vector<std::string> includes{};
    std::vector<std::string> flags{};   // for the preprocessor
    std::string preprocessor{};         // the project's own ("": the machine's cc)
    std::string made{};                 // the build's own preprocessed tree, for where that cannot be done here
    std::string system{};               // the folder of the system's own files (Zephyr's), which are not the user's
    std::string app_overlay{};          // where the application's own overlay is, or would be (a Zephyr build's; "": not known)
    std::vector<std::string> notes{};   // what is to be said of it
    bool overlay = false;             // its file is an overlay, with no board yet
    bool blob = false;
};
struct DtAsk {
    std::string root;   // the folder worked in ("": none)
    std::string front;  // the file in front
};
// The trees there may be, the likeliest first; an overlay in front is laid
// over a build's when that has it not yet. `why`: what to say where there are none.
std::vector<DtSource> dt_sources(const DtAsk& ask, std::stop_token stop, std::string* why);
// The boards an overlay may be for: the .dts files in its folder and the
// folder worked in, the one most like it by name first.
std::vector<std::string> dt_boards_for(const std::string& overlay, const std::string& root);
// The overlays that could be laid over a tree.
std::vector<std::string> dt_overlays_near(const DtSource& s, const std::string& root);
// A board's own source, as a tree.
DtSource dt_source_of(const std::string& file);

struct DtLoaded {
    DtTree tree;                     // (its problems: the preprocessor's own, where it had any)
    DtTree board;                    // the board's own, before anything is laid over it (empty: nothing is)
    bool ok = false;
    std::string why;                 // (not ok)
    std::string missing;             // a program that is not here (a C compiler)
    std::vector<std::string> notes;
};
DtLoaded dt_load(const DtSource& s, std::stop_token stop);
// The preprocessor's command for a tree's files, and what it says went wrong.
std::vector<std::string> dt_preprocess(const DtSource& s, const std::string& cc);
struct DtSaid {
    std::string file, message;
    u32 line = 0;
};
std::vector<DtSaid> dt_preprocess_said(std::string_view err);

}  // namespace blit
