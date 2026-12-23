// What each bridge to a design's bus is asked, and what it answers (busbridge.hpp).
#include "busbridge.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

constexpr BridgeKind kKinds[] = {
    {"vivado", "Vivado: the design's JTAG to AXI Master", BridgeWay::kTcl, 0, ""},
    {"litex", "LiteX: litex_server, over JTAG or another cable", BridgeWay::kTcp, 1234, "litex_server --jtag --jtag-config=openocd_xc7_ft2232.cfg"},
    {"command", "Another: commands of the project's own", BridgeWay::kCommand, 0, ""},
};

std::string hex(u64 v, int digits) {
    char b[24];
    std::snprintf(b, sizeof b, "%0*llx", digits, static_cast<unsigned long long>(v));
    return b;
}

std::string_view line_of(std::string_view* text) {
    const size_t nl = std::min(text->find('\n'), text->size());
    std::string_view l = text->substr(0, nl);
    text->remove_prefix(std::min(nl + 1, text->size()));
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
    return l;
}

bool hex_read(std::string_view s, u64* v) {
    if (s.empty() || s.size() > 16) return false;
    *v = 0;
    for (const char c : s) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
        *v = *v << 4 | static_cast<u64>(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
    }
    return true;
}

u64 bytes_of(const SvdRegister& r) { return std::max<u64>(1, (u64{r.size} + 7) / 8); }

}  // namespace

std::span<const BridgeKind> bridge_kinds() { return kKinds; }

const BridgeKind* bridge_kind(std::string_view name) {
    const auto it = std::ranges::find(kKinds, name, &BridgeKind::name);
    return it == std::end(kKinds) ? nullptr : &*it;
}

// ---------------------------------------------------------------- Vivado's JTAG to AXI Master

std::string axi_master_tcl(std::string_view core, std::span<const BusWord> words) {
    // (A name goes in bare: nothing in it that Tcl would read.)
    std::string name;
    for (const char c : core)
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '/' || c == '.' || c == '-') name += c;
    std::string t = "set ::blit_a [lindex [get_hw_axis -quiet -of_objects [current_hw_device]" + (name.empty() ? "" : " " + name) + "] 0]; "
                    "if {$::blit_a eq \"\"} {error {" + (name.empty() ? "no JTAG to AXI Master in the design the FPGA has" : "no JTAG to AXI Master named " + name + " in the design the FPGA has") + "}}; "
                    "catch {reset_hw_axi $::blit_a}; set ::blit_o {}; foreach {::blit_k ::blit_x ::blit_d} {";
    for (const BusWord& w : words) t += std::string(w.write ? "write " : "read ") + hex(w.address, w.address >> 32 ? 16 : 8) + " " + (w.write ? hex(w.value, 8) : "-") + " ";
    t.pop_back();
    // (A core whose bus is 64 bits wide gives, and takes, both of its words.)
    t += "} {"
         "if {$::blit_k eq \"write\"} {create_hw_axi_txn -force blit_txn $::blit_a -type write -address $::blit_x -len 1 -data $::blit_d} else {create_hw_axi_txn -force blit_txn $::blit_a -type read -address $::blit_x -len 1}; "
         "set ::blit_t [get_hw_axi_txns blit_txn]; "
         "if {$::blit_k eq \"write\" && [string length [get_property DATA $::blit_t]] > 8} {append ::blit_o \"$::blit_x ! its bus is 64 bits wide: a write of one word would write the next too\\n\"; break}; "
         "if {[catch {run_hw_axi $::blit_t} ::blit_e]} {append ::blit_o \"$::blit_x ! [string map {\\n { }} $::blit_e]\\n\"; break}; "
         "set ::blit_r OKAY; if {$::blit_k eq \"write\"} {catch {set ::blit_r [get_property STATUS.BRESP $::blit_a]}} else {catch {set ::blit_r [get_property STATUS.RRESP $::blit_a]}}; "
         "append ::blit_o \"$::blit_x [get_property DATA $::blit_t] $::blit_r\\n\"}; "
         "catch {delete_hw_axi_txn [get_hw_axi_txns blit_txn]}; set ::blit_o";
    return t;
}

