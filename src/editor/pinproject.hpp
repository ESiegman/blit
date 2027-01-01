#pragma once
// What a folder's project says its chips' pins are for (pinuse.hpp): its
// CubeMX project, its devicetree, the pins its firmware's sources name and
// its FPGA constraints, each read from its files as they are saved. Reads
// files and runs the preprocessor: for a worker.
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "dtpinload.hpp"
#include "fwpins.hpp"
#include "pinuse.hpp"

namespace blit {

struct PinAsk {
    std::string root;              // the folder worked in
    std::string front;             // the file in front: its .ioc, its devicetree, before the folder's
    std::optional<DtSource> tree;  // the devicetree that was chosen (none: the folder's only one, or its last build's)
};

struct PinProject {
    PinList list;
    std::string ioc;                           // the CubeMX project read ("": none)
    std::shared_ptr<const DtPinsLoaded> tree;  // the devicetree read (null: none)
    DtSource source;                           // and which it is
    std::vector<std::string> from;             // what the pins are of: "blinky.ioc", "plank (build)", "3 source files"
    std::vector<std::string> notes;            // what could not be read, and why

    // Whether a saved file may change it.
    bool made_of(std::string_view path) const;
};
PinProject pin_project(const PinAsk& ask, std::stop_token stop);

// ---- the parts of it, for a view that has a part of its own

// A file's text, as it is to be read: from the disk, or an open tab's.
using PinReadFile = std::function<bool(const std::string& path, std::string* text)>;
// The files under a folder a name says are wanted, by path.
std::vector<std::string> pin_files(const std::string& root, bool (*want)(std::string_view));
// The firmware's sources under a folder, and the pins they name.
std::vector<FwPin> pin_firmware(const std::string& root, const PinReadFile& read, std::stop_token stop = {});
// The CubeMX project of a folder: `front` where it is one, else the folder's own, else the first below it ("": none).
std::string pin_ioc_file(const std::string& root, const std::string& front);

}  // namespace blit
