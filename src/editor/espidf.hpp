#pragma once

// Installing ESP-IDF, Espressif's SDK (install.cpp): the one release blit
// knows, fetched whole from Espressif's GitHub and checked, into ~/esp, and
// the tools of the chip a project is for, by ESP-IDF's own idf_tools.py
// (or only those tools, for an ESP-IDF that is there without them). Here:
// what an offer to do so is keyed by, how much it fetches, the words the
// install runs, and what a build says that lacks them.

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// What is installed: ESP-IDF for a chip, or an ESP-IDF's tools for it.
struct IdfWanted {
    std::string target;  // "esp32s3"; "" every chip
    std::string path;    // the ESP-IDF there whose tools are wanted; "" ESP-IDF itself
    std::string tools;   // its tools' folder, where that is not ~/.espressif
};
// As missing_note's key ("esp-idf:esp32s3"), and back (false: another program's).
std::string idf_key(const IdfWanted& w);
bool idf_wanted(std::string_view key, IdfWanted* out);
// "ESP-IDF", "ESP-IDF's tools".
std::string idf_title(const IdfWanted& w);
// "the ESP32-S3", "every ESP32".
std::string idf_chip_words(std::string_view target);

// How much idf_tools.py fetches for a chip ("" all of them) on a machine
// (uname's "Darwin" and "arm64"), from ESP-IDF's tools/tools.json; those of
// `have` ("openocd-esp32/v0.12.0-esp32-20260304", its tools folder's
// NAME/VERSION) are there already. 0: not known.
u64 idf_tools_bytes(std::string_view tools_json, std::string_view os, std::string_view arch, std::string_view target, const std::vector<std::string>& have);
// The same for the release blit fetches, before it is there.
u64 idf_release_tools_bytes(std::string_view target);

// What asks a machine what an install would find there: a "python=" line
// where a Python 3.10 or newer that makes venvs is, "cmake=" and "ninja="
// where they are, "arch=", and with an ESP-IDF's path its tools ("have=" each) and
// its tools.json after a line "json".
std::string idf_ask_script(const IdfWanted& w);
struct IdfAsked {
    bool python = false, cmake = false, ninja = false;
    std::string arch, json;
    std::vector<std::string> have;
};
IdfAsked idf_asked(std::string_view said);

// The release blit fetches, as an offer says it, and the steps' scripts.
extern const char* const kIdfRelease;  // "ESP-IDF 6.1.1 (Apache-2.0, 312.7 MB)"
extern const char* const kIdfUrl;
inline constexpr u64 kIdfBytes = 327'907'855;
std::string idf_fetch_script();                      // the release into ~/esp/esp-idf-v6.1.1, its SHA-256 checked
std::string idf_tools_script(const IdfWanted& w);  // the chip's tools and ESP-IDF's Python environment

// A build's output that lacks a compiler of ESP-IDF's (CMake's "The
// CMAKE_C_COMPILER: riscv32-esp-elf-gcc is not a full path and was not
// found in the PATH."): the key of the tools it needs, "" for any other.
// (`command`: what ran, whose IDF_TOOLS_PATH= says a tools folder.)
std::string idf_lacks_tools(std::string_view output, std::string_view command);

}  // namespace blit
