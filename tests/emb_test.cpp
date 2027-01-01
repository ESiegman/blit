// embcheck.hpp (ctest: emb): a serial port's frames decoded (start bytes,
// a length field, typed fields in either byte order, each CRC; a frame cut
// across reads, noise before one, a wrong CRC); send macros' escapes; an
// STM32H7's DMA buffers checked against where they are, the data cache and
// the MPU regions its sources configure; the udev rules; the clock tree
// from CubeMX's settings and from RCC's registers; a GPIO port's pins; the
// cycle count in words.
#include <bit>
#include <cstdio>
#include <string>

#include "embcheck.hpp"
#include "json.hpp"
#include "strutil.hpp"
#include "svd.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string bytes(std::initializer_list<int> b) {
    std::string s;
    for (const int c : b) s += static_cast<char>(c);
    return s;
}

int main() {
    // ---- CRCs: the check values of the catalogue's "123456789".
    char hex[16];
    auto crc = [&](const char* k) {
        std::snprintf(hex, sizeof hex, "%X", frame_crc(k, "123456789"));
        return std::string(hex);
    };
    check("crc8", crc("crc8"), "F4");
    check("crc16-ccitt (CCITT-FALSE)", crc("crc16-ccitt"), "29B1");
    check("crc16-xmodem", crc("crc16-xmodem"), "31C3");
    check("crc16-modbus", crc("crc16-modbus"), "4B37");
    check("crc32", crc("crc32"), "CBF43926");

    // ---- a decoder: AA 55, a length, id, a signed big-endian temperature scaled, the rest as bytes, CRC-16-CCITT little-endian.
    json::Doc doc;
    doc.parse(R"({"start": "AA 55", "crc": {"type": "crc16-ccitt", "endian": "le"},
                  "fields": [{"name": "len", "type": "u8", "length": true}, {"name": "id", "type": "u8"},
                             {"name": "temp", "type": "i16be", "scale": 0.1}, {"name": "data", "type": "bytes", "size": "rest"}]})");
    FrameSpec spec;
    std::string why;
    check("the decoder read", frame_spec_read(doc.root(), "telemetry", &spec, &why) ? "yes" : why, "yes");
    auto frame = [&](std::string body) {
        std::string f = bytes({0xAA, 0x55}) + static_cast<char>(body.size()) + body;
        const u32 c = frame_crc("crc16-ccitt", f.substr(2));
        return f + static_cast<char>(c & 0xFF) + static_cast<char>(c >> 8);
    };
    const std::string a = frame(bytes({3, 0xFF, 0x38, 1, 2})), b = frame(bytes({4, 0x00, 0xD7}));
    FrameDecoder dec(spec);
    std::vector<FrameRow> rows;
    const std::string stream = "noise" + a + b;
    dec.feed(std::string_view(stream).substr(0, 9), 1, &rows);  // (the first frame cut across two reads)
    dec.feed(std::string_view(stream).substr(9), 2, &rows);
    std::string got;
    for (const FrameRow& r : rows) got += frame_row_words("telemetry", r) + " | ";
    check("two frames after noise, one cut across reads", got, "telemetry  len=5 id=3 temp=-20 data=01 02 | telemetry  len=3 id=4 temp=21.5 data= | ");
    check("the noise skipped", std::to_string(dec.skipped()), "5");
    std::string bad = frame(bytes({5, 0, 1}));
    bad[3] = 6;  // (its id changed after its CRC was made)
    rows.clear();
    dec.feed(bad + a, 3, &rows);
    got.clear();
    for (const FrameRow& r : rows) got += frame_row_words("t", r) + " | ";
    check("a wrong CRC: a row, marked; the next found", got, "t  len=3 id=6 temp=0.1 data=  (CRC wrong) | t  len=5 id=3 temp=-20 data=01 02 | ");
    json::Doc fixed;
    fixed.parse(R"({"start": "7E", "crc": "crc8", "fields": [{"name": "v", "type": "f32le"}, {"type": "skip", "size": 1}, {"name": "n", "type": "u16"}]})");
    check("a fixed frame read", frame_spec_read(fixed.root(), "f", &spec, &why) ? "yes" : why, "yes");
    FrameDecoder fd(spec);
    std::string fr = bytes({0x7E, 0, 0, 0x50, 0x40, 9, 0x34, 0x12});
    fr += static_cast<char>(frame_crc("crc8", fr.substr(1)));
    rows.clear();
    fd.feed(fr, 0, &rows);
    check("a fixed frame: a float, a byte skipped, a u16", rows.empty() ? "none" : frame_row_words("f", rows[0]), "f  v=3.25 n=4660");
    json::Doc wrong;
    wrong.parse(R"({"start": "AA", "fields": [{"name": "x", "type": "u24"}]})");
    check("a type not known", frame_spec_read(wrong.root(), "w", &spec, &why) ? "read" : why, "w: x's type u24 is none of u8 i8 u16 i16 u32 i32 u64 i64 f32 f64 (le or be), bytes, text, skip");
    // (Fields that take more than a frame may be by itself, and more than the decoder says it may.)
    {
        json::Doc large, small;
        large.parse(R"({"start": "7E", "fields": [{"name": "n", "type": "u8"}, {"type": "skip", "size": 2000}]})");
        check("a frame of 2002 bytes read", frame_spec_read(large.root(), "big", &spec, &why) ? "yes" : why, "yes");
        FrameDecoder d(spec);
        rows.clear();
        d.feed("~\x07" + std::string(2000, '.'), 0, &rows);
        check("and decoded", rows.empty() ? "none" : frame_row_words("big", rows[0]), "big  n=7");
        small.parse(R"({"start": "7E", "most": 100, "fields": [{"name": "n", "type": "u8"}, {"type": "skip", "size": 2000}]})");
        check("one that may be no more than 100", frame_spec_read(small.root(), "big", &spec, &why) ? "read" : why, "big: its fields take 2002 bytes, and its most is 100");
    }
    // (Every digit of a number, scaled or not.)
    {
        auto value = [](char kind, double scale, u64 raw, u32 size = 8) {
            FrameField f;
            f.kind = kind, f.size = size, f.scale = scale;
            std::string sent;
            for (u32 i = 0; i < size; ++i) sent += static_cast<char>(raw >> (8 * i) & 0xFF);
            return frame_value(f, sent);
        };
        check("scaled by 0.001", value('u', 0.001, 1234567890, 4), "1234567.89");
        check("an i64 scaled", value('i', 0.001, static_cast<u64>(-1234567890123456789ll)), "-1234567890123456.789");
        check("a whole scale", value('u', 1000, 9007199254740993ull), "9007199254740993000");
        check("less than one", value('i', 0.01, static_cast<u64>(-5)) + " " + value('u', 0.01, 0), "-0.05 0");
        check("another scale", value('u', 0.0625, 16777217, 4), "1048576.0625");
        check("a float", value('f', 1, 0x40533333, 4) + " " + value('f', 0.1, 0x40533333, 4) + " " + value('f', 1, 0x4B7FFFFF, 4), "3.3 0.33 16777215");
        check("a double", value('f', 1, std::bit_cast<u64>(123456789.987654)), "123456789.987654");
    }

    // ---- macros
    std::string m;
    check("escapes", macro_bytes("AT\\r\\n\\x01\\\\", &m, &why) ? m : why, std::string("AT\r\n\x01\\"));
    check("hex", macro_bytes("hex:AA 55 0102", &m, &why) ? m : why, bytes({0xAA, 0x55, 1, 2}));
    check("a bad escape", macro_bytes("\\q", &m, &why) ? m : why, "not an escape: \\q");

    // ---- DMA, caches and the MPU
    const char* src =
        "static uint8_t rx[64];\n"
        "void go(void) {\n"
        "  SCB_EnableDCache();\n"
        "  HAL_UART_Receive_DMA(&huart3, rx, sizeof rx);\n"
        "  HAL_SPI_Transmit_DMA(&hspi1, (uint8_t *)&tx[0], 32);\n"
        "  HAL_UART_Transmit_DMA(&hlpuart1, msg, 8);\n"
        "  HAL_ADC_Start_DMA(&hadc1, (uint32_t *)adc_buf, 16);\n"
        "  HAL_UART_Transmit_DMA(&huart3, shared, 64);\n"
        "  // HAL_UART_Transmit_DMA(&huart3, commented, 1);\n"
        "  HAL_UART_Transmit_DMA(&huart3, local, 4);\n"
        "}\n"
        "void mpu(void) {\n"
        "  MPU_Region_InitTypeDef r = {0};\n"
        "  r.Enable = MPU_REGION_ENABLE;\n"
        "  r.BaseAddress = 0x30040000;\n"
        "  r.Size = MPU_REGION_SIZE_32KB;\n"
        "  r.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;\n"
        "  HAL_MPU_ConfigRegion(&r);\n"
        "}\n";
    const std::vector<DmaUse> uses = dma_uses(src);
    got.clear();
    for (const DmaUse& u : uses) got += u.call + " " + u.handle + " " + u.buffer + " " + std::to_string(u.line) + " | ";
    check("the DMA calls", got,
          "HAL_UART_Receive_DMA huart3 rx 4 | HAL_SPI_Transmit_DMA hspi1 tx 5 | HAL_UART_Transmit_DMA hlpuart1 msg 6 | HAL_ADC_Start_DMA hadc1 adc_buf 7 | "
          "HAL_UART_Transmit_DMA huart3 shared 8 | HAL_UART_Transmit_DMA huart3 local 10 | ");
    const std::vector<MpuRegion> mpu = mpu_regions(src);
    check("the MPU region", mpu.size() == 1 ? std::to_string(mpu[0].base) + " " + std::to_string(mpu[0].size) + " " + (mpu[0].cacheable ? "cached" : "uncached") + " " + std::to_string(mpu[0].line) : "none",
          "805568512 32768 uncached 18");
    CacheUse cache;
    cache_use(src, &cache);
    check("the cache", std::string(cache.enabled ? "on" : "off") + (cache.cleaned ? " cleaned" : "") + (cache.invalidated ? " invalidated" : ""), "on");
    const std::map<std::string, DmaSymbol, std::less<>> syms = {
        {"rx", {0x20000100, 64}}, {"tx", {0x24000010, 32}}, {"msg", {0x24000040, 8}}, {"adc_buf", {0x24000100, 64}}, {"shared", {0x30040000, 64}}};
    got.clear();
    for (const DmaProblem& p : dma_check("main.c", uses, syms, mpu, cache, {})) got += std::to_string(p.line) + ":" + std::to_string(p.level) + " " + p.text.substr(0, p.text.find(':')) + " | ";
    check("the problems", got,
          "4:0 rx (0x20000100, 64 bytes, in DTCM) is used by HAL_UART_Receive_DMA | "
          "5:1 tx (0x24000010, 32 bytes, in AXI SRAM) is used by HAL_SPI_Transmit_DMA with the data cache on (SCB_EnableDCache) and no non-cacheable MPU region over it, and is not 32-byte aligned and sized | "
          "6:0 msg (0x24000040, 8 bytes, in AXI SRAM) is used by HAL_UART_Transmit_DMA on hlpuart1, which BDMA serves | "
          "7:1 adc_buf (0x24000100, 64 bytes, in AXI SRAM) is used by HAL_ADC_Start_DMA with the data cache on and no non-cacheable MPU region over it, and the sources never invalidate (SCB_InvalidateDCache_by_Addr after the transfer) | "
          "10:1 local (HAL_UART_Transmit_DMA) is no global or static in the ELF | ");
    // (Which argument is the buffer, and which way it goes, call by call.)
    {
        const char* calls =
            "void go(void) {\n"
            "  HAL_I2C_Master_Transmit_DMA(&hi2c1, ADDR << 1, out, 4);\n"
            "  HAL_I2C_Slave_Receive_DMA(&hi2c1, in, 4);\n"
            "  HAL_I2C_Mem_Read_DMA(&hi2c1, ADDR, REG, I2C_MEMADD_SIZE_8BIT, in, 4);\n"
            "  HAL_DAC_Start_DMA(&hdac1, DAC_CHANNEL_1, (uint32_t *)wave, 32, DAC_ALIGN_12B_R);\n"
            "  HAL_DCMI_Start_DMA(&hdcmi, DCMI_MODE_CONTINUOUS, (uint32_t)frame, 100);\n"
            "  HAL_SPI_TransmitReceive_DMA(&hspi1, out, in, 4);\n"
            "  HAL_TIM_PWM_Start_DMA(&htim3, TIM_CHANNEL_1, (uint32_t *)duty, 8);\n"
            "  HAL_DMA_Start_IT(&hdma, (uint32_t)&huart3.Instance->RDR, (uint32_t)in, 4);\n"
            "  HAL_DMA_Start(&hdma, (uint32_t)out, USART1_BASE + 0x28, 4);\n"
            "  HAL_QSPI_Receive_DMA(&hqspi, in);\n"
            "  HAL_SD_ReadBlocks_DMA(&hsd1, in, 0, 1);\n"
            "}\n";
        got.clear();
        for (const DmaUse& u : dma_uses(calls)) got += std::to_string(u.line) + (u.written ? " w " : " r ") + u.buffer + " | ";
        check("the buffers of each call", got, "2 r out | 3 w in | 4 w in | 5 r wave | 6 w frame | 7 r out | 7 w in | 8 r duty | 9 w in | 10 r out | 11 w in | 12 w in | ");
        CacheUse cleans;
        cleans.enabled = cleans.cleaned = true;
        got.clear();
        for (const DmaProblem& p : dma_check("a.c", dma_uses("  HAL_SPI_TransmitReceive_DMA(&hspi1, out, in, 32);\n"), {{"out", {0x24000000, 32}}, {"in", {0x24000020, 32}}}, {}, cleans, {}))
            got += p.text.substr(0, 2) + (p.text.contains("never invalidate") ? " invalidate" : " clean") + " | ";
        check("a transfer both ways: only what it receives is to be invalidated", got, "in invalidate | ");
    }
    // (A function's own static, as each compiler names it in the ELF.)
    for (const char* name : {"rx.0", "rx.12", "go.rx", "_ZZ2govE2rx", "_ZZ2govE2rx_0", "_ZL2rx", "_ZN12_GLOBAL__N_12rxE", "rx.lto_priv.3"}) {
        got.clear();
        for (const DmaProblem& p : dma_check("a.c", dma_uses("HAL_UART_Receive_DMA(&huart3, rx, 64);"), {{name, {0x20000100, 64}}}, {}, {}, {})) got += p.text.substr(0, p.text.find(" is"));
        check(name, got, "rx (0x20000100, 64 bytes, in DTCM)");
    }
    got.clear();
    for (const DmaProblem& p : dma_check("a.c", dma_uses("HAL_UART_Receive_DMA(&huart3, rx, 64);"), {{"rx.1", {0x20000100, 64}}, {"rx.2", {0x24000100, 64}}, {"prx", {0x20000000, 4}}, {"rx.part", {0x20000000, 4}}}, {}, {}, {}))
        got += p.text;
    check("two functions' statics of one name, one of them well placed: nothing said", got, "");
    check("the family: an include", stm32_family("#pragma once\n#include \"stm32f4xx_hal.h\"\n"), "stm32f4");
    check("the family: a device's header", stm32_family("#  include <stm32h743xx.h>\n"), "stm32h7");
    check("the family: CubeMX's", stm32_family("Mcu.CPN=STM32H743ZIT6\nMcu.Family=STM32H7\n"), "stm32h7");
    check("the family: none said", stm32_family("// stm32h7\n#include \"main.h\"\n#include \"stm32.h\"\n"), "");
    check("an H7's RAMs", h7_ram(0x20000000) + "," + h7_ram(0x24000000) + "," + h7_ram(0x30020000) + "," + h7_ram(0x38000000) + "," + h7_ram(0x08000000), "DTCM,AXI SRAM,SRAM2,SRAM4,");

    // ---- udev
    check("an ST-LINK's rule", udev_rule_for("0483", "374e"), "STMicroelectronics: ST-LINK V2, V2-1, V3, STLINK-V3PWR, and the STM32 DFU boot ROM");
    check("the rules name the ST-LINK", udev_rules_text().find("SUBSYSTEM==\"usb\", ATTR{idVendor}==\"0483\", MODE=\"0660\", GROUP=\"plugdev\", TAG+=\"uaccess\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"") != std::string::npos ? "yes" : "no", "yes");
    check("a Black Magic Probe's", udev_rule_for("1D50", "6018"), "Black Magic Probe");
    check("not all of that vendor's", udev_rule_for("1d50", "606f"), "");
    check("nor their serial ports", udev_rules_text().contains("SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"1d50\", ATTRS{idProduct}==\"6018\", MODE=") ? "yes" : "no", "yes");
    // (Arch: uucp for the serial ports, no plugdev; ModemManager kept off the ports.)
    {
        const std::string arch = udev_rules_text("uucp", false);
        check("arch: no plugdev", arch.find("plugdev") == std::string::npos ? "yes" : "no", "yes");
        check("arch: the ports for uucp", arch.find("SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"0483\", MODE=\"0660\", GROUP=\"uucp\", TAG+=\"uaccess\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"") != std::string::npos ? "yes" : "no", "yes");
    }

    // ---- clocks
    const std::map<std::string, std::string, std::less<>> rcc = {
        {"HSE_VALUE", "25000000"}, {"PLLSourceVirtual", "RCC_PLLSOURCE_HSE"}, {"DIVM1", "5"}, {"DIVN1", "160"}, {"DIVP1", "2"}, {"DIVP1Freq_Value", "400000000"},
        {"VCO1OutputFreq_Value", "800000000"}, {"SYSCLKSource", "RCC_SYSCLKSOURCE_PLLCLK"}, {"SYSCLKFreq_VALUE", "400000000"}, {"HPRE", "RCC_HCLK_DIV2"},
        {"HCLKFreq_Value", "200000000"}, {"D2PPRE1", "RCC_APB1_DIV2"}, {"APB1Freq_Value", "100000000"}};
    got.clear();
    for (const std::string& l : clock_tree_ioc(rcc)) got += l + " | ";
    check("the clock tree from the .ioc", got,
          "HSE 25 MHz (the crystal or clock in, HSE_VALUE) | PLL1 from HSE  /M 5 \xE2\x86\x92 5 MHz  \xC3\x97N 160 \xE2\x86\x92 VCO 800 MHz |   \xE2\x94\x9C P /2 \xE2\x86\x92 400 MHz | "
          "SYSCLK 400 MHz (from PLL1 P) |   \xE2\x94\x94 AHB (HCLK) /2 \xE2\x86\x92 200 MHz  (HPRE) |     \xE2\x94\x94 APB1 /2 \xE2\x86\x92 100 MHz  (D2PPRE1) | ");
    // (RCC as an H743 at 400 MHz leaves it: HSE 25 MHz, PLL1 /5 x160 /2, HPRE /2, the APBs /2.)
    const std::map<std::string, u32, std::less<>> regs = {{"CR", (1u << 24) | (1u << 16) | 1u}, {"CFGR", 3u << 3}, {"PLLCKSELR", 2u | (5u << 4)},
                                                           {"PLL1DIVR", 159u | (1u << 9) | (3u << 16) | (1u << 24)}, {"D1CFGR", 8u | (4u << 4)}, {"D2CFGR", (4u << 4) | (4u << 8)}, {"D3CFGR", 4u << 4}};
    const std::vector<std::string> live = clock_tree_h7_regs(regs, 25e6);
    check("from RCC's registers: SYSCLK", live.size() > 6 ? live[6] : "none", "SYSCLK 400 MHz (from PLL1 P)");
    check("and APB4", live.back(), "      \xE2\x94\x94 APB4 /2 \xE2\x86\x92 100 MHz  (D3PPRE)");

    // ---- GPIO
    GpioRegs g;
    g.moder = (1u << 10) | (2u << 18) | (3u << 0) | (0u << 4);  // (PA5 output, PA9 AF, PA0 analog, PA2 input)
    g.pupdr = 1u << 4;
    g.ospeedr = 3u << 18;
    g.afrh = 7u << 4;
    g.idr = (1u << 5) | (1u << 9);
    g.odr = 1u << 5;
    const auto pin = [&](u32 n) { return gpio_words(gpio_pin(g, n)); };
    check("GPIO pins", pin(0) + " | " + pin(2) + " | " + pin(5) + " | " + pin(9), "analog | input pull-up  in 0 | output push-pull, low speed  in 1  out 1 | AF7 push-pull, very high speed  in 1");
    // (As they are read from the board: MODER at 0, IDR at 0x10, AFRH at 0x24.)
    std::string read(kGpioBytes, '\0');
    read[1] = 0x04, read[0x10] = 0x20, read[0x14] = 0x20, read[0x24] = 0x70;
    const GpioRegs from = gpio_regs(read);
    check("the registers' bytes", hex_u64(from.moder) + " " + hex_u64(from.afrh) + " " + gpio_words(gpio_pin(from, 5)), "0x400 0x70 output push-pull, low speed  in 1  out 1");
    // (A port whose clock is off, on an STM32H743: the same leftover in each register.)
    GpioRegs dark;
    dark.moder = dark.otyper = dark.ospeedr = dark.pupdr = dark.idr = dark.odr = dark.afrl = dark.afrh = 0xabffffff;
    check("a port whose clock is off", std::string(gpio_unclocked(dark) ? "off" : "on") + " " + (gpio_unclocked(g) ? "off" : "on"), "off on");
    std::string bits;
    for (const char* c : {"STM32H743ZITx", "STM32F411CEUx", "stm32g071rb", "nRF52840_xxAA", "RP2040", "RP2350", "ESP32-S3", ""}) bits += std::to_string(nvic_priority_bits(c));
    check("priority bits by the chip's name", bits, "44232400");
    char base[32];
    std::snprintf(base, sizeof base, "%llx %llx", static_cast<unsigned long long>(gpio_base("STM32H743ZITx", 'B')), static_cast<unsigned long long>(gpio_base("STM32F411CEUx", 'C')));
    check("GPIO bases", base, "58020400 40020800");

    check("an L5's, an L4's", hex_u64(gpio_base("STM32L552ZE", 'A')) + " " + hex_u64(gpio_base("stm32l476rg", 'B')), hex_u64(0x42020000) + " " + hex_u64(0x48000400));
    {
        // (From the SVD: its ports and no others, whatever the chip; an F1's layout is another.)
        auto port = [](std::string name, u64 at, std::string second) {
            SvdPeripheral p;
            p.name = std::move(name), p.base = at, p.registers.resize(2);
            p.registers[0].name = "FIRST", p.registers[0].address = at;
            p.registers[1].name = std::move(second), p.registers[1].address = at + 4;
            return p;
        };
        auto said = [](const std::map<char, u64>& ports) {
            std::string out;
            for (const auto& [p, at] : ports) out += p + hex_u64(at).substr(2) + " ";
            return out;
        };
        Svd svd;
        svd.peripherals = {port("GPIOA", 0x40020000, "OMODE"), port("GPIOF", 0x40021400, "GPIOF_OTYPER"), port("GPIO", 0x1000, "OTYPER"), port("SEC_GPIOB", 0x2000, "OTYPER"), port("GPIOC", 0x3000, "CRH")};
        check("GPIO ports from the SVD", said(gpio_ports(&svd, "GD32F450ZK")), "A40020000 F40021400 ");
        svd.peripherals = {port("GPIOC", 0x3000, "CRH")};
        check("none it has this way", said(gpio_ports(&svd, "STM32F103C8")), "");
        const std::map<char, u64> table = gpio_ports(nullptr, "STM32H743ZI");
        check("no SVD: the chip's", std::to_string(table.size()) + " " + hex_u64(table.empty() ? 0 : table.rbegin()->second), "11 " + hex_u64(0x58022800));
    }

    check("cycles", cycles_words(12345, 400e6), "12345 cycles, 30.9 \xC2\xB5s at 400 MHz");
    check("cycles, no clock", cycles_words(1, 0), "1 cycle");

    // ---- a linker script (CubeMX's STM32H743 one, cut down)
    const char* ld = "/* Entry Point */\nENTRY(Reset_Handler)\n_estack = ORIGIN(RAM_D1) + LENGTH(RAM_D1);  /* end of RAM */\n_Min_Heap_Size = 0x200;\n"
                     "MEMORY\n{\n  DTCMRAM (xrw) : ORIGIN = 0x20000000, LENGTH = 128K\n  RAM_D1  (xrw) : ORIGIN = 0x24000000, LENGTH = 512K\n"
                     "  FLASH   (rx)  : ORIGIN = 0x08000000, LENGTH = 2048K\n}\n"
                     "SECTIONS\n{\n  .isr_vector :\n  {\n    . = ALIGN(4);\n    KEEP(*(.isr_vector))\n  } >FLASH\n"
                     "  .data :\n  {\n    _sdata = .;\n    *(.data*)\n    _edata = .;\n  } >RAM_D1 AT> FLASH\n"
                     "  .dma_buffer (NOLOAD) : { *(.dma_buffer) } > DTCMRAM\n  PROVIDE(end = .);\n}\n";
    std::string items;
    for (const LdItem& it : ldscript_items(ld)) {
        items += std::string(1, it.kind) + " " + it.name + "@" + std::to_string(it.line);
        if (it.kind == 'r') items += it.known ? " " + std::to_string(it.origin_v) + "+" + std::to_string(it.length_v) + " " + it.attrs : " ?";
        if (it.kind == 's') items += " >" + it.region + (it.load.empty() ? "" : " AT>" + it.load);
        if (it.kind == 'y') items += " = " + it.value;
        items += " | ";
    }
    check("linker script", items,
          "y _estack@2 = ORIGIN(RAM_D1) + LENGTH(RAM_D1) | y _Min_Heap_Size@3 = 0x200 | r DTCMRAM@6 536870912+131072 xrw | r RAM_D1@7 603979776+524288 xrw | "
          "r FLASH@8 134217728+2097152 rx | s .isr_vector@12 >FLASH | s .data@17 >RAM_D1 AT>FLASH | y _sdata@19 = . | y _edata@21 = . | "
          "s .dma_buffer@23 >DTCMRAM | y end@24 = . | ");
    // (A region's settings on lines of their own, two regions on one, a colon that is none's, the preprocessor's lines.)
    items.clear();
    for (const LdItem& it : ldscript_items("MEMORY\n{\n  FLASH (rx) :\n    ORIGIN = 0x100,\n    LENGTH = 1K\n           + 24\n  A (rw) : org = 1, len = 2 B : o = 3, l = 4\n"
                                           "  C : ORIGIN = 5, LENGTH = DEFINED(size) ? size : 6\n#if BIG\n  D (rw)\n  : ORIGIN = 7, LENGTH = 8\n#endif\n  INCLUDE more.ld\n}\n"))
        items += it.name + "@" + std::to_string(it.line) + " " + it.attrs + " " + it.origin + "+" + it.length + (it.known ? "" : "?") + " | ";
    check("regions on several lines", items, "FLASH@2 rx 0x100+1K + 24 | A@6 rw 1+2 | B@6  3+4 | C@7  5+DEFINED(size) ? size : 6? | D@9 rw 7+8 | ");
    u64 num = 0;
    const bool plain = ld_number("0x100 + 1K", &num);
    check("ld numbers", std::to_string(plain) + " " + std::to_string(num) + " " + std::to_string(ld_number("ORIGIN(RAM)", &num)), "1 1280 0");

    // ---- the sources whose DMA is the project's own
    std::string own;
    for (const char* f : {"main.c", "Core/Src/dma.c", "builder/a.c", "Core/buildings/a.c", "MyDrivers/uart.c", "Drivers/STM32H7xx_HAL_Driver/Src/hal.c", "Middlewares/a.c", "build/gen.c", "a/build-debug/gen.c",
                          "cmake-build-release/gen.c", ".cache/a.c", "Core/Drivers.c"})
        if (dma_own_source(f)) own += std::string(f) + " ";
    check("a project's own sources", own, "main.c Core/Src/dma.c builder/a.c Core/buildings/a.c MyDrivers/uart.c Core/Drivers.c ");

    // ---- CubeMX's USER CODE blocks
    std::string blocks;
    for (const auto& [first, last] : user_code_blocks("int x;\n/* USER CODE BEGIN 1 */\nfoo();\nbar();\n/* USER CODE END 1 */\n/* USER CODE BEGIN 2 */\n/* USER CODE END 2 */\n"))
        blocks += std::to_string(first) + "-" + std::to_string(last) + " ";
    check("USER CODE blocks", blocks, "2-3 6-5 ");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("emb: all passed\n");
    return failed ? 1 : 0;
}
