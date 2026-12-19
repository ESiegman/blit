// What blit's BLE helper says (ble.hpp).
#include "ble.hpp"

#include <cstdlib>

#include "json.hpp"

namespace blit {

BleScan ble_scan_read(std::string_view out) {
    BleScan scan;
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        json::Doc doc;
        if (doc.parse(std::string(out.substr(at, nl - at)))) {
            const json::Value v = doc.root();
            if (v["device"].is_string()) {
                BleDevice d{std::string(v["device"].str()), std::string(v["name"].str()), {}, v["rssi"].integer()};
                for (const json::Value s : v["services"]) d.services += (d.services.empty() ? "" : ", ") + std::string(s.str()).substr(0, 8);
                scan.devices.push_back(std::move(d));
            } else if (v["error"].is_string()) {
                scan.error = v["error"].str();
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
            u.services.emplace_back(s["uuid"].str(), s["description"].str());
            for (const json::Value c : s["chars"]) {
                BleChar ch;
                ch.service = s["uuid"].str(), ch.uuid = c["uuid"].str(), ch.desc = c["description"].str(), ch.handle = c["handle"].integer();
                for (const json::Value p : c["properties"]) ch.props.emplace_back(p.str());
                u.chars.push_back(std::move(ch));
            }
        }
    } else if (v["read"].is_number() || v["value"].is_number()) {
        if (BleChar* c = u.find(v["read"].is_number() ? v["read"].integer() : v["value"].integer())) c->value = v["hex"].str(), c->error.clear(), ++c->changes;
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
        if (BleChar* c = v["handle"].is_number() ? u.find(v["handle"].integer()) : nullptr) c->error = v["error"].str();
        else u.state = "failed: " + std::string(v["error"].str());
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

}  // namespace blit
