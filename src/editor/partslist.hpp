#pragma once
// A parts list (SBOM) of a build: the libraries, systems, packages and tools
// it is made of, and their versions, read from the file itself. What says
// so: a version text a library leaves in every program it is in, and its
// functions' names (both rows of tables in partslist.cpp), what Go and
// Rust programs carry, the linker map's libraries, the shared libraries
// asked for, and the package databases (partspackages.cpp) of any
// filesystem found inside, down to the last nested image. Each part has
// where it was found; one with no version found has none, and says so.
// Written as SPDX 2.3 and CycloneDX 1.5 (partsexport.cpp). Pure: no disk,
// no window, nothing asked of the network.
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct Archive;
struct BinFile;
struct SizeTree;

struct ListedPart {
    enum Is : u8 { kLibrary, kSystem, kFirmware, kApplication, kPackage, kTool };
    std::string name, version;  // (version: "" nothing here says)
    Is is = kLibrary;
    std::string licence;  // as the evidence has it, an SPDX expression or not ("": not known)
    std::string purl, cpe;  // the names vulnerability databases know it by ("": none)
    std::string by;         // who made it, where that is said
    bool shared = false;    // not in the file: loaded when it runs
    // Where it was found and what said so: {"root/usr/bin/curl", "its text"}.
    std::vector<std::pair<std::string, std::string>> found;
};

struct PartsList {
    std::string name;    // the file's
    std::string kind;    // "executable", "firmware image"
    std::string sha256;  // of the file ("": it is none)
    std::vector<ListedPart> parts;  // by kind, then by name
    std::vector<std::string> notes;  // what was not looked in, and why
    u64 files = 0;  // looked at, inside
};

// (map: the linker's, null: none here.)
PartsList parts_of(const BinFile& f, const std::string& name, const SizeTree* map, std::stop_token stop);

const char* parts_is(ListedPart::Is is);  // "library"

// One said by the evidence put in the list: with one of the same name and
// version it already has, only where it was found is added.
void parts_add(PartsList* list, ListedPart p);
// The package databases among a filesystem's files (`in`: where it was found).
void parts_packages(const Archive& a, const std::string& in, PartsList* list, std::stop_token stop);
// A purl: parts_purl("deb", "debian", "libc6", "2.36-9").
std::string parts_purl(std::string_view type, std::string_view space, std::string_view name, std::string_view version);

// The list as a document others' tools read. `time`: now, as ISO 8601 in
// UTC; `tool`: blit's version. Of the machine it was made on it has nothing.
std::string parts_spdx(const PartsList& l, const std::string& time, const std::string& tool);
std::string parts_cyclonedx(const PartsList& l, const std::string& time, const std::string& tool);
// Whether a text is an SPDX licence expression, of the licences blit knows.
bool parts_spdx_licence(std::string_view text);

}  // namespace blit
