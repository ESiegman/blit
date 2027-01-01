#pragma once
// Embedded helpers that know no window (appemb.cpp draws them):
//
//   - a serial port's binary frames: a frame's layout (start bytes, typed
//     fields with their byte order, a length field, a CRC) as
//     .blit/serial.json describes it, the frames found in what comes, each
//     a row of named values; and the send macros' bytes ("\x01", "\r\n",
//     or hex: "AA 55 01");
//   - an STM32H7's DMA buffers checked against where they are (DTCM, which
//     DMA1 and DMA2 cannot reach; SRAM4, the only RAM BDMA can), and
//     against the data cache: a buffer in cacheable RAM that is not in a
//     non-cacheable MPU region (HAL_MPU_ConfigRegion's, read from the
//     sources) and not 32-byte aligned and sized;
//   - the Linux udev rules that give probes and serial adapters to their
//     users, and the groups a serial port wants;
//   - an STM32H7's clock tree from a CubeMX project's RCC settings, or from
//     its RCC registers read from the board; a GPIO port's registers as a
//     line for each pin; DWT's cycle counter's registers and its count in
//     words.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Svd;  // (svd.hpp)

namespace json {
class Value;
}

// ---- serial frames

struct FrameField {
    std::string name;
    char kind = 'u';     // 'u' unsigned, 'i' signed, 'f' float, 'b' bytes (hex), 's' skipped, 'c' text
    u32 size = 1;        // bytes (0 with rest: what is left before the CRC)
    bool big = false;    // big-endian
    bool rest = false;
    bool length = false; // this field counts the bytes after it, up to the CRC (plus `adjust`)
    i64 adjust = 0;
    double scale = 1;    // (a number: shown times this)
};

// A checksum: a CRC by its polynomial, first value, bit order and last XOR
// (the usual way to write one down), or a sum of the bytes.
struct CrcKind {
    std::string name;
    u32 bits = 0;  // 8, 16, 24 or 32 (0: none)
    u32 poly = 0, init = 0, xorout = 0;
    bool reflect = false;
    enum How : u8 { kCrc, kSum, kXor } how = kCrc;  // (kSum: xorout then added, so 0xFF and init 1 is the two's complement)
    u32 size() const { return bits / 8; }
};
// Those with a name ("crc16-modbus"), a row each.
const std::vector<CrcKind>& crc_kinds();
u32 crc_of(const CrcKind& kind, std::string_view bytes);

struct FrameSpec {
    std::string name;
    std::string start;           // the bytes a frame starts with
    std::vector<FrameField> fields;
    CrcKind crc;                 // (of 0 bits: none)
    bool crc_big = false;        // its byte order in the frame
    bool crc_with_start = false; // it covers the start bytes too (else from just after them)
    u32 most = 1024;             // a frame longer than this is none (resynchronised); more by itself for fields that take more
};

// A decoder of .blit/serial.json's "decoders" object, by its name; false
// (why) when it is not one. (apart: its link keeps frames apart, as CAN and
// SPI do, so it needs neither start bytes nor a length to be found by.)
bool frame_spec_read(const json::Value& v, const std::string& name, FrameSpec* out, std::string* why, bool apart = false);
// A CRC of the kind with that name (0: there is none).
u32 frame_crc(std::string_view kind, std::string_view bytes);

struct FrameRow {
    u64 ns = 0;
    std::vector<std::pair<std::string, std::string>> fields;
    std::string raw;     // the frame's bytes
    bool crc_ok = true;
};

// The frames in a stream of bytes, taken as they come (fed chunk by
// chunk): bytes before a start are skipped; a frame whose CRC is wrong is
// a row all the same, marked, and the search goes on a byte after its
// start (it may have been no frame).
class FrameDecoder {
public:
    explicit FrameDecoder(FrameSpec spec) : spec_(std::move(spec)) {}
    void feed(std::string_view bytes, u64 ns, std::vector<FrameRow>* out);
    const FrameSpec& spec() const { return spec_; }
    u64 skipped() const { return skipped_; }

private:
    // A frame's length at the start of buf_ (0: not all of it here yet; -1: not one)
    i64 frame_length() const;
    FrameSpec spec_;
    std::string buf_;
    u64 skipped_ = 0;
};

// A row as the monitor shows it: "telemetry  id=3 temp=21.5 crc ok".
std::string frame_row_words(const std::string& name, const FrameRow& r);
// A field's bytes as words (its kind, order and scale).
std::string frame_value(const FrameField& f, std::string_view bytes);
u64 bytes_value(std::string_view bytes, bool big);  // (up to 8 of them, as a number)
// Hex digits, with spaces, commas or colons between them or not ("AA 55").
bool hex_bytes(std::string_view text, std::string* out);

