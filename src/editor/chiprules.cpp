// The chips' descriptions chipdesc.hpp works from: blit's own (kBuiltIn),
// and the reading of their JSON, a project's .blit/chip.json too.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "chipdesc.hpp"
#include "json.hpp"

namespace blit {

namespace {

// From the architectures' manuals (Armv6-M, Armv7-M and Armv8-M's, the
// RISC-V PLIC's and privileged architecture's, Smepmp's truth table), and
// the DMA engines' descriptors as the chips' reference manuals and drivers
// have them; registers as the SVDs name them.
constexpr const char* kBuiltIn = R"json({
"interrupts": [
{ "name": "Arm NVIC",
  "registers": { "nvic": "NVIC" },
  "let": {
    "split": "@0xE000ED0C[10:8] + 1",
    "unused": "priority_bits ? 8 - priority_bits : 0",
    "cut": "split > unused ? split : unused" },
  "first": "0", "end": "32 * (@0xE000E004[3:0] + 1)",
  "enabled": "@(0xE000E100 + n / 32 * 4)[n % 32]",
  "pending": "@(0xE000E200 + n / 32 * 4)[n % 32]",
  "active": "@(0xE000E300 + n / 32 * 4)[n % 32]",
  "set": "@(0xE000E400 + n / 4 * 4)[n % 4 * 8 + 7 : n % 4 * 8]",
  "priority": "set >> unused",
  "level": "set >> cut",
  "order": "(set & (1 << cut) - 1) >> unused",
  "urgent": "low",
  "held": [ { "if": "has($basepri) && $basepri && set >= $basepri", "say": "BASEPRI holds it back" } ],
  "notes": [
    { "if": "cut > unused && cut < 8", "say": "{1 << 8 - cut} levels that interrupt one another, {1 << cut - unused} orders within each" },
    { "if": "cut == unused", "say": "{1 << 8 - cut} levels that interrupt one another" },
    { "if": "cut == 8", "say": "None interrupts another: one level, {1 << cut - unused} orders within it" },
    { "say": "(AIRCR.PRIGROUP is {split - 1})" },
    { "if": "has($primask) && $primask[0]", "say": "PRIMASK is set: only NMI and HardFault are taken now" },
    { "if": "has($faultmask) && $faultmask[0]", "say": "FAULTMASK is set: only NMI is taken now" } ],
  "fixed": [
    { "name": "NMI", "number": -14, "level": "-2", "priority": "0", "pending": "@0xE000ED04[31]" },
    { "name": "HardFault", "number": -13, "level": "-1", "priority": "0" },
    { "name": "MemManage", "number": -12, "enabled": "@0xE000ED24[16]", "active": "@0xE000ED24[0]", "pending": "@0xE000ED24[13]", "set": "@0xE000ED18[7:0]" },
    { "name": "BusFault", "number": -11, "enabled": "@0xE000ED24[17]", "active": "@0xE000ED24[1]", "pending": "@0xE000ED24[14]", "set": "@0xE000ED18[15:8]" },
    { "name": "UsageFault", "number": -10, "enabled": "@0xE000ED24[18]", "active": "@0xE000ED24[3]", "pending": "@0xE000ED24[12]", "set": "@0xE000ED18[23:16]" },
    { "name": "SVCall", "number": -5, "active": "@0xE000ED24[7]", "pending": "@0xE000ED24[15]", "set": "@0xE000ED1C[31:24]" },
    { "name": "PendSV", "number": -2, "active": "@0xE000ED24[10]", "pending": "@0xE000ED04[28]", "set": "@0xE000ED20[23:16]" },
    { "name": "SysTick", "number": -1, "active": "@0xE000ED24[11]", "pending": "@0xE000ED04[26]", "set": "@0xE000ED20[31:24]" } ] },
{ "name": "RISC-V PLIC",
  "registers": { "plic": "PLIC|PLIC0" },
  "each": { "most": 64, "if": "t == 0 || known(plic + 0x200000 + 0x1000 * t)", "name": "context {t}" },
  "let": { "threshold": "@(plic + 0x200000 + 0x1000 * t)" },
  "first": "1", "end": "irqs ? irqs : 32",
  "enabled": "@(plic + 0x2000 + 0x80 * t + n / 32 * 4)[n % 32]",
  "pending": "@(plic + 0x1000 + n / 32 * 4)[n % 32]",
  "set": "@(plic + 4 * n)",
  "priority": "set", "level": "set", "never": "set == 0",
  "urgent": "high",
  "nests": "its handler sets mstatus.MIE again with the threshold at its priority",
  "held": [ { "if": "set <= threshold", "say": "the threshold ({threshold}) holds it back" } ],
  "notes": [
    { "say": "the threshold is {threshold}: those above it are let through" },
    { "if": "has($mie) && !$mie[11]", "say": "mie.MEIE is 0: machine mode takes none of the PLIC's now" },
    { "if": "has($mstatus) && !$mstatus[3]", "say": "mstatus.MIE is 0: machine mode takes no interrupt now" },
    { "say": "the timer's and the software interrupt do not go through the PLIC:" },
    { "say": "one of its own is taken before them" } ] }
],
"protection": [
{ "name": "Arm MPU (v6-M, v7-M)",
  "registers": { "nvic": "NVIC" },
  "if": "@0xE000ED50[7:4] != 4",
  "let": {
    "ctrl": "@0xE000ED94", "rbar": "@0xE000ED9C", "rasr": "@0xE000EDA0",
    "run": "rasr[28] ? 0 : x",
    "type": "rasr[21:19] << 2 | rasr[17:16]" },
  "on": "ctrl[0]", "count": "@0xE000ED90[15:8]",
  "select": { "register": "0xE000ED98", "shows": ["0xE000ED9C", "0xE000EDA0"] },
  "region": "rasr[0]",
  "start": "rbar & ~((2 << rasr[5:1]) - 1)", "size": "2 << rasr[5:1]",
  "parts": "rasr[5:1] >= 7 ? 8 : 1", "off": "rasr[5:1] >= 7 ? rasr[15:8] : 0",
  "wins": "last",
  "access": {
    "privileged": "pick(rasr[26:24], 0, r | w | run, r | w | run, r | w | run, 0, r | run, r | run, r | run)",
    "user": "pick(rasr[26:24], 0, 0, r | run, r | w | run, 0, 0, r | run, r | run)" },
  "says": [
    { "if": "type == 0", "say": "strongly ordered" }, { "if": "type == 1 || type == 8", "say": "device" },
    { "if": "type == 2", "say": "write-through" }, { "if": "type == 3", "say": "write-back" }, { "if": "type == 4", "say": "not cached" },
    { "if": "type == 7", "say": "write-back, write-allocate" }, { "if": "type >= 16", "say": "cached (TEX {type >> 2}, C {rasr[17]}, B {rasr[16]})" },
    { "if": "rasr[18]", "say": "shareable" } ],
  "notes": [
    { "if": "ctrl[0] && !ctrl[1]", "say": "it is off in HardFault and NMI (HFNMIENA is 0)" } ],
  "spans": [
    { "name": "default map: code and SRAM", "start": "0", "size": "0x40000000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w | x : 0", "user": "ctrl[0] ? 0 : r | w | x" } },
    { "name": "default map: peripherals", "start": "0x40000000", "size": "0x20000000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w : 0", "user": "ctrl[0] ? 0 : r | w" } },
    { "name": "default map: external RAM", "start": "0x60000000", "size": "0x40000000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w | x : 0", "user": "ctrl[0] ? 0 : r | w | x" } },
    { "name": "default map: external devices", "start": "0xA0000000", "size": "0x40000000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w : 0", "user": "ctrl[0] ? 0 : r | w" } },
    { "name": "the core's own registers", "start": "0xE0000000", "size": "0x100000", "over": true, "access": { "privileged": "r | w", "user": "0" } },
    { "name": "default map: the vendor's", "start": "0xE0100000", "size": "0x1FF00000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w : 0", "user": "ctrl[0] ? 0 : r | w" } } ] },
{ "name": "Arm MPU (v8-M)",
  "registers": { "nvic": "NVIC" },
  "if": "@0xE000ED50[7:4] == 4",
  "let": {
    "ctrl": "@0xE000ED94", "rbar": "@0xE000ED9C", "rlar": "@0xE000EDA0",
    "attr": "@(0xE000EDC0 + 4 * rlar[3])[rlar[2:1] * 8 + 7 : rlar[2:1] * 8]" },
  "on": "ctrl[0]", "count": "@0xE000ED90[15:8]",
  "select": { "register": "0xE000ED98", "shows": ["0xE000ED9C", "0xE000EDA0"] },
  "region": "rlar[0]",
  "start": "rbar & ~0x1F", "size": "(rlar | 0x1F) + 1 - start",
  "wins": "none",
  "access": {
    "privileged": "r | (rbar[2] ? 0 : w) | (rbar[0] || rlar[4] ? 0 : x)",
    "user": "rbar[1] ? r | (rbar[2] ? 0 : w) | (rbar[0] ? 0 : x) : 0" },
  "says": [
    { "if": "attr < 16", "say": "device" }, { "if": "attr == 0x44", "say": "not cached" }, { "if": "attr >= 16 && attr != 0x44", "say": "cached" },
    { "if": "rbar[4:3] == 2", "say": "outer shareable" }, { "if": "rbar[4:3] == 3", "say": "inner shareable" } ],
  "notes": [
    { "if": "ctrl[0] && !ctrl[1]", "say": "it is off in HardFault and NMI (HFNMIENA is 0)" },
    { "say": "with TrustZone, this is the MPU of the state it is stopped in: the other has its own" } ],
  "spans": [
    { "name": "default map: code and SRAM", "start": "0", "size": "0x40000000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w | x : 0", "user": "ctrl[0] ? 0 : r | w | x" } },
    { "name": "default map: peripherals", "start": "0x40000000", "size": "0x20000000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w : 0", "user": "ctrl[0] ? 0 : r | w" } },
    { "name": "default map: external RAM", "start": "0x60000000", "size": "0x40000000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w | x : 0", "user": "ctrl[0] ? 0 : r | w | x" } },
    { "name": "default map: external devices", "start": "0xA0000000", "size": "0x40000000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w : 0", "user": "ctrl[0] ? 0 : r | w" } },
    { "name": "the core's own registers", "start": "0xE0000000", "size": "0x100000", "over": true, "access": { "privileged": "r | w", "user": "0" } },
    { "name": "default map: the vendor's", "start": "0xE0100000", "size": "0x1FF00000", "access": { "privileged": "!ctrl[0] || ctrl[2] ? r | w : 0", "user": "ctrl[0] ? 0 : r | w" } } ] },
{ "name": "RISC-V PMP",
  "if": "has($pmpcfg0)",
  "let": {
    "cfg": "$pmpcfg{n / (word / 8) * (word / 32)}[n % (word / 8) * 8 + 7 : n % (word / 8) * 8]",
    "addr": "$pmpaddr{n}",
    "mode": "cfg[4:3]",
    "rwx": "(cfg[0] ? r : 0) | (cfg[1] ? w : 0) | (cfg[2] ? x : 0)",
    "lrwx": "cfg[7] << 3 | cfg[0] << 2 | cfg[1] << 1 | cfg[2]",
    "mml": "has($mseccfg) && $mseccfg[0]", "mmwp": "has($mseccfg) && $mseccfg[1]" },
  "on": "1", "count": "has($pmpaddr16) ? 64 : 16", "space": "word == 64 ? 56 : 32",
  "region": "mode != 0",
  "start": "mode == 1 ? (n ? $pmpaddr{n - 1} << 2 : 0) : mode == 2 ? addr << 2 : (addr & addr + 1) << 2",
  "size": "mode == 1 ? (addr << 2 > start ? (addr << 2) - start : 0) : mode == 2 ? 4 : (addr ^ addr + 1) + 1 << 2",
  "wins": "first",
  "access": {
    "machine": "mml ? pick(lrwx, 0, 0, r | w, r | w, 0, 0, 0, 0, 0, x, x, r | x, r, r | x, r | w, r) : cfg[7] ? rwx : r | w | x",
    "user": "mml ? pick(lrwx, 0, x, r, r | w, r, r | x, r | w, r | w | x, 0, 0, x, x, 0, 0, 0, r) : rwx" },
  "says": [
    { "if": "cfg[7] && !mml", "say": "locked until reset, for machine mode too" }, { "if": "cfg[7] && mml", "say": "locked, machine mode's" },
    { "if": "!mml && cfg[1] && !cfg[0]", "say": "a reserved setting: written but not read" } ],
  "notes": [
    { "if": "mml", "say": "mseccfg.MML is set: a locked region is machine mode's, one that is not is user mode's" },
    { "if": "has($misa) && $misa && !$misa[20]", "say": "this hart has no user mode: only machine mode runs on it" } ],
  "spans": [
    { "name": "no region", "start": "0", "size": "1 << (word == 64 ? 56 : 32)", "access": { "machine": "mmwp ? 0 : mml ? r | w : r | w | x", "user": "0" } } ] }
],
"rings": [
{ "name": "Ethernet receive, DesignWare MAC (STM32F1 to F7, CH32, ESP32)", "direction": "receive",
  "registers": { "list": "Ethernet_DMA.DMARDLAR|EMAC_DMA.DMARXBASEADDR", "mode?": "Ethernet_DMA.DMABMR|EMAC_DMA.DMABUSMODE", "current?": "Ethernet_DMA.DMACHRDR|EMAC_DMA.DMARXCURRDESC" },
  "head": "@list", "now": "@current", "size": "has(@mode) && @mode[7] ? 32 : 16",
  "owner": "@at[31]", "buffer": "@(at + 8)", "length": "@at[31] ? @(at + 4)[12:0] : @at[29:16]",
  "next": "@(at + 4)[14] ? @(at + 12) : @(at + 4)[15] ? head : at + size + (has(@mode) ? 4 * @mode[6:2] : 0)",
  "says": [ { "if": "!@at[31] && @at[9]", "say": "first" }, { "if": "!@at[31] && @at[8]", "say": "last" }, { "if": "!@at[31] && @at[15]", "say": "error" } ] },
{ "name": "Ethernet transmit, DesignWare MAC (STM32F1 to F7, CH32, ESP32)", "direction": "transmit",
  "registers": { "list": "Ethernet_DMA.DMATDLAR|EMAC_DMA.DMATXBASEADDR", "mode?": "Ethernet_DMA.DMABMR|EMAC_DMA.DMABUSMODE", "current?": "Ethernet_DMA.DMACHTDR|EMAC_DMA.DMATXCURRDESC" },
  "head": "@list", "now": "@current", "size": "has(@mode) && @mode[7] ? 32 : 16",
  "owner": "@at[31]", "buffer": "@(at + 8)", "length": "@(at + 4)[12:0]",
  "next": "@at[20] ? @(at + 12) : @at[21] ? head : at + size + (has(@mode) ? 4 * @mode[6:2] : 0)",
  "says": [ { "if": "@at[28]", "say": "first" }, { "if": "@at[29]", "say": "last" }, { "if": "!@at[31] && @at[15]", "say": "error" } ] },
{ "name": "Ethernet receive, DesignWare QoS MAC (STM32H5, H7)", "direction": "receive",
  "registers": { "list": "Ethernet_DMA.DMACRxDLAR", "last": "Ethernet_DMA.DMACRxRLR", "mode": "Ethernet_DMA.DMACCR", "current?": "Ethernet_DMA.DMACCARxDR" },
  "head": "@list", "now": "@current", "size": "16 + 4 * @mode[20:18]", "count": "@last[9:0] + 1",
  "owner": "@(at + 12)[31]", "buffer": "@at", "length": "@(at + 12)[14:0]", "next": "i == @last[9:0] ? head : at + size",
  "says": [ { "if": "!@(at + 12)[31] && @(at + 12)[29]", "say": "first" }, { "if": "!@(at + 12)[31] && @(at + 12)[28]", "say": "last" }, { "if": "!@(at + 12)[31] && @(at + 12)[15]", "say": "error" },
            { "if": "!@(at + 12)[31]", "say": "the buffer's address is written over once it is used" } ] },
{ "name": "Ethernet transmit, DesignWare QoS MAC (STM32H5, H7)", "direction": "transmit",
  "registers": { "list": "Ethernet_DMA.DMACTxDLAR", "last": "Ethernet_DMA.DMACTxRLR", "mode": "Ethernet_DMA.DMACCR", "current?": "Ethernet_DMA.DMACCATxDR" },
  "head": "@list", "now": "@current", "size": "16 + 4 * @mode[20:18]", "count": "@last[9:0] + 1",
  "owner": "@(at + 12)[31]", "buffer": "@at", "length": "@(at + 8)[13:0]", "next": "i == @last[9:0] ? head : at + size",
  "says": [ { "if": "@(at + 12)[29]", "say": "first" }, { "if": "@(at + 12)[28]", "say": "last" }, { "if": "!@(at + 12)[31] && @(at + 12)[15]", "say": "error" } ] },
{ "name": "Ethernet receive, Cadence GEM (SAM E5x and E70, Zynq, PolarFire SoC)", "direction": "receive",
  "registers": { "current": "GMAC.RBQB" },
  "now": "@current", "size": "8",
  "owner": "!@at[0]", "buffer": "@at & ~3", "length": "@(at + 4)[12:0]", "next": "@at[1] ? head : at + 8",
  "says": [ { "if": "@at[0] && @(at + 4)[14]", "say": "first" }, { "if": "@at[0] && @(at + 4)[15]", "say": "last" } ] },
{ "name": "Ethernet transmit, Cadence GEM (SAM E5x and E70, Zynq, PolarFire SoC)", "direction": "transmit",
  "registers": { "current": "GMAC.TBQB" },
  "now": "@current", "size": "8",
  "owner": "!@(at + 4)[31]", "buffer": "@at", "length": "@(at + 4)[13:0]", "next": "@(at + 4)[30] ? head : at + 8",
  "says": [ { "if": "@(at + 4)[15]", "say": "last" }, { "if": "@(at + 4)[29]", "say": "error: too many retries" } ] },
{ "name": "Ethernet receive, NXP ENET (Kinetis, i.MX RT)", "direction": "receive",
  "registers": { "list": "ENET.RDSR|ENET1.RDSR", "mode": "ENET.ECR|ENET1.ECR" },
  "head": "@list & ~7", "size": "@mode[4] ? 32 : 8",
  "owner": "@at[31]", "buffer": "@(at + 4)", "length": "@at[15:0]", "next": "@at[29] ? head : at + size",
  "says": [ { "if": "!@at[31] && @at[27]", "say": "last" } ] },
{ "name": "Ethernet transmit, NXP ENET (Kinetis, i.MX RT)", "direction": "transmit",
  "registers": { "list": "ENET.TDSR|ENET1.TDSR", "mode": "ENET.ECR|ENET1.ECR" },
  "head": "@list & ~7", "size": "@mode[4] ? 32 : 8",
  "owner": "@at[31]", "buffer": "@(at + 4)", "length": "@at[15:0]", "next": "@at[29] ? head : at + size",
  "says": [ { "if": "@at[27]", "say": "last" } ] },
{ "name": "GDMA receive (ESP32-S3, C3, C6, H2)", "direction": "receive",
  "registers": { "link": "DMA.IN_LINK_CH0", "at0": "DMA.IN_DSCR_CH0" },
  "each": { "most": 5, "if": "known(link + 0xC0 * t)", "name": "channel {t}" },
  "let": { "now_at": "@(at0 + 0xC0 * t)", "was_at": "@(at0 + 0xC0 * t + 4)", "high": "(now_at ? now_at : was_at ? was_at : at0 < 0x60080000 ? 0x3FC00000 : 0x40800000) & ~0xFFFFF" },
  "head": "now_at || was_at || @(link + 0xC0 * t)[19:0] ? high | @(link + 0xC0 * t)[19:0] : 0", "now": "now_at", "size": "12",
  "owner": "@at[31]", "buffer": "@(at + 4)", "length": "@at[31] ? @at[11:0] : @at[23:12]", "next": "@(at + 8)",
  "says": [ { "if": "@at[30]", "say": "last" }, { "if": "@at[28]", "say": "error" } ] },
{ "name": "GDMA transmit (ESP32-S3, C3, C6, H2)", "direction": "transmit",
  "registers": { "link": "DMA.OUT_LINK_CH0", "at0": "DMA.OUT_DSCR_CH0" },
  "each": { "most": 5, "if": "known(link + 0xC0 * t)", "name": "channel {t}" },
  "let": { "now_at": "@(at0 + 0xC0 * t)", "was_at": "@(at0 + 0xC0 * t + 4)", "high": "(now_at ? now_at : was_at ? was_at : at0 < 0x60080000 ? 0x3FC00000 : 0x40800000) & ~0xFFFFF" },
  "head": "now_at || was_at || @(link + 0xC0 * t)[19:0] ? high | @(link + 0xC0 * t)[19:0] : 0", "now": "now_at", "size": "12",
  "owner": "@at[31]", "buffer": "@(at + 4)", "length": "@at[23:12]", "next": "@(at + 8)",
  "says": [ { "if": "@at[30]", "say": "last" } ] }
] })json";

