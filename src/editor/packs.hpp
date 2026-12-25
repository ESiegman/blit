#pragma once
// CMSIS-Pack (milestone 12): what blit reads of the packs Arm's index
// lists, for a chip's books (its datasheet, reference manual, errata) and
// its SVD file: the index (index.pidx: each pack's vendor, name, version
// and where it is), a pack's description (its .pdsc: its devices, each
// with the books and the SVD its family, subfamily, device and variant
// give it), and the pack itself (a zip), the files wanted taken out of it.
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct PackRef {
    std::string vendor, name, version, url;  // (url: the folder its .pdsc and .pack are in, ending in "/")
    // (vendor, name and version: each a single file name's part)
    std::string pdsc() const { return url + vendor + "." + name + ".pdsc"; }
    std::string pack() const { return url + vendor + "." + name + "." + version + ".pack"; }
};
// The packs index.pidx lists (its <pdsc> entries; not one whose vendor,
// name or version could not be part of a file's name).
bool pack_index_read(std::string_view xml, std::vector<PackRef>* out, std::string* why);

// A file's name in a pack, as one under the folder it is taken out into:
// relative, with no empty, "." or ".." part. Any other is left out where a
// name is read, and none is taken out of a zip.
bool pack_path_ok(std::string_view name);

struct PackBook {
    std::string name;   // a path in the pack, or a web address (http:// or https://)
    std::string title;
    bool web() const { return name.starts_with("http://") || name.starts_with("https://"); }
};
struct PackDevice {
    std::string name;  // its Dname (or a variant's Dvariant)
    std::vector<PackBook> books;
    std::string svd;  // a path in the pack ("" if none says)
};
// A pack's devices and their variants, each with what the levels above it
// give it (books added to, an SVD overridden).
bool pack_pdsc_read(std::string_view xml, std::vector<PackDevice>* out, std::string* why);
// The device a chip is (any case): one of that name; else the longest whose
// name the chip's starts with, or that starts with the chip's, an "x" in
// it standing for any one character (STM32F407VGTx for STM32F407VGT6).
// Null for none.
const PackDevice* pack_device(const std::vector<PackDevice>& devices, std::string_view chip);

// Files of a pack (a zip), by their names in it ("/" between
// folders, as CMSIS-Pack writes them; "\" taken as "/"): those of `names`
// it has, each into out (none that pack_path_ok refuses). False, and why,
// if it is not a zip blit can read, or one of them is damaged.
bool pack_extract(std::string pack, const std::vector<std::string>& names, std::map<std::string, std::string>* out, std::string* why);

}  // namespace blit