// A macro's text as bytes: escapes \xNN, \r, \n, \t, \0, \\; or, starting
// "hex:", pairs of hex digits (spaces between them or not).
bool macro_bytes(std::string_view text, std::string* out, std::string* why);

// ---- STM32H7 DMA, caches and the MPU

// The STM32 family sources or a CubeMX project (.ioc) name: "stm32h7", from
// an #include of its HAL or device header, or from Mcu.Family; "" for none.
std::string stm32_family(std::string_view text);

// A DMA transfer in the sources: a buffer given to HAL_xxx_..._DMA(&h, ...)
// or HAL_DMA_Start (which arguments are buffers, and which way each goes, is
// a table's to say: a call with two is two of these), its file's line.
struct DmaUse {
    std::string call, buffer, handle;
    u32 line = 0;  // (from 1)
    bool written = false;  // the DMA writes it (a receive), and does not read it (a transmit)
};
std::vector<DmaUse> dma_uses(std::string_view source);
// HAL_MPU_ConfigRegion's regions as the assignments before each call set
// them (MPU_InitStruct.BaseAddress = 0x30000000; .Size = MPU_REGION_SIZE_32KB;
// .IsCacheable = MPU_ACCESS_NOT_CACHEABLE; ...).
struct MpuRegion {
    u64 base = 0, size = 0;
    bool enabled = true, cacheable = true, bufferable = false, shareable = false;
    u32 line = 0;
};
std::vector<MpuRegion> mpu_regions(std::string_view source);
// What the sources say of the data cache: SCB_EnableDCache called; its
// maintenance (SCB_CleanDCache_by_Addr, SCB_InvalidateDCache_by_Addr) done.
struct CacheUse {
    bool enabled = false, cleaned = false, invalidated = false;
};
void cache_use(std::string_view source, CacheUse* out);

struct DmaProblem {
    std::string file;
    u32 line = 0;
    int level = 1;  // 0 error, 1 warning
    std::string text;
};
// Each DMA buffer (its symbol's address and size, from the ELF) checked:
// where it is, which DMA reaches it (by the peripheral its HAL call names:
// BDMA for LPUART1, SPI6, I2C4, SAI4, ADC3, DFSDM2), the cache and the MPU.
// The symbols are the ELF's names as they are there, a function's own static
// too ("rx.0" or "go.rx" in C, "_ZZ2govE2rx" in C++).
struct DmaSymbol {
    u64 addr = 0, size = 0;
};
std::vector<DmaProblem> dma_check(const std::string& file, const std::vector<DmaUse>& uses, const std::map<std::string, DmaSymbol, std::less<>>& symbols,
                                  const std::vector<MpuRegion>& mpu, const CacheUse& cache, const std::map<std::string, std::string, std::less<>>& handles);
// Whether a source of the project (its path below the project's folder) is
// its own, to look for DMA transfers in: not in ST's drivers or middleware,
// in what a build made (build, build-debug, cmake-build-debug), or in a
// hidden folder.
bool dma_own_source(std::string_view below);
// Which RAM of an H7 an address is in ("DTCM", "AXI SRAM", "SRAM1".. "SRAM4", "ITCM", "backup SRAM", "" other).
std::string h7_ram(u64 addr);

// ---- Linux permissions for probes and serial ports

// The udev rules blit offers (ST-LINK, J-Link, CMSIS-DAP and the
// Raspberry Pi Debug Probe, Black Magic Probe, FTDI, Espressif's USB-Serial/JTAG, WCH and
// Silicon Labs' bridges), for /etc/udev/rules.d/60-blit-probes.rules:
// the serial ports for `serial_group` (dialout; Arch's uucp), the USB
// devices for plugdev where the machine has it (`plugdev`), and both kept
// from ModemManager.
std::string udev_rules_text(std::string_view serial_group = "dialout", bool plugdev = true);
// A USB device's vendor (and product) a rule covers; its name ("" none).
std::string udev_rule_for(std::string_view vid, std::string_view pid);

// ---- clocks, GPIO and DWT