// Each kind's expressions: those it must have, those it may, and the
// names they are given beside the rule's own.
struct Keys {
    const char* list;
    std::vector<std::string_view> must, may, given;
};
const Keys& keys_of(ChipRule::Kind k) {
    static const Keys kKeys[] = {
        {"interrupts", {"end", "enabled", "set", "level"}, {"first", "pending", "active", "priority", "order", "never"}, {"n"}},
        {"protection", {"on", "count", "region", "start", "size"}, {"space", "parts", "off"}, {"n", "start"}},
        {"rings", {"size", "owner", "next"}, {"head", "now", "count", "buffer", "length"}, {"i", "at", "head", "size"}},
    };
    return kKeys[k];
}

std::vector<std::string> split_at(std::string_view s, char at) {
    std::vector<std::string> out;
    for (size_t i = 0; i <= s.size();) {
        const size_t e = std::min(s.find(at, i), s.size());
        if (e > i) out.emplace_back(s.substr(i, e - i));
        i = e + 1;
    }
    return out;
}

// A rule read piece by piece, its first mistake kept.
struct RuleReader {
    ChipRule& r;
    std::string what;
    std::string why{};
    std::vector<std::string> names{};  // those an expression may use

    bool ok() const { return why.empty(); }
    void fail(const std::string& w) {
        if (why.empty()) why = what + ": " + w;
    }
    void used(const std::vector<std::string>& by, std::string_view key) {
        for (const std::string& n : by)
            if (std::ranges::find(names, n) == names.end()) fail("\"" + std::string(key) + "\" uses \"" + n + "\", which is not told");
    }
    // An expression, or a number written as one ("": none there).
    ChipExpr expr(json::Value v, std::string_view key) {
        ChipExpr e;
        std::string w;
        if (!v.exists()) return e;
        const std::string text = v.is_number() ? std::to_string(v.integer()) : std::string(v.str());
        if (!e.parse(text, &w)) fail("\"" + std::string(key) + "\" is " + w);
        used(e.names(), key);
        return e;
    }
    ChipWords words(json::Value v, std::string_view key) {
        ChipWords s;
        std::string w;
        if (!s.parse(v.str(), &w)) fail("\"" + std::string(key) + "\" is " + w);
        used(s.names(), key);
        return s;
    }
    std::vector<ChipNote> notes(json::Value list, std::string_view key) {
        std::vector<ChipNote> out;
        for (const json::Value v : list) {
            out.push_back({expr(v["if"], key), words(v["say"], key)});
            if (out.back().say.empty()) fail("one of its \"" + std::string(key) + "\" has nothing to \"say\"");
        }
        return out;
    }
    void exprs(json::Value v, const std::vector<std::string_view>& keys, std::map<std::string, ChipExpr, std::less<>>* out) {
        for (const std::string_view k : keys)
            if (ChipExpr e = expr(v[k], k); !e.empty()) out->emplace(k, std::move(e));
    }
    void access(json::Value v, std::vector<std::pair<std::string, ChipExpr>>* out) {
        for (const json::Value m : v) out->emplace_back(m.key(), expr(m, m.key()));
    }

