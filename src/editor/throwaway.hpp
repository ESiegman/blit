#pragma once
// A throwaway container (appthrowaway.cpp): one made from an image to try a
// problem in, with a copy of the folder open, gone with everything in it
// when it is closed or blit ends, however blit ends.
//
// What sees to that is a script apart from blit (throwaway_script): the
// container's one program reads the input blit holds open, and ends when that
// closes, which the system does even for a blit that was killed; the engine
// then takes the container and its volumes away (--rm), and the script the
// image, where it was fetched for this. Nothing of the folder is mounted, so
// what runs in the container changes nothing here. blit keeps no session, no
// recent entry, no history and no runs of paths in one (throwaway_path, hops.hpp).
#include <string>
#include <string_view>
#include <vector>

#include "hops.hpp"

namespace blit {

std::string throwaway_folder();  // the copy, in it: /work (or $BLIT_THROWAWAY_FOLDER: the tests' containers have this machine's files)

// The engine's program as a word of sh's: "docker" or "podman" (or what the
// tests name in its place).
std::string container_engine_word(std::string_view engine);

// Prints the engine there is ("docker", "podman"), then its images, a name a
// line; and those lines read.
std::vector<std::string> throwaway_images_script();
struct ThrowawayImages {
    std::string engine;  // "": neither
    std::vector<std::string> images;
    std::string why;     // (its daemon not running, say)
};
ThrowawayImages throwaway_images_read(std::string_view out);

// The script, run with its input held open for as long as the container is
// to be there. It says "BLIT-FETCH" as it fetches the image, "BLIT-UP" once
// the container runs, or "BLIT-FAILED" and why.
std::vector<std::string> throwaway_script(const std::string& engine, const std::string& image, const std::string& name);

// The files the copy has, NUL after each, for tar: of git's answer (`ls-files
// -z -co --exclude-standard`: what is tracked, and new files not ignored)
// those `there` says are there, and .git; all of a folder that is not git's.
std::string throwaway_files(bool git, std::string_view listed, bool git_folder, bool (*there)(const std::string& path), const std::string& root);
// Reads those names, and puts the files in the container.
std::vector<std::string> throwaway_copy(const std::string& engine, const std::string& name);

// What failed, in a line: the last one an engine wrote that says something.
std::string throwaway_why(std::string_view said);

}  // namespace blit
