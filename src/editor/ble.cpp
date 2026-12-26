// What blit's BLE helper says (ble.hpp).
#include "ble.hpp"

#include <algorithm>
#include <cstdlib>

#include "json.hpp"

namespace blit {

namespace {

// A text of the helper's on one line: what a device names itself, and an
// error's words, can have line breaks and other control characters in them.
std::string words(const json::Value& v) {
    std::string s(v.str());
    for (char& c : s)
        if (static_cast<u8>(c) < 0x20 || c == 0x7f) c = ' ';
    return s;
}

}  // namespace

BleScan ble_scan_read(std::string_view out) {
    BleScan scan;
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        json::Doc doc;
        if (doc.parse(std::string(out.substr(at, nl - at)))) {
            const json::Value v = doc.root();
            if (v["device"].is_string()) {
                BleDevice d{words(v["device"]), words(v["name"]), {}, v["rssi"].integer()};
                for (const json::Value s : v["services"]) d.services += (d.services.empty() ? "" : ", ") + words(s).substr(0, 8);
                scan.devices.push_back(std::move(d));
            } else if (v["error"].is_string()) {
                scan.error = words(v["error"]);
            }
        }
        at = nl + 1;
    }
    return scan;
}

BleChar* BleLink::find(i64 handle) {
    for (BleChar& c : chars)
        if (c.handle == handle) return &c;
    return nullptr;
}

std::string ble_take(BleLink* link, std::string_view line) {
    json::Doc doc;
    if (!doc.parse(std::string(line))) return {};
    const json::Value v = doc.root();
    BleLink& u = *link;
    if (v["connected"].is_string()) {
        u.state = "connected";
        if (v["mtu"].integer()) u.state += ", MTU " + std::to_string(v["mtu"].integer());
        u.chars.clear(), u.services.clear();
        for (const json::Value s : v["services"]) {
            u.services.emplace_back(words(s["uuid"]), words(s["description"]));
            for (const json::Value c : s["chars"]) {
                BleChar ch;
                ch.service = words(s["uuid"]), ch.uuid = words(c["uuid"]), ch.desc = words(c["description"]), ch.handle = c["handle"].integer();
                // (What a write takes: as BlueZ or macOS says, else as the connection's MTU leaves.)
                ch.room = static_cast<size_t>(std::clamp<i64>(std::max<i64>(c["room"].integer(), v["mtu"].integer() - 3), 20, 512));
                for (const json::Value p : c["properties"]) ch.props.push_back(words(p));
                u.chars.push_back(std::move(ch));
            }
        }
    } else if (v["read"].is_number() || v["value"].is_number()) {
        if (BleChar* c = u.find(v["read"].is_number() ? v["read"].integer() : v["value"].integer())) c->value = words(v["hex"]), c->error.clear(), ++c->changes;
    } else if (v["wrote"].is_number()) {
        if (BleChar* c = u.find(v["wrote"].integer())) {
            c->error.clear();
            return "Wrote " + c->uuid.substr(0, 8);
        }
    } else if (v["notifying"].is_number() || v["stopped"].is_number()) {
        if (BleChar* c = u.find(v["notifying"].is_number() ? v["notifying"].integer() : v["stopped"].integer())) c->notifying = v["notifying"].is_number(), c->error.clear();
    } else if (v["disconnected"].boolean()) {
        u.state = "disconnected";
    } else if (v["error"].is_string()) {
        if (BleChar* c = v["handle"].is_number() ? u.find(v["handle"].integer()) : nullptr) c->error = words(v["error"]);
        else u.state = "failed: " + words(v["error"]);
    }
    return {};
}