    void read(json::Value v) {
        const Keys& keys = keys_of(r.kind);
        names = {"t", "word", "irqs", "priority_bits", "r", "w", "x"};
        for (const std::string_view g : keys.given) names.emplace_back(g);
        for (const json::Value m : v["registers"]) {
            ChipRule::Register reg{std::string(m.key()), split_at(m.str(), '|'), false};
            if (reg.name.ends_with("?")) reg.name.pop_back(), reg.optional = true;
            if (reg.at.empty()) fail("its register \"" + reg.name + "\" is not told");
            names.push_back(reg.name);
            r.registers.push_back(std::move(reg));
        }
        // (What each is made of comes before it: none can go round in a ring.)
        for (const json::Value m : v["let"]) {
            r.let.emplace_back(m.key(), expr(m, m.key()));
            names.emplace_back(m.key());
        }
        if (r.kind == ChipRule::kInterrupts) names.insert(names.end(), {"set"});
        r.is.emplace("if", expr(v["if"], "if"));
        if (r.is.find("if")->second.empty()) r.is.clear();
        exprs(v, keys.must, &r.is), exprs(v, keys.may, &r.is);
        for (const std::string_view k : keys.must)
            if (ok() && !r.is.contains(k)) fail("it needs \"" + std::string(k) + "\"");
        if (const json::Value e = v["each"]; e.exists()) {
            r.most = static_cast<u32>(std::clamp<i64>(e["most"].integer(1), 1, 256));
            r.each = expr(e["if"], "each"), r.each_name = words(e["name"], "each");
        }
        r.notes = notes(v["notes"], "notes"), r.says = notes(v["says"], "says"), r.held = notes(v["held"], "held");
        if (r.kind == ChipRule::kInterrupts) interrupts(v);
        if (r.kind == ChipRule::kProtection) protection(v);
        if (r.kind == ChipRule::kRing) {
            const std::string_view d = v["direction"].str();
            if (d != "receive" && d != "transmit") fail("its \"direction\" is \"receive\" or \"transmit\"");
            r.transmit = d == "transmit";
            if (v["hardware"].is_string()) r.hardware = std::string(v["hardware"].str());
            if (v["software"].is_string()) r.software = std::string(v["software"].str());
        }
    }
    void interrupts(json::Value v) {
        const std::string_view urgent = v["urgent"].str();
        if (urgent != "low" && urgent != "high") fail("its \"urgent\" is \"low\" or \"high\": which level is the more urgent");
        r.high_first = urgent == "high";
        r.nests = std::string(v["nests"].str());
        for (const json::Value f : v["fixed"]) {
            ChipRule::Fixed x;
            x.name = std::string(f["name"].str()), x.number = f["number"].integer();
            exprs(f, {"enabled", "pending", "active", "set", "priority", "level", "order"}, &x.is);
            if (x.name.empty() || (!x.is.contains("set") && !x.is.contains("level"))) fail("one of its \"fixed\" has no \"name\", or neither \"set\" nor \"level\"");
            r.fixed.push_back(std::move(x));
        }
    }
    void protection(json::Value v) {
        const std::string_view wins = v["wins"].str();
        if (wins != "last" && wins != "first" && wins != "none") fail("its \"wins\" is \"last\", \"first\" or \"none\": which of two regions that overlap decides");
        r.wins = wins == "first" ? ChipRule::kFirst : wins == "none" ? ChipRule::kNone : ChipRule::kLast;
        if (const json::Value s = v["select"]; s.exists()) {
            r.select = expr(s["register"], "select");
            for (const json::Value a : s["shows"]) r.shows.push_back(expr(a, "shows"));
            if (r.select.empty() || r.shows.empty()) fail("its \"select\" needs a \"register\" and what it \"shows\"");
        }
        access(v["access"], &r.access);
        if (r.access.empty()) fail("it needs \"access\": what each mode may do");
        for (const json::Value s : v["spans"]) {
            ChipRule::Span p{std::string(s["name"].str()), expr(s["start"], "start"), expr(s["size"], "size"), s["over"].boolean(), {}};
            for (const auto& [mode, e] : r.access) p.access.push_back(expr(s["access"][mode], mode));
            if (p.start.empty() || p.size.empty() || std::ranges::any_of(p.access, [](const ChipExpr& e) { return e.empty(); })) fail("its span \"" + p.name + "\" needs \"start\", \"size\" and each mode's \"access\"");
            r.spans.push_back(std::move(p));
        }
    }
};

}  // namespace

