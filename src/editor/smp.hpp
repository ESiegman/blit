#pragma once
// SMP, the Simple Management Protocol (MCUmgr's) that updates a device
// which boots with MCUboot: Zephyr's mcumgr, Mynewt's and MCUboot's own
// serial recovery answer it. Here its packets (an 8-byte header, then CBOR),
// how each kind of link carries them, the requests blit makes and the
// answers read: the images a device has, an upload's progress, errors in
// words. What is done with them, one after another, is smpsession.hpp's.
// Nothing here opens anything.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "cbor.hpp"
#include "common.hpp"

namespace blit {

struct SmpPacket {
    u8 op = 0;       // 0 read, 2 write; an answer's one more
    u8 version = 0;  // of the protocol: 1 for errors by group, 0 the first
    u16 group = 0;
    u8 seq = 0, id = 0;
    std::string body;  // CBOR
};
constexpr u16 kSmpOs = 0, kSmpImages = 1;  // groups
constexpr u8 kSmpReset = 5, kSmpParams = 6;                  // kSmpOs's commands
constexpr u8 kSmpState = 0, kSmpUpload = 1, kSmpErase = 5;  // kSmpImages's

std::string smp_bytes(const SmpPacket& p);

// How a link carries packets: what is written to it for one, and the
// packets in what comes from it. One of these a link's kind (smp_carriers).
class SmpCarrier {
public:
    virtual ~SmpCarrier() = default;
    // What is written for a packet, a write each.
    virtual std::vector<std::string> pack(const std::string& packet) const = 0;
    // Bytes come from the link: the packets that end in them.
    virtual std::vector<SmpPacket> take(std::string_view bytes) = 0;
    // The largest packet to send, given the device's buffer (0: not said).
    virtual size_t most(size_t buffer) const = 0;
    virtual void again() = 0;  // the link is a new one: what was half come is let go
};
struct SmpCarrierKind {
    const char* name;  // "serial", "BLE"
    std::unique_ptr<SmpCarrier> (*make)(size_t write);  // `write`: the most bytes the link takes at once (0: any)
};
const std::vector<SmpCarrierKind>& smp_carriers();
std::unique_ptr<SmpCarrier> smp_carrier(std::string_view name, size_t write);

// The service a BLE device answers SMP on, and its one characteristic.
constexpr const char* kSmpBleService = "8d53dc1d-1db7-4cd3-868b-8a527460aa84";
constexpr const char* kSmpBleChar = "da2e7828-fbce-4e01-ae9e-261174997c48";

// The requests (seq and version are the session's to fill in).
SmpPacket smp_state();
SmpPacket smp_params();
SmpPacket smp_mark(std::string_view hash, bool confirm);  // tried at the next reset, or (confirm) kept
SmpPacket smp_erase(u32 image, u32 slot);
SmpPacket smp_reset();
// A piece of `file` from `off`, as much of it as a packet of `most` bytes
// takes; the first says the file's length, its SHA-256 and which image it is.
SmpPacket smp_upload(std::string_view file, size_t off, size_t most, std::string_view sha, u32 image);

struct SmpImage {
    u32 image = 0, slot = 0;
    std::string version, hash;  // hash: its bytes
    bool bootable = false, pending = false, confirmed = false, active = false, permanent = false;
    bool operator==(const SmpImage&) const = default;
};
// An answer's body: its error in words ("" none), and the images in it.
std::string smp_error(const Cbor& body, i64* rc = nullptr);
std::vector<SmpImage> smp_images(const Cbor& body);

// The one that runs of an image number (the primary slot's, of an image that
// is not the running application), and the one beside it (null: none).
const SmpImage* smp_running(const std::vector<SmpImage>& all, u32 image);
const SmpImage* smp_other(const std::vector<SmpImage>& all, u32 image);
// What runs and what the next reset does, a sentence or two for each image number.
std::string smp_state_text(const std::vector<SmpImage>& all);
std::string smp_image_words(const std::vector<SmpImage>& all, const SmpImage& i);  // "running on test"

}  // namespace blit