// An STM32H7's clock tree as lines, from CubeMX's RCC settings (RCC.* keys
// without their "RCC." and with their values) or the RCC registers read
// from the board (regs by name: "CR", "CFGR", "D1CFGR", "D2CFGR",
// "D3CFGR", "PLLCKSELR", "PLLCFGR", "PLL1DIVR"; hse the board's crystal,
// 0 not known).
std::vector<std::string> clock_tree_ioc(const std::map<std::string, std::string, std::less<>>& rcc);
std::vector<std::string> clock_tree_h7_regs(const std::map<std::string, u32, std::less<>>& regs, double hse);
std::string hz_text(double hz);

// A GPIO port's registers (STM32's layout: MODER, OTYPER, OSPEEDR, PUPDR,
// IDR, ODR, AFRL, AFRH), from the kGpioBytes read at its base, and what
// they make each of its 16 pins: "output push-pull, low speed  in 1  out 1".
struct GpioRegs {
    u32 moder = 0, otyper = 0, ospeedr = 0, pupdr = 0, idr = 0, odr = 0, afrl = 0, afrh = 0;
};
constexpr u64 kGpioBytes = 0x28;
GpioRegs gpio_regs(std::string_view bytes);
struct GpioPin {
    enum Mode : u8 { kInput, kOutput, kAlternate, kAnalog } mode = kInput;  // (as MODER numbers them)
    u8 function = 0;  // kAlternate's: AF0 to AF15
    u8 speed = 0, pull = 0;
    bool open_drain = false, in = false, out = false;
};
GpioPin gpio_pin(const GpioRegs& r, u32 pin);
std::string gpio_words(const GpioPin& p);
// Whether these are no port's registers: OTYPER, IDR and ODR have 16 bits, so
// ones above them are the bus's leftovers, which is how a port whose clock is
// off reads (an STM32H743's: 0xabffffff in every register, 2026-12-27).
bool gpio_unclocked(const GpioRegs& r);
// The bits of an interrupt's priority a chip has, by its name (__NVIC_PRIO_BITS
// in its CMSIS header), 0 not known: 4 in an STM32 but for the Cortex-M0 and
// M0+ ones, which have 2; an nRF52's and nRF53's 3; an RP2350's 4, an RP2040's 2.
u32 nvic_priority_bits(std::string_view chip);
// The GPIO ports' base addresses of an STM32 family, by its chip's name
// (H7: 0x58020000 apart by 0x400; F4/F7/F2: 0x40020000; L4/G4/WB/WL/F0/F3:
// 0x48000000; G0/C0/U0/L0: 0x50000000; U5/H5/L5: 0x42020000); 0 none known.
// F1's are another layout: none.
u64 gpio_base(std::string_view chip, char port);
// Each port and where it is: from the board's SVD, for the peripherals named
// for a GPIO port that have the layout above (ST's, and others' that took it
// over under names of their own), else from the chip's name.
std::map<char, u64> gpio_ports(const Svd* svd, std::string_view chip);

// DWT's cycle counter (ARMv7-M, ARMv8-M): DEMCR's TRCENA, DWT_CTRL's
// CYCCNTENA, DWT_CYCCNT.
constexpr u64 kDemcr = 0xE000EDFC, kDwtCtrl = 0xE0001000, kDwtCyccnt = 0xE0001004;
// "12345 cycles, 30.9 µs at 400 MHz" (hz 0: the time not known).
std::string cycles_words(u64 cycles, double hz);

// ---- linker scripts

// What a GNU ld script defines: its MEMORY regions (origin, length and
// attributes as written, and as numbers where they are plain: 0x08000000,
// 128K, 1M, sums of them), its output sections (the region each goes to,
// and the one it is loaded from), and the symbols it assigns (PROVIDE'd or
// not). Where each is, as an offset in the text and a line from 0.
struct LdItem {
    char kind = 'r';  // 'r' a region, 's' an output section, 'y' a symbol
    std::string name;
    u64 offset = 0;
    u32 line = 0;
    std::string origin, length, attrs;  // (a region's)
    u64 origin_v = 0, length_v = 0;
    bool known = false;                 // (its origin and length are numbers)
    std::string region, load;           // (a section's: > REGION, AT> REGION)
    std::string value;                  // (a symbol's: what it is set to)
};
std::vector<LdItem> ldscript_items(std::string_view text);
// A plain number of a linker script's: 0x.., 0.., decimal, with K or M; sums (false: not plain).
bool ld_number(std::string_view text, u64* out);

// ---- CubeMX's generated files

// The lines (from 0) inside each USER CODE BEGIN ... USER CODE END pair
// (not those two), as runs [first, last]; none when the file has no pair.
std::vector<std::pair<u32, u32>> user_code_blocks(std::string_view text);

}  // namespace blit
