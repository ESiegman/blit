// J1939's ids and its messages of several frames (j1939.hpp).

#include "j1939.hpp"

#include <algorithm>
#include <cstdio>

namespace blit {

namespace {

constexpr u32 kTransportControl = 0xEC00, kTransportData = 0xEB00;
constexpr size_t kPacket = 7;                       // bytes of a message in each frame, after its number
constexpr size_t kLeastJoined = 9, kMostJoined = 255 * kPacket;
constexpr double kNextWithin = 1.25;                // seconds: the longest J1939-21 has a receiver wait (T2, T3)

// TP.CM's first byte.
enum : u8 { kAskToSend = 16, kAnnounce = 32, kGiveUp = 255 };

// (Before 240 the id's third byte is who it is to, not part of the group.)
bool to_one(u32 group) { return (group >> 8 & 0xFF) < 240; }

}  // namespace

J1939Id j1939_id(u32 id) {
    J1939Id j;
    j.priority = static_cast<u8>(id >> 26 & 7);
    j.from = static_cast<u8>(id & 0xFF);
    j.group = id >> 8 & 0x3FFFF;
    if (to_one(j.group)) j.to = static_cast<u8>(j.group & 0xFF), j.group &= ~0xFFu;
    return j;
}

u32 j1939_frame_id(const J1939Id& j) { return static_cast<u32>(j.priority & 7) << 26 | (j.group | (to_one(j.group) ? j.to : 0u)) << 8 | j.from; }

std::string j1939_text(const J1939Id& j) {
    char b[80], to[8] = "all";
    if (j.to != kJ1939All) std::snprintf(to, sizeof to, "%02X", j.to);
    std::snprintf(b, sizeof b, "PGN %u, from %02X to %s, priority %u", j.group, j.from, to, j.priority);
    return b;
}

std::string_view j1939_name(u32 group) {
    static constexpr std::pair<u32, std::string_view> kNames[] = {
        {0xE800, "Acknowledgment"}, {0xEA00, "Request"},          {kTransportData, "Transport data"},
        {kTransportControl, "Transport control"}, {0xEE00, "Address claimed"}, {0xEF00, "Proprietary A"},
        {0x1EF00, "Proprietary A2"}, {0xFED8, "Commanded address"},
    };
    for (const auto& [g, name] : kNames)
        if (g == group) return name;
    if (group >= 0xFF00 && group <= 0xFFFF) return "Proprietary B";
    return {};
}

bool J1939Join::feed(const CanFrame& f, CanFrame* out) {
    if (!f.extended || f.remote || f.packets || f.data.size() < 2) return false;
    const J1939Id id = j1939_id(f.id);
    auto at = [&](size_t i) { return static_cast<u8>(f.data[i]); };
    if (id.group == kTransportControl) {
        if (f.data.size() < 8) return false;
        const u32 group = at(5) | static_cast<u32>(at(6)) << 8 | static_cast<u32>(at(7) & 3) << 16;
        if (at(0) == kGiveUp) {  // (either side may)
            cut_ += open_.erase({f.iface, id.from, id.to}) + open_.erase({f.iface, id.to, id.from});
            return false;
        }
        if (at(0) != kAnnounce && at(0) != kAskToSend) return false;
        const size_t size = at(1) | static_cast<size_t>(at(2)) << 8, packets = at(3);
        // (An id that looks like one on a bus that is not J1939's rarely has sizes that agree.)
        if (size < kLeastJoined || size > kMostJoined || packets != (size + kPacket - 1) / kPacket || (at(0) == kAnnounce) != (id.to == kJ1939All)) return false;
        const auto [it, fresh] = open_.insert_or_assign({f.iface, id.from, id.to}, Coming{});
        if (!fresh) ++cut_;
        Coming& c = it->second;
        c.group = group, c.size = size, c.left = packets, c.last = f.time;
        c.data.assign(packets * kPacket, '\0');
        c.got.assign(packets, false);
        return false;
    }
    if (id.group != kTransportData) return false;
    const auto it = open_.find({f.iface, id.from, id.to});
    if (it == open_.end()) return false;
    Coming& c = it->second;
    if (f.time - c.last > kNextWithin) {
        open_.erase(it);
        ++cut_;
        return false;
    }
    const size_t n = at(0);
    if (n < 1 || n > c.got.size()) return false;
    c.last = f.time;
    // (One sent again, as its receiver asked, is taken as it is now.)
    c.data.replace((n - 1) * kPacket, std::min(kPacket, f.data.size() - 1), f.data, 1, kPacket);
    if (!c.got[n - 1]) c.got[n - 1] = true, --c.left;
    if (c.left) return false;
    *out = CanFrame{};
    out->time = f.time, out->iface = f.iface, out->extended = true;
    // (Its own priority is not said: 6, J1939's for most.)
    out->id = j1939_frame_id({.group = c.group, .priority = 6, .from = id.from, .to = id.to});
    out->packets = static_cast<u32>(c.got.size());
    out->data = c.data.substr(0, c.size);
    open_.erase(it);
    return true;
}

}  // namespace blit