bool axi_master_read(std::string_view text, std::vector<BusWord>* words, std::string* why) {
    for (BusWord& w : *words) {
        std::string_view l;
        while (!text.empty() && l.empty()) l = line_of(&text);
        const size_t a = l.find(' ');
        u64 at = 0;
        if (a == std::string_view::npos || !hex_read(l.substr(0, a), &at) || at != w.address) return *why = "0x" + hex(w.address, 8) + ": no answer" + (l.empty() ? "" : " (" + std::string(l.substr(0, 200)) + ")"), false;
        l.remove_prefix(a + 1);
        if (l.starts_with("! ")) return *why = "0x" + hex(w.address, 8) + ": " + std::string(l.substr(2)), false;
        const size_t s = std::min(l.find(' '), l.size());
        const std::string_view resp = l.substr(std::min(s + 1, l.size()));
        if (!resp.empty() && resp != "OKAY" && resp != "EXOKAY") {
            w.why = "the bus answered " + std::string(resp);
            continue;
        }
        if (w.write) continue;
        u64 v = 0;
        if (!hex_read(l.substr(0, s), &v)) return *why = "0x" + hex(w.address, 8) + ": not a value: " + std::string(l.substr(0, s)), false;
        w.value = static_cast<u32>(s > 8 && (w.address & 4) ? v >> 32 : v);
    }
    return true;
}

// ---------------------------------------------------------------- LiteX's server (Etherbone)

namespace {

constexpr std::string_view kPacket("\x4e\x6f\x10\x44\x00\x00\x00\x00", 8);  // (its magic, version 1, addresses and words of 32 bits)
constexpr size_t kMost = 255;                                                // (of one record, and here of one packet)

void put32(std::string* out, u32 v) {
    for (int s = 24; s >= 0; s -= 8) *out += static_cast<char>(v >> s);
}
u32 get32(std::string_view s, size_t at) {
    u32 v = 0;
    for (size_t i = 0; i < 4; ++i) v = v << 8 | static_cast<u8>(s[at + i]);
    return v;
}

}  // namespace

std::string etherbone_ask(std::span<const BusWord> words) {
    std::string out;
    for (size_t i = 0; i < words.size();) {
        // (A record's writes go to one address after another; its reads each say theirs.)
        size_t n = 1;
        while (i + n < words.size() && n < kMost && words[i + n].write == words[i].write && (!words[i].write || words[i + n].address == words[i].address + 4 * n)) ++n;
        out += kPacket;
        out += '\0', out += '\x0f';
        out += static_cast<char>(words[i].write ? n : 0), out += static_cast<char>(words[i].write ? 0 : n);
        put32(&out, words[i].write ? static_cast<u32>(words[i].address) : 0);
        for (size_t k = i; k < i + n; ++k) put32(&out, words[k].write ? words[k].value : static_cast<u32>(words[k].address));
        i += n;
    }
    return out;
}

void EtherboneAnswer::skip() {
    while (at_ < words_.size() && words_[at_].write) ++at_;
}

void EtherboneAnswer::feed(std::string_view bytes) {
    had_ += bytes;
    for (;;) {
        const size_t p = had_.find(kPacket.substr(0, 4));
        if (p == std::string::npos) {
            // (A line it says of itself; the start of a packet may be its end.)
            if (had_.size() > 3) had_.erase(0, had_.size() - 3);
            return;
        }
        had_.erase(0, p);
        if (had_.size() < 12) return;
        const size_t writes = static_cast<u8>(had_[10]), reads = static_cast<u8>(had_[11]);
        const size_t all = 12 + (writes ? 4 + 4 * writes : 0) + (reads ? 4 + 4 * reads : 0);
        if (had_.size() < all) return;
        for (size_t i = 0; i < writes && !done(); ++i) {
            words_[at_++].value = get32(had_, 16 + 4 * i);
            skip();
        }
        had_.erase(0, all);
    }
}

// ---------------------------------------------------------------- a command

std::string bridge_command(const BusBridge& b, const BusWord& w, std::string* why) {
    std::string c = w.write ? b.write : b.read;
    if (c.empty()) return *why = std::string("the bridge has no \"") + (w.write ? "write" : "read") + "\" command (.blit/registers.json)", std::string();
    for (const auto& [key, v] : {std::pair<std::string_view, std::string>{"{addr}", "0x" + hex(w.address, 8)}, {"{value}", "0x" + hex(w.value, 8)}})
        for (size_t at = 0; (at = c.find(key, at)) != std::string::npos; at += v.size()) c.replace(at, key.size(), v);
    return c;
}

