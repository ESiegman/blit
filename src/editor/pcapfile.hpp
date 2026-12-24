#pragma once
// Network capture files (pcaptabs.hpp shows them): pcap as libpcap writes
// it (microseconds or nanoseconds, either byte order, the "modified" kind
// too) and pcapng (its sections, interfaces, clock resolutions, comments).
//
// A file is never held: a worker goes through it once and keeps where each
// packet starts (8 bytes a packet), those found so far to be read at once
// while it goes on. Every read says what it is given, so that a file cut
// short, damaged, or made shorter while it is open is only less to show.
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// What packets were captured on: a pcap file has one, a pcapng any number.
struct PcapInterface {
    u32 link = 0;        // its packets' first header (LINKTYPE_ETHERNET 1, ...)
    std::string name;    // "eth0" ("": not said)
    bool swap = false;   // its section's numbers are the other way round from this machine's
    u64 units = 1'000'000;  // its clock's ticks a second
    i64 offset_s = 0;       // added to its times
};

struct PcapPacket {
    i64 ns = 0;              // Unix time (0 with timed false: a pcapng's simple packets say none)
    bool timed = false;
    u32 link = 0, interface = 0;
    u32 len = 0;             // its bytes on the wire
    std::string_view bytes;  // those captured (in the window it was read through, until the next read)
    std::string comment;     // a pcapng's
};

// A part of the file read through one reader's own window: one for each
// thread, and one for each way of going through the file.
struct PcapWindow {
    explicit PcapWindow(size_t read_ahead = 64 << 10) : ahead(read_ahead) {}
    size_t ahead;       // read at once, at least
    u64 at = 0;         // where in the file `held` is from
    std::string held;
    u32 known = ~0u;    // (the interface asked for last)
    PcapInterface interface;
};

class PcapFile {
public:
    ~PcapFile();
    PcapFile(const PcapFile&) = delete;
    PcapFile& operator=(const PcapFile&) = delete;

    // Whether a file's first bytes are a capture's.
    static bool is_capture(std::string_view head);
    // A file here, or bytes brought from another machine. Null, and why,
    // when it cannot be read or is no capture.
    static std::shared_ptr<PcapFile> open(const std::string& path, std::string* why);
    static std::shared_ptr<PcapFile> from_bytes(std::string bytes, std::string* why);

    // The packets found, on one worker, once; `more` now and then as they
    // are. False: stopped.
    bool index(std::stop_token stop, const std::function<void()>& more = {});
    u64 count() const { return count_.load(std::memory_order_acquire); }
    bool indexed() const { return indexed_.load(std::memory_order_acquire); }
    double progress() const;       // 0 to 1
    std::string trouble() const;   // what ended it early ("": nothing): the packets before it are there
    std::string kind() const;      // "pcap", "pcapng"
    u64 size() const { return size_; }
    std::vector<PcapInterface> interfaces() const;

    // Packet i (from 0). False when it is not there, or not any more.
    bool packet(u64 i, PcapWindow& w, PcapPacket* out) const;
    // The last packet at or before a time, of those found (the first, for
    // one before them all); times need not only grow. -1: none is timed.
    i64 at_time(i64 ns, PcapWindow& w) const;

private:
    PcapFile() = default;
    bool head(std::string* why);
    std::string_view read(u64 at, size_t n, PcapWindow& w) const;  // (fewer bytes at the file's end)
    bool index_pcap(std::stop_token stop, const std::function<void()>& more);
    bool index_ng(std::stop_token stop, const std::function<void()>& more);
    void add(u64 at, u32 interface, i64 ns, bool timed);
    void stop_at(std::string why);
    bool interface(u32 i, PcapWindow& w) const;

    static constexpr u32 kBlock = 1 << 16;  // packets a block of places
    static constexpr u32 kTimes = 512;      // packets one entry of latest_ is of
    static constexpr int kPlaceBits = 44;   // (a place: 16 TB; the rest of its 64 bits, the interface)

    int fd_ = -1;
    std::string owned_;
    u64 size_ = 0;
    bool ng_ = false;
    u32 record_ = 16;   // a pcap's header before each packet
    u64 first_ = 0;     // where its packets start
    std::vector<std::unique_ptr<u64[]>> blocks_;  // (made room for at first: never moved under a reader)
    std::atomic<u64> count_{0}, done_{0};
    std::atomic<bool> indexed_{false};
    mutable std::mutex mu_;                  // for what follows
    std::vector<PcapInterface> interfaces_;
    std::string trouble_;
    std::vector<i64> latest_;                // the latest time up to the end of each run of kTimes packets
};

const char* pcap_link_name(u32 link);  // "Ethernet" ("": not one blit knows)

}  // namespace blit