std::string ble_printable(const std::string& hex) {
    std::string bytes;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) bytes += static_cast<char>(std::strtol(hex.substr(i, 2).c_str(), nullptr, 16));
    std::string out = hex.empty() ? std::string("(empty)") : hex;
    bool text = !bytes.empty();
    for (const char c : bytes) text &= (c >= 32 && c < 127);
    if (text) out += "  \"" + bytes + "\"";
    if (bytes.size() >= 1 && bytes.size() <= 4) {
        u32 v = 0;
        for (size_t i = 0; i < bytes.size(); ++i) v |= static_cast<u32>(static_cast<u8>(bytes[i])) << (8 * i);
        out += "  = " + std::to_string(v);
    }
    return out;
}

std::vector<SeqMessage> ble_sequence(const std::vector<BleLogLine>& log, const std::string& device, const BleLink& known) {
    const std::string blit = "blit";
    BleLink link = known;
    auto name = [&](i64 h) -> std::string {
        if (const BleChar* c = link.find(h)) {
            if (!c->desc.empty() && c->desc != "Unknown") return c->desc;
            if (!c->uuid.empty()) return c->uuid.substr(0, 8);
        }
        return "handle " + std::to_string(h);
    };
    std::vector<SeqMessage> out;
    for (const BleLogLine& l : log) {
        SeqMessage m;
        m.ns = l.ns;
        if (l.sent) {
            // "read H", "write H HEX", "writenr H HEX", "notify H", "stop H", "quit"
            m.from = blit, m.to = device, m.arrow = kSeqCall;
            const std::string_view s = l.line;
            const size_t sp = s.find(' ');
            const std::string_view verb = s.substr(0, sp);
            std::string_view rest = sp == std::string_view::npos ? std::string_view() : s.substr(sp + 1);
            const size_t sp2 = rest.find(' ');
            const i64 h = std::strtoll(std::string(rest.substr(0, sp2)).c_str(), nullptr, 10);
            const std::string hex = sp2 == std::string_view::npos ? std::string() : std::string(rest.substr(sp2 + 1));
            if (verb == "read") m.text = "read " + name(h);
            else if (verb == "write") m.text = "write " + name(h) + " = " + ble_printable(hex);
            else if (verb == "writenr") m.text = "write " + name(h) + " (no response) = " + ble_printable(hex);
            else if (verb == "notify") m.text = "notify " + name(h) + " on";
            else if (verb == "stop") m.text = "notify " + name(h) + " off";
            else if (verb == "quit") m.text = "disconnect";
            else m.text = l.line;
            out.push_back(std::move(m));
            continue;
        }
        json::Doc doc;
        if (!doc.parse(l.line)) continue;
        const json::Value v = doc.root();
        m.from = device, m.to = blit;
        if (v["connected"].is_string()) {
            ble_take(&link, l.line);
            m.arrow = kSeqNote, m.from = blit, m.to = device;
            m.text = "connected" + (v["mtu"].integer() ? ", MTU " + std::to_string(v["mtu"].integer()) : std::string());
        } else if (v["read"].is_number()) {
            m.arrow = kSeqReply, m.text = name(v["read"].integer()) + " = " + ble_printable(std::string(v["hex"].str()));
        } else if (v["value"].is_number()) {
            m.arrow = kSeqAsync, m.text = name(v["value"].integer()) + " = " + ble_printable(std::string(v["hex"].str()));
        } else if (v["wrote"].is_number()) {
            m.arrow = kSeqReply, m.text = name(v["wrote"].integer()) + " written";
        } else if (v["notifying"].is_number()) {
            m.arrow = kSeqReply, m.text = name(v["notifying"].integer()) + " notifying";
        } else if (v["stopped"].is_number()) {
            m.arrow = kSeqReply, m.text = name(v["stopped"].integer()) + " stopped";
        } else if (v["disconnected"].boolean()) {
            m.arrow = kSeqNote, m.from = blit, m.to = device, m.text = "disconnected";
        } else if (v["error"].is_string()) {
            m.arrow = kSeqNote, m.from = blit, m.to = device;
            m.text = (v["handle"].is_number() ? name(v["handle"].integer()) + ": " : std::string()) + "error: " + words(v["error"]);
        } else {
            continue;
        }
        out.push_back(std::move(m));
    }
    return out;
}

}  // namespace blit