bool bridge_command_read(std::string_view out, u32* value) {
    // (The last number: "0x40000000: 0x00000013", "40000000 deadbeef"; in hex
    // with or without its 0x, but no word that only looks like one: "bad".)
    size_t end = out.size();
    while (end > 0) {
        while (end > 0 && !std::isalnum(static_cast<unsigned char>(out[end - 1]))) --end;
        size_t at = end;
        while (at > 0 && std::isalnum(static_cast<unsigned char>(out[at - 1]))) --at;
        std::string_view w = out.substr(at, end - at);
        const bool sure = !w.empty() && (std::isdigit(static_cast<unsigned char>(w[0])) || w.size() == 8);
        if (w.starts_with("0x") || w.starts_with("0X")) w.remove_prefix(2);
        if (u64 v = 0; sure && hex_read(w, &v) && v <= 0xffffffff) return *value = static_cast<u32>(v), true;
        end = at;
    }
    return false;
}

// ---------------------------------------------------------------- a register in words

std::vector<BusWord> reg_bus_reads(const SvdRegister& r) {
    std::vector<BusWord> out;
    for (u64 a = r.address & ~u64{3}; a < r.address + bytes_of(r); a += 4) out.push_back({a, 0, false});
    return out;
}

bool reg_from_bus(const SvdRegister& r, const std::map<u64, u32>& held, u64* value) {
    *value = 0;
    for (u64 b = 0; b < std::min<u64>(bytes_of(r), 8); ++b) {
        const u64 at = r.address + b;
        const auto it = held.find(at & ~u64{3});
        if (it == held.end()) return false;
        *value |= u64{it->second >> (8 * (at & 3)) & 0xff} << (8 * b);
    }
    if (r.size < 64) *value &= (u64{1} << r.size) - 1;
    return true;
}

namespace {

// The other registers with a byte in the words it is in.
std::vector<const SvdRegister*> beside(const SvdPeripheral& p, const SvdRegister& r) {
    const u64 from = r.address & ~u64{3}, to = (r.address + bytes_of(r) + 3) & ~u64{3};
    std::vector<const SvdRegister*> out;
    for (const SvdRegister& o : p.registers)
        if (o.address < to && o.address + bytes_of(o) > from && (o.address + bytes_of(o) <= r.address || o.address >= r.address + bytes_of(r))) out.push_back(&o);
    return out;
}

}  // namespace

bool reg_bus_shares(const SvdPeripheral& p, const SvdRegister& r) { return !beside(p, r).empty(); }

bool reg_bus_writes(const SvdPeripheral& p, const SvdRegister& r, u64 value, const std::map<u64, u32>& held, std::vector<BusWord>* out, std::string* why) {
    out->clear();
    if (bytes_of(r) > 8) return *why = r.name + " is wider than 64 bits", false;
    const std::vector<const SvdRegister*> others = beside(p, r);
    for (const SvdRegister* o : others) {
        std::string no;
        const bool plain = !o->read_clears && o->access != "write-only" && o->modified.empty() && std::ranges::all_of(o->fields, [](const SvdField& f) { return f.modified.empty(); });
        if (!plain && svd_writable(*o, nullptr, &no)) return *why = "the bridge writes 32 bits at a time, and " + o->name + " in the same word would be changed", false;
    }
    if (r.size < 64) value &= (u64{1} << r.size) - 1;
    for (u64 a = r.address & ~u64{3}; a < r.address + bytes_of(r); a += 4) {
        u32 w = 0;
        if (!others.empty()) {
            const auto it = held.find(a);
            if (it == held.end()) return *why = "what else is in its word was not read", false;
            w = it->second;
        }
        for (u64 b = 0; b < 4; ++b) {
            if (a + b < r.address || a + b >= r.address + bytes_of(r)) continue;
            const u32 shift = static_cast<u32>(8 * b);
            w = (w & ~(u32{0xff} << shift)) | static_cast<u32>(value >> (8 * (a + b - r.address)) & 0xff) << shift;
        }
        out->push_back({a, w, true});
    }
    return true;
}

}  // namespace blit
