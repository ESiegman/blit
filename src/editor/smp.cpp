// SMP's packets, requests and answers (smp.hpp).
#include "smp.hpp"

#include <algorithm>
#include <span>
#include <utility>

#include "base64.hpp"
#include "embcheck.hpp"

namespace blit {

namespace {

constexpr size_t kHeader = 8;
constexpr size_t kMostPacket = 64 * 1024 + kHeader;

void be16(std::string& out, size_t v) { out += static_cast<char>(v >> 8 & 0xFF), out += static_cast<char>(v & 0xFF); }
size_t be16_at(std::string_view b, size_t at) { return static_cast<size_t>(static_cast<u8>(b[at])) << 8 | static_cast<u8>(b[at + 1]); }

// A packet's length from its header (0: the header is not all there).
size_t length_of(std::string_view b) { return b.size() < kHeader ? 0 : kHeader + be16_at(b, 2); }

SmpPacket packet_of(std::string_view b) {
    const u8 first = static_cast<u8>(b[0]);
    SmpPacket p;
    p.op = first & 7, p.version = first >> 3 & 3;
    p.group = static_cast<u16>(be16_at(b, 4));
    p.seq = static_cast<u8>(b[6]), p.id = static_cast<u8>(b[7]);
    p.body = b.substr(kHeader);
    return p;
}

// A UART, a console too: lines of base64, each after two bytes that no log
// line starts with, so that the device's own output goes by between them.
class ConsoleCarrier final : public SmpCarrier {
public:
    std::vector<std::string> pack(const std::string& packet) const override {
        std::string body;
        be16(body, packet.size() + 2);
        body += packet;
        be16(body, frame_crc("crc16-xmodem", packet));
        // (A line is 127 bytes at most, its two and the newline with them. The CRC is not cut in two.)
        constexpr size_t kLine = (127 - 3) / 4 * 3;
        std::string out;
        for (size_t at = 0; at < body.size();) {
            size_t n = std::min(kLine, body.size() - at);
            if (body.size() - at - n == 1) --n;
            out += at ? "\x04\x14" : "\x06\x09";
            out += to_base64(std::string_view(body).substr(at, n)) + "\n";
            at += n;
        }
        return {std::move(out)};
    }
    std::vector<SmpPacket> take(std::string_view bytes) override {
        std::vector<SmpPacket> out;
        for (const char c : bytes) {
            if (c != '\n' && c != '\r') {
                if (line_.size() < 4096) line_ += c;
                continue;
            }
            line(std::exchange(line_, {}), &out);
        }
        return out;
    }
    // (The device's buffer holds a packet and its two CRC bytes; what one that does not say has is 256 or more.)
    size_t most(size_t buffer) const override { return std::clamp<size_t>(buffer ? buffer - std::min<size_t>(buffer, 4) : 252, 96, 2048); }
    void again() override { line_.clear(), got_.clear(); }

private:
    void line(const std::string& l, std::vector<SmpPacket>* out) {
        // (A log line cut short may be in front of it.)
        const size_t start = l.rfind("\x06\x09"), more = l.rfind("\x04\x14");
        if (start != std::string::npos) got_ = from_base64(std::string_view(l).substr(start + 2));
        else if (more != std::string::npos && !got_.empty()) got_ += from_base64(std::string_view(l).substr(more + 2));
        else return;
        if (got_.size() < 2 || got_.size() < 2 + be16_at(got_, 0)) return;
        const std::string body = std::exchange(got_, {}).substr(2);
        // (Over all of it, its CRC too, a CRC of this kind comes to nothing.)
        if (body.size() < kHeader + 2 || frame_crc("crc16-xmodem", body)) return;
        const std::string_view packet = std::string_view(body).substr(0, body.size() - 2);
        if (length_of(packet) == packet.size()) out->push_back(packet_of(packet));
    }
    std::string line_, got_;
};

// A link that keeps the bytes in order and adds nothing (a BLE
// characteristic): a packet cut to what a write takes, put together by its
// header's length.
class PlainCarrier final : public SmpCarrier {
public:
    explicit PlainCarrier(size_t write) : write_(std::max<size_t>(write, 20)) {}
    std::vector<std::string> pack(const std::string& packet) const override {
        std::vector<std::string> out;
        for (size_t at = 0; at < packet.size(); at += write_) out.push_back(packet.substr(at, write_));
        return out;
    }
    std::vector<SmpPacket> take(std::string_view bytes) override {
        std::vector<SmpPacket> out;
        got_ += bytes;
        for (size_t n; (n = length_of(got_)) && got_.size() >= n; got_.erase(0, n)) out.push_back(packet_of(std::string_view(got_).substr(0, n)));
        if (got_.size() > kMostPacket) got_.clear();
        return out;
    }
    // (One write: putting a request together from several is an option a device may lack. No request fits in a
    // link's least, 20 bytes, so then several it must be.)
    size_t most(size_t buffer) const override { return std::max<size_t>(buffer ? std::min(buffer, write_) : write_, 96); }
    void again() override { got_.clear(); }

private:
    size_t write_;
    std::string got_;
};

const char* const kErrors[] = {
    "", "an error it does not name", "it is out of memory", "a value it does not take", "it ran out of time", "nothing there by that name", "not in the state it is in now",
    "the answer is too large", "it does not have this command", "what it has is corrupt", "it is busy", "not allowed", "it speaks a newer version of SMP only", "it speaks an older version of SMP only",
};
// The image group's own (Zephyr's img_mgmt_err_code_t).
const char* const kImageErrors[] = {
    "", "an error it does not name", "its flash's layout could not be read", "there is no image in the slot", "the image has no TLVs (it is not signed)", "the image has a broken TLV",
    "the image has more than one hash", "the image has a TLV of a wrong size", "no image with that hash is there", "no slot is free: one is waiting for the reset, or is being tried (reset, or confirm, first)",
    "its flash could not be opened", "its flash could not be read", "its flash could not be written", "its flash could not be erased", "there is no such slot", "it is out of memory",
    "its flash is in use", "its flash is not open", "it has no flash there", "a page past the flash's", "no offset was given", "no length was given", "the file is too short for an image",
    "the file is no MCUboot image", "not a hash it takes", "the image is linked for another address than the slot's", "the running image's version could not be read",
    "the running image is newer, and it takes no older one", "an image is waiting for the reset already, or is being tried (reset, or confirm, first)", "the image's vector table is wrong",
    "the image is too large for the slot", "more data came than the image has", "it does not let this image be confirmed", "the running image cannot be tried", "it cannot tell which slot runs",
};

std::string word_of(std::span<const char* const> words, i64 n) {
    return n > 0 && static_cast<size_t>(n) < words.size() ? words[static_cast<size_t>(n)] : "error " + std::to_string(n);
}

std::string named(const SmpImage& i) { return i.version.empty() ? "the image in slot " + std::to_string(i.slot) : i.version; }

}  // namespace

const std::vector<SmpCarrierKind>& smp_carriers() {
    static const std::vector<SmpCarrierKind> kAll = {
        {"serial", [](size_t) -> std::unique_ptr<SmpCarrier> { return std::make_unique<ConsoleCarrier>(); }},
        {"BLE", [](size_t write) -> std::unique_ptr<SmpCarrier> { return std::make_unique<PlainCarrier>(write); }},
    };
    return kAll;
}

std::unique_ptr<SmpCarrier> smp_carrier(std::string_view name, size_t write) {
    for (const SmpCarrierKind& k : smp_carriers())
        if (k.name == name) return k.make(write);
    return nullptr;
}

std::string smp_bytes(const SmpPacket& p) {
    std::string out;
    out += static_cast<char>((p.version & 3) << 3 | (p.op & 7));
    out += '\0';
    be16(out, p.body.size());
    be16(out, p.group);
    out += static_cast<char>(p.seq), out += static_cast<char>(p.id);
    return out + p.body;
}

namespace {
SmpPacket request(bool write, u16 group, u8 id, std::string body = "\xA0") {  // (an empty map)
    SmpPacket p;
    p.op = write ? 2 : 0, p.group = group, p.id = id, p.body = std::move(body);
    return p;
}
}  // namespace

SmpPacket smp_state() { return request(false, kSmpImages, kSmpState); }
SmpPacket smp_params() { return request(false, kSmpOs, kSmpParams); }
SmpPacket smp_reset() { return request(true, kSmpOs, kSmpReset); }

SmpPacket smp_mark(std::string_view hash, bool confirm) {
    std::string b;
    cbor_map(b, hash.empty() ? 1 : 2);
    if (!hash.empty()) cbor_text(b, "hash"), cbor_bytes(b, hash);
    cbor_text(b, "confirm"), cbor_bool(b, confirm);
    return request(true, kSmpImages, kSmpState, std::move(b));
}

SmpPacket smp_erase(u32 image, u32 slot) {
    std::string b;
    cbor_map(b, 1);
    cbor_text(b, "slot"), cbor_int(b, static_cast<i64>(image) * 2 + slot);  // (counted over every image's two)
    return request(true, kSmpImages, kSmpErase, std::move(b));
}

SmpPacket smp_upload(std::string_view file, size_t off, size_t most, std::string_view sha, u32 image) {
    std::string b;
    const bool first = off == 0;
    cbor_map(b, 2 + (first ? 2u : 0u) + (first && image ? 1u : 0u));
    if (first && image) cbor_text(b, "image"), cbor_int(b, image);
    if (first) cbor_text(b, "len"), cbor_int(b, static_cast<i64>(file.size()));
    cbor_text(b, "off"), cbor_int(b, static_cast<i64>(off));
    if (first) cbor_text(b, "sha"), cbor_bytes(b, sha);
    cbor_text(b, "data");
    const size_t taken = kHeader + b.size() + 3;  // (the data's own length is 3 bytes at most)
    // (A whole number of 4 bytes, but for the last: what most flash is written by.)
    const size_t room = most > taken + 4 ? (most - taken) & ~size_t{3} : 4;
    cbor_bytes(b, file.substr(std::min(off, file.size()), room));
    return request(true, kSmpImages, kSmpUpload, std::move(b));
}

std::string smp_error(const Cbor& body, i64* rc) {
    if (rc) *rc = 0;
    if (const Cbor* const err = body.find("err")) {
        const i64 n = err->num("rc"), group = err->num("group");
        if (rc) *rc = n;
        if (n) return group == kSmpImages ? word_of(kImageErrors, n) : "error " + std::to_string(n) + " of group " + std::to_string(group);
    }
    const i64 n = body.num("rc");
    if (!n) return {};
    if (rc) *rc = n;
    const std::string why = body.str("rsn");
    return word_of(kErrors, n) + (why.empty() ? "" : " (" + why + ")");
}

std::vector<SmpImage> smp_images(const Cbor& body) {
    std::vector<SmpImage> out;
    const Cbor* const all = body.find("images");
    if (!all) return out;
    for (const Cbor& v : all->items) {
        SmpImage i;
        i.image = static_cast<u32>(std::clamp<i64>(v.num("image"), 0, 255)), i.slot = static_cast<u32>(std::clamp<i64>(v.num("slot"), 0, 255));
        i.version = v.str("version"), i.hash = v.str("hash");
        for (char& c : i.version)
            if (static_cast<u8>(c) < 0x20 || static_cast<u8>(c) >= 0x7F) c = '?';
        i.bootable = v.yes("bootable"), i.pending = v.yes("pending"), i.confirmed = v.yes("confirmed"), i.active = v.yes("active"), i.permanent = v.yes("permanent");
        out.push_back(std::move(i));
    }
    std::ranges::stable_sort(out, {}, [](const SmpImage& i) { return std::pair{i.image, i.slot}; });
    return out;
}

const SmpImage* smp_running(const std::vector<SmpImage>& all, u32 image) {
    const SmpImage* first = nullptr;
    for (const SmpImage& i : all) {
        if (i.image != image) continue;
        if (i.active) return &i;
        if (i.slot % 2 == 0) first = &i;
    }
    return first;
}

const SmpImage* smp_other(const std::vector<SmpImage>& all, u32 image) {
    const SmpImage* const runs = smp_running(all, image);
    for (const SmpImage& i : all)
        if (i.image == image && &i != runs) return &i;
    return nullptr;
}

std::string smp_state_text(const std::vector<SmpImage>& all) {
    std::string out;
    u32 last = 0;
    for (const SmpImage& i : all) last = std::max(last, i.image);
    for (u32 n = 0; n <= last; ++n) {
        const SmpImage *const runs = smp_running(all, n), *const other = smp_other(all, n);
        if (!runs && !other) continue;
        std::string s = last ? "Image " + std::to_string(n) + ": " : "";
        if (runs && runs->active && !runs->confirmed)
            s += named(*runs) + " is running on test. " + (other ? "The next reset rolls back to " + named(*other) + ", unless it is confirmed." : "It is not confirmed.");
        else if (runs)
            s += named(*runs) + (runs->active ? " is running, confirmed." : " is in place.");
        else
            s += "nothing runs from its slots.";
        if (other && other->pending) s += " The next reset swaps in " + named(*other) + (other->permanent ? ", to stay." : ", on test.");
        out += (out.empty() ? "" : " ") + s;
    }
    return out.empty() ? "The device says it has no images." : out;
}

std::string smp_image_words(const std::vector<SmpImage>& all, const SmpImage& i) {
    std::string s;
    const SmpImage* const runs = smp_running(all, i.image);
    if (i.active) s = i.confirmed ? "running, confirmed" : "running on test";
    else if (i.pending) s = i.permanent ? "swapped in at the next reset, to stay" : "swapped in at the next reset, on test";
    else if (runs && runs->active && !runs->confirmed && runs != &i) s = "rolled back to at the next reset";
    else if (runs == &i) s = "in place";
    else s = "not in use";
    if (!i.bootable) s += ", not bootable";
    return s;
}

}  // namespace blit