bool chip_rules_read(const std::string& text, std::vector<ChipRule>* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(text)) return *why = "not JSON: " + doc.error_where(), false;
    std::vector<ChipRule> got;
    for (const ChipRule::Kind kind : {ChipRule::kInterrupts, ChipRule::kProtection, ChipRule::kRing}) {
        size_t at = 0;
        for (const json::Value v : doc.root()[keys_of(kind).list]) {
            ChipRule r;
            r.kind = kind, r.name = std::string(v["name"].str()), ++at;
            RuleReader reader{r, r.name.empty() ? std::string(keys_of(kind).list) + " " + std::to_string(at) : "\"" + r.name + "\""};
            if (r.name.empty()) reader.fail("it has no \"name\"");
            reader.read(v);
            if (!reader.ok()) return *why = reader.why, false;
            got.push_back(std::move(r));
        }
    }
    out->insert(out->end(), std::make_move_iterator(got.begin()), std::make_move_iterator(got.end()));
    return true;
}

const std::vector<ChipRule>& chip_rules() {
    static const std::vector<ChipRule> rules = [] {
        std::vector<ChipRule> r;
        std::string why;
        if (!chip_rules_read(kBuiltIn, &r, &why)) std::fprintf(stderr, "blit: its chips' descriptions: %s\n", why.c_str());
        return r;
    }();
    return rules;
}

}  // namespace blit
