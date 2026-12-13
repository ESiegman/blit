// The wave tab's protocol decoders (src/editor/wavedecode.hpp) on dumps written
// here, bit by bit as the protocols have them: UART at a baud rate (parity
// and framing errors), SPI in each mode, with and without a chip select,
// I2C (start, address and direction, ACK and NACK, repeated start, stop),
// AXI4-Stream beats (two the same, one after the other, told apart) and
// AXI4-Lite writes and reads; the spectrum of a sine; and logic analysers'
// captures made VCDs (src/editor/wavecapture.hpp): a Saleae export and a sigrok
// session.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "archive.hpp"
#include "wave.hpp"
#include "wavecapture.hpp"
#include "wavedecode.hpp"

using namespace blit;

// (archive.cpp's extracting writes files: nothing here extracts, so the
// test does without fsio.cpp and all it brings.)
namespace blit {
bool fs_mkdirs(const std::string&, std::string* why) { return *why = "not in this test", false; }
bool fs_write(const std::string&, std::string_view, std::string* why, unsigned) { return *why = "not in this test", false; }
}  // namespace blit

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// A VCD written as changes: each signal's name and width, then (time, name, value) in order.
struct Vcd {
    std::string head = "$timescale 1ns $end\n$scope module tb $end\n";
    std::string body;
    std::vector<std::string> names;
    u64 last = ~0ull;
    void var(const std::string& name, int width = 1) {
        const char code = static_cast<char>('!' + names.size());
        head += "$var wire " + std::to_string(width) + " " + code + " " + name + (width > 1 ? " [" + std::to_string(width - 1) + ":0]" : "") + " $end\n";
        names.push_back(name);
    }
    char code(const std::string& name) const {
        for (size_t i = 0; i < names.size(); ++i)
            if (names[i] == name) return static_cast<char>('!' + i);
        return '?';
    }
    void at(u64 t, const std::string& name, u64 v, int width = 1) {
        if (t != last) body += "#" + std::to_string(t) + "\n", last = t;
        if (width == 1) {
            body += std::to_string(v & 1) + code(name) + "\n";
        } else {
            std::string b;
            for (int i = width - 1; i >= 0; --i) b += ((v >> i) & 1) ? '1' : '0';
            body += "b" + b + " " + code(name) + "\n";
        }
    }
    std::string text() const { return head + "$upscope $end\n$enddefinitions $end\n" + body; }
};

static bool read(const std::string& vcd, Wave* w) {
    VcdReader r(w);
    r.feed(vcd);
    r.finish();
    if (!w->error.empty()) std::printf("FAIL: the dump: %s\n", w->error.c_str()), ++failed;
    return w->error.empty();
}

// A decoder's rows, each as "name: t=text t=text ...", the idle stretches as "-".
static std::string decoded(const std::string& vcd, const std::string& line) {
    Wave w;
    if (!read(vcd, &w)) return "";
    WaveDecode d;
    std::string why;
    if (!wave_decode_parse(line, &d, &why)) return "parse: " + why;
    std::vector<WaveDecoded> out;
    if (!wave_decode_run(w, d, &out, &why)) return "no: " + why;
    std::string s;
    for (const WaveDecoded& o : out) {
        if (!s.empty()) s += " | ";
        s += o.name + ":";
        for (u64 i = 0; i < o.lane.size(); ++i) {
            const std::string_view t = o.lane.text(i);
            s += " " + std::to_string(o.lane.time(i)) + "=" + (t.empty() ? std::string("-") : std::string(t));
        }
    }
    return s;
}

// UART frames: start bit, data LSB first, parity, stop; 1 us a bit (1 Mbaud) in ns.
static void uart_byte(Vcd& v, u64* t, u8 b, int parity = 0, bool bad_stop = false) {
    v.at(*t, "tx", 0);
    *t += 1000;
    int ones = 0;
    for (int k = 0; k < 8; ++k) {
        v.at(*t, "tx", (b >> k) & 1);
        ones += (b >> k) & 1;
        *t += 1000;
    }
    if (parity) {
        const int bit = parity == 1 ? ones & 1 : 1 - (ones & 1);  // (1: even parity's bit; 2: odd's)
        v.at(*t, "tx", static_cast<u64>(bit));
        *t += 1000;
    }
    v.at(*t, "tx", bad_stop ? 0 : 1);
    *t += 1000;
    if (bad_stop) v.at(*t, "tx", 1);
    *t += 2000;
}

static void test_uart() {
    Vcd v;
    v.var("tx");
    v.at(0, "tx", 1);
    u64 t = 5000;
    uart_byte(v, &t, 'H');
    uart_byte(v, &t, 'i');
    uart_byte(v, &t, 0x0a);
    uart_byte(v, &t, 0x55, 0, true);
    check("uart: bytes, a character each, a framing error", decoded(v.text(), "uart rx=tb.tx baud=1M"),
          "uart:tx: 5000=0x48 'H' 15000=- 17000=0x69 'i' 27000=- 29000=0x0a 39000=- 41000=0x55 'U' frame! 51000=-");
    Vcd p;
    p.var("tx");
    p.at(0, "tx", 1);
    t = 1000;
    uart_byte(p, &t, 0x31, 1);
    uart_byte(p, &t, 0x31, 2);
    check("uart: even parity, right and wrong", decoded(p.text(), "uart rx=tx baud=1000000 parity=even"),
          "uart:tx: 1000=0x31 '1' 12000=- 14000=0x31 '1' parity! 25000=-");
    check("uart: a bus named whole", decoded(p.text(), "uart baud=1M"), "no: uart needs tx= (a signal's path)");
    check("uart: no such signal", decoded(p.text(), "uart rx=tb.rx baud=1M"), "no: rx=tb.rx: no such signal in the dump");
    check("uart: too fast for the dump", decoded(p.text(), "uart rx=tx baud=1000M"), "no: a bit at 1000000000 baud is shorter than two of the dump's time units");
    check("not a protocol", decoded(p.text(), "can rx=tx"), "parse: no decoder for can (uart, spi, i2c, axis, axi)");
}

// SPI: mode 0, 8 bits MSB first, data set on the falling edge, sampled on the rising.
static void spi_word(Vcd& v, u64* t, u8 mo, u8 mi, int mode) {
    const int cpol = mode >> 1, cpha = mode & 1;
    for (int k = 7; k >= 0; --k) {
        // (cpha 0: data before the first edge; cpha 1: data on the first edge, sampled on the second.)
        if (!cpha) v.at(*t, "mosi", (mo >> k) & 1), v.at(*t, "miso", (mi >> k) & 1);
        *t += 50;
        v.at(*t, "sck", static_cast<u64>(1 - cpol));
        if (cpha) v.at(*t, "mosi", (mo >> k) & 1), v.at(*t, "miso", (mi >> k) & 1);
        *t += 50;
        v.at(*t, "sck", static_cast<u64>(cpol));
    }
}

static void test_spi() {
    for (int mode = 0; mode < 4; ++mode) {
        Vcd v;
        v.var("sck");
        v.var("mosi");
        v.var("miso");
        v.var("cs_n");
        v.at(0, "sck", static_cast<u64>(mode >> 1));
        v.at(0, "mosi", 0);
        v.at(0, "miso", 0);
        v.at(0, "cs_n", 1);
        u64 t = 100;
        v.at(t, "cs_n", 0);
        spi_word(v, &t, 0xa5, 0x3c, mode);
        spi_word(v, &t, 0x01, 0xff, mode);
        t += 100;
        v.at(t, "cs_n", 1);
        // (Each word's box from its first sample edge to the edge after its last.)
        const std::string want = mode % 2 == 0 ? "spi:mosi: 150=0xa5 900=- 950=0x01 1700=- | spi:miso: 150=0x3c 900=- 950=0xff 1700=-"
                                               : "spi:mosi: 200=0xa5 950=- 1000=0x01 1800=- | spi:miso: 200=0x3c 950=- 1000=0xff 1800=-";
        check(("spi: mode " + std::to_string(mode)).c_str(), decoded(v.text(), "spi sclk=sck mosi=mosi miso=miso cs=cs_n mode=" + std::to_string(mode)), want);
    }
    // A word cut short by the chip let go is dropped; the next starts afresh.
    Vcd c;
    c.var("sck");
    c.var("mosi");
    c.var("cs_n");
    c.at(0, "sck", 0);
    c.at(0, "mosi", 1);
    c.at(0, "cs_n", 0);
    u64 t = 100;
    for (int k = 0; k < 3; ++k) c.at(t += 50, "sck", 1), c.at(t += 50, "sck", 0);
    c.at(t += 50, "cs_n", 1);
    c.at(t += 50, "cs_n", 0);
    for (int k = 0; k < 8; ++k) c.at(t += 50, "mosi", k & 1), c.at(t += 50, "sck", 1), c.at(t += 50, "sck", 0);
    check("spi: a word cut short dropped", decoded(c.text(), "spi sclk=sck mosi=mosi cs=cs_n"), "spi:mosi: 600=0x55 1700=-");
}

// I2C: start, 7-bit address and R/W, ACK, data, NACK, stop; scl 100 ns high, 100 low.
static void i2c_byte(Vcd& v, u64* t, u8 b, bool ack) {
    for (int k = 7; k >= -1; --k) {
        const int bit = k >= 0 ? (b >> k) & 1 : (ack ? 0 : 1);
        v.at(*t, "sda", static_cast<u64>(bit));
        *t += 50;
        v.at(*t, "scl", 1);
        *t += 100;
        v.at(*t, "scl", 0);
        *t += 50;
    }
}

static void test_i2c() {
    Vcd v;
    v.var("scl");
    v.var("sda");
    v.at(0, "scl", 1);
    v.at(0, "sda", 1);
    u64 t = 100;
    v.at(t, "sda", 0);  // start
    t += 50;
    v.at(t, "scl", 0);
    t += 50;
    i2c_byte(v, &t, 0x50 << 1, true);  // address 0x50, write
    i2c_byte(v, &t, 0x12, true);
    // Repeated start: sda high, scl high, sda low.
    v.at(t, "sda", 1);
    t += 50;
    v.at(t, "scl", 1);
    t += 50;
    v.at(t, "sda", 0);
    t += 50;
    v.at(t, "scl", 0);
    t += 50;
    i2c_byte(v, &t, (0x50 << 1) | 1, true);
    i2c_byte(v, &t, 0x99, false);
    // Stop: sda low, scl high, sda high.
    v.at(t, "sda", 0);
    t += 50;
    v.at(t, "scl", 1);
    t += 50;
    v.at(t, "sda", 1);
    check("i2c: address, data, repeated start, NACK, stop", decoded(v.text(), "i2c scl=scl sda=sda"),
          "i2c:sda: 100=S 250=0x50 W ACK 1950=- 2050=0x12 ACK 3750=- 3900=Sr 4050=0x50 R ACK 5750=- 5850=0x99 NACK 7550=- 7700=P 7800=-");
}

static void test_axis() {
    Vcd v;
    v.var("aclk");
    v.var("m_axis_tvalid");
    v.var("m_axis_tready");
    v.var("m_axis_tdata", 16);
    v.var("m_axis_tlast");
    v.at(0, "aclk", 0);
    v.at(0, "m_axis_tvalid", 0);
    v.at(0, "m_axis_tready", 1);
    v.at(0, "m_axis_tdata", 0, 16);
    v.at(0, "m_axis_tlast", 0);
    // Beats change on a rising edge and are taken on the next: 0x1234, 0x1234 again, a stall, 0xbeef last.
    u64 t = 0;
    auto edge = [&] {
        t += 5;
        v.at(t, "aclk", 1);
    };
    auto fall = [&] {
        t += 5;
        v.at(t, "aclk", 0);
    };
    edge(); v.at(t, "m_axis_tvalid", 1); v.at(t, "m_axis_tdata", 0x1234, 16); fall();
    edge(); fall();  // (taken: 0x1234)
    edge(); v.at(t, "m_axis_tready", 0); fall();  // (taken again: 0x1234; then a stall)
    edge(); v.at(t, "m_axis_tready", 1); v.at(t, "m_axis_tdata", 0xbeef, 16); v.at(t, "m_axis_tlast", 1); fall();
    edge(); v.at(t, "m_axis_tvalid", 0); v.at(t, "m_axis_tlast", 0); fall();
    edge(); fall();
    check("axis: beats, two the same apart, a stall, the last", decoded(v.text(), "axis prefix=tb.m_axis_"),
          "axis:m_axis: 15=0x1234 25=0x1234  35=- 45=0xbeef last 55=-");
}

static void test_axi_lite() {
    Vcd v;
    v.var("clk");
    for (const char* s : {"s_axi_awvalid", "s_axi_awready", "s_axi_wvalid", "s_axi_wready", "s_axi_bvalid", "s_axi_bready", "s_axi_arvalid", "s_axi_arready", "s_axi_rvalid", "s_axi_rready"})
        v.var(s);
    v.var("s_axi_awaddr", 12);
    v.var("s_axi_wdata", 32);
    v.var("s_axi_araddr", 12);
    v.var("s_axi_rdata", 32);
    v.var("s_axi_bresp", 2);
    v.var("s_axi_rresp", 2);
    for (const std::string& n : v.names) v.at(0, n, 0, n.find("addr") != std::string::npos ? 12 : n.find("data") != std::string::npos ? 32 : n.find("resp") != std::string::npos ? 2 : 1);
    u64 t = 0;
    auto cycle = [&](auto&& set) {
        t += 5;
        v.at(t, "clk", 1);
        set();
        t += 5;
        v.at(t, "clk", 0);
    };
    // A write: address and data in the same cycle, the response after; then a read whose response is SLVERR.
    cycle([&] {
        v.at(t, "s_axi_awvalid", 1), v.at(t, "s_axi_awready", 1), v.at(t, "s_axi_awaddr", 0x010, 12);
        v.at(t, "s_axi_wvalid", 1), v.at(t, "s_axi_wready", 1), v.at(t, "s_axi_wdata", 0xdeadbeef, 32);
    });
    cycle([&] { v.at(t, "s_axi_awvalid", 0), v.at(t, "s_axi_wvalid", 0), v.at(t, "s_axi_bvalid", 1), v.at(t, "s_axi_bready", 1); });
    cycle([&] { v.at(t, "s_axi_bvalid", 0), v.at(t, "s_axi_arvalid", 1), v.at(t, "s_axi_arready", 1), v.at(t, "s_axi_araddr", 0x020, 12); });
    cycle([&] { v.at(t, "s_axi_arvalid", 0), v.at(t, "s_axi_rvalid", 1), v.at(t, "s_axi_rready", 1), v.at(t, "s_axi_rdata", 0x12345678, 32), v.at(t, "s_axi_rresp", 2, 2); });
    cycle([&] { v.at(t, "s_axi_rvalid", 0); });
    cycle([] {});
    check("axi: a write and a read, paired with their addresses", decoded(v.text(), "axi clk=tb.clk prefix=tb.s_axi_"),
          "axi:s_axi.write: 15=W 0x010 0xdeadbeef 25=- | axi:s_axi.read: 45=R 0x020 0x12345678 SLVERR 55=-");
}

static void test_guess() {
    Vcd v;
    v.var("clk");
    v.var("sclk");
    v.var("copi");
    v.var("cipo");
    v.var("cs_n");
    v.var("uart_tx");
    v.at(0, "clk", 0);
    Wave w;
    read(v.text(), &w);
    check("guessed: spi", wave_decode_guess(w, "spi", -1), "spi sclk=tb.sclk mosi=tb.copi miso=tb.cipo cs=tb.cs_n mode=0");
    check("guessed: uart", wave_decode_guess(w, "uart", -1), "uart rx=tb.uart_tx baud=115200");
}

static void test_spectrum() {
    // A 1 kHz sine sampled every 10 us for 100 ms, as a real.
    std::string vcd = "$timescale 1us $end\n$scope module tb $end\n$var real 64 ! adc $end\n$upscope $end\n$enddefinitions $end\n";
    for (int i = 0; i < 10000; ++i) {
        char b[64];
        std::snprintf(b, sizeof b, "#%d\nr%.6f !\n", i * 10, std::sin(2 * 3.14159265358979 * 1000 * i * 10e-6));
        vcd += b;
    }
    Wave w;
    read(vcd, &w);
    WaveSpectrum sp;
    std::string why;
    const bool ok = wave_spectrum(w, w.lanes[0], [](const Lane& l, u64 i, const void*, double* out) { return *out = l.real(i), true; }, nullptr, 0, 99990, &sp, &why);
    char got[96];
    std::snprintf(got, sizeof got, "%s peak %.0f Hz %ld dB, %llu points", ok ? "ok" : why.c_str(), std::round(sp.peak_hz / 10) * 10, std::lround(sp.peak_db), static_cast<unsigned long long>(sp.points));
    check("spectrum: a 1 kHz sine's peak, full scale (amplitude 1) at 0 dB", got, "ok peak 1000 Hz 0 dB, 32768 points");
}

static std::vector<double> adc_samples(double second, int bits) {
    // A sine of 997 Hz at 48 kHz (and a 2nd harmonic `second` of it), as an
    // ADC of `bits` reads it.
    std::vector<double> s;
    const double full = std::ldexp(1.0, bits - 1) - 1;
    for (int i = 0; i < 9000; ++i) {
        const double t = i / 48000.0;
        const double v = 0.999 * std::sin(2 * 3.14159265358979 * 997 * t) + second * std::sin(2 * 3.14159265358979 * 1994 * t);
        s.push_back(std::round(v * full) / full);
    }
    return s;
}

static std::string tone_figures(const WaveTone& t) {
    char got[160];
    std::snprintf(got, sizeof got, "%.0f Hz at %.0f Hz, SNR %.0f, THD %.0f, SINAD %.0f, SFDR %.0f, ENOB %.1f, %llu points", t.hz, t.rate_hz, t.snr, t.thd, t.sinad,
                  t.sfdr, t.enob, static_cast<unsigned long long>(t.points));
    return got;
}

static void test_tone() {
    WaveTone t;
    std::string why;
    // A 12-bit ADC's: SNR near 6.02 N + 1.76 = 74 dB, ENOB near 12.
    check("tone: a 12-bit ADC's", spectrum_tone(adc_samples(0, 12), 48000, &t, &why) ? tone_figures(t) : why, "997 Hz at 48000 Hz, SNR 74, THD -91, SINAD 74, SFDR 97, ENOB 12.0, 8192 points");
    // A 2nd harmonic 40 dB down: THD -40, SINAD 40, ENOB 6.4.
    check("tone: a harmonic", spectrum_tone(adc_samples(0.01, 12), 48000, &t, &why) ? tone_figures(t) : why, "997 Hz at 48000 Hz, SNR 74, THD -40, SINAD 40, SFDR 40, ENOB 6.4, 8192 points");
    check("tone: too few", spectrum_tone(std::vector<double>(40, 0.0), 48000, &t, &why) ? "ok" : why, "fewer than 64 evenly spaced samples");
    // As a dump has them (a 4-bit ADC's: its values come again, which is
    // no change), every 20 us: the same figures as the samples themselves.
    const std::vector<double> s = adc_samples(0, 4);
    std::string vcd = "$timescale 1us $end\n$scope module tb $end\n$var real 64 ! adc $end\n$upscope $end\n$enddefinitions $end\n";
    double last = 1e9;
    size_t end = 0;  // (the last change's)
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == last) continue;
        end = i;
        char b[64];
        std::snprintf(b, sizeof b, "#%zu\nr%.9f !\n", i * 20, s[i]);
        vcd += b;
        last = s[i];
    }
    Wave w;
    read(vcd, &w);
    WaveTone a, b;
    spectrum_tone(std::span(s).first(end + 1), 50000, &a, &why);
    const bool ok = wave_tone(w, w.lanes[0], [](const Lane& l, u64 i, const void*, double* out) { return *out = l.real(i), true; }, nullptr, 0, w.end, &b, &why);
    check("tone: a dump's changes, a value held where it came again", ok ? tone_figures(b) : why, tone_figures(a));
    // Uneven: no figures.
    std::string uneven = "$timescale 1us $end\n$scope module tb $end\n$var real 64 ! adc $end\n$upscope $end\n$enddefinitions $end\n";
    for (int i = 0; i < 100; ++i) uneven += "#" + std::to_string(i * 10 + (i % 3 == 1 ? 4 : 0)) + "\nr" + std::to_string(i % 7) + " !\n";
    Wave u;
    read(uneven, &u);
    check("tone: uneven, none", wave_tone(u, u.lanes[0], [](const Lane& l, u64 i, const void*, double* out) { return *out = l.real(i), true; }, nullptr, 0, u.end, &b, &why) ? "ok" : why,
          "the samples are not evenly spaced (a gap of 14 beside a period of 6)");
}

static void test_saleae() {
    const std::string csv = "Time [s],Channel 0,SCL\n-0.000001,1,1\n0.000000,0,1\n0.0000025,1,0\n0.000004,1,1\n";
    check("saleae: told", is_saleae_csv(csv) ? "yes" : "no", "yes");
    check("saleae: an ILA's is not", is_saleae_csv("Sample in Buffer,Sample in Window,TRIGGER\n") ? "yes" : "no", "no");
    std::string vcd, why;
    if (!saleae_to_vcd(csv, &vcd, &why)) return check("saleae: made a VCD", why, "a VCD");
    Wave w;
    read(vcd, &w);
    std::string s;
    for (u32 v = 0; v < w.vars.size(); ++v) {
        const Lane& l = w.lanes[w.vars[v].lane];
        s += w.path(v) + ":";
        for (u64 i = 0; i < l.size(); ++i) s += " " + std::to_string(l.time(i)) + "=" + std::to_string(static_cast<int>(l.bit(i, 0)));
        s += "; ";
    }
    check("saleae: its channels, times from the first in ps", s, "capture.Channel_0: 0=1 1000000=0 3500000=1; capture.SCL: 0=1 3500000=0 5000000=1; ");
}

static void test_sigrok() {
    // A session zipped by hand (stored, no compression): metadata and one chunk of 1-byte samples at 1 MHz.
    auto crc32 = [](const std::string& d) {
        u32 c = 0xffffffffu;
        for (const unsigned char ch : d) {
            c ^= ch;
            for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
        }
        return ~c;
    };
    auto le = [](std::string& o, u64 v, int n) {
        for (int i = 0; i < n; ++i) o += static_cast<char>((v >> (8 * i)) & 0xff);
    };
    const std::vector<std::pair<std::string, std::string>> files = {
        {"version", "2"},
        {"metadata", "[global]\nsigrok version=0.5.2\n\n[device 1]\ncapturefile=logic-1\ntotal probes=2\nsamplerate=1 MHz\ntotal analog=0\nprobe1=D0\nprobe2=CLK\nunitsize=1\n"},
        {"logic-1-1", std::string("\x01\x03\x02\x02\x00\x03", 6)},
    };
    std::string zip, central;
    for (const auto& [name, data] : files) {
        const u64 at = zip.size();
        le(zip, 0x04034b50, 4), le(zip, 20, 2), le(zip, 0, 2), le(zip, 0, 2), le(zip, 0, 4), le(zip, crc32(data), 4), le(zip, data.size(), 4), le(zip, data.size(), 4);
        le(zip, name.size(), 2), le(zip, 0, 2);
        zip += name + data;
        le(central, 0x02014b50, 4), le(central, 20, 2), le(central, 20, 2), le(central, 0, 2), le(central, 0, 2), le(central, 0, 4), le(central, crc32(data), 4);
        le(central, data.size(), 4), le(central, data.size(), 4), le(central, name.size(), 2), le(central, 0, 2), le(central, 0, 2), le(central, 0, 2), le(central, 0, 2);
        le(central, 0, 4), le(central, at, 4);
        central += name;
    }
    const u64 cd = zip.size();
    zip += central;
    le(zip, 0x06054b50, 4), le(zip, 0, 2), le(zip, 0, 2), le(zip, files.size(), 2), le(zip, files.size(), 2), le(zip, central.size(), 4), le(zip, cd, 4), le(zip, 0, 2);
    std::string vcd, why;
    if (!sigrok_to_vcd(zip, &vcd, &why)) return check("sigrok: made a VCD", why, "a VCD");
    Wave w;
    read(vcd, &w);
    std::string s;
    for (u32 v = 0; v < w.vars.size(); ++v) {
        const Lane& l = w.lanes[w.vars[v].lane];
        s += w.path(v) + ":";
        for (u64 i = 0; i < l.size(); ++i) s += " " + std::to_string(l.time(i) / 1000000) + "=" + std::to_string(static_cast<int>(l.bit(i, 0)));
        s += "; ";
    }
    check("sigrok: probes, a sample a microsecond", s, "capture.D0: 0=1 2=0 5=1; capture.CLK: 0=0 1=1 4=0 5=1; ");
}

int main() {
    test_uart();
    test_spi();
    test_i2c();
    test_axis();
    test_axi_lite();
    test_guess();
    test_spectrum();
    test_tone();
    test_saleae();
    test_sigrok();
    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("wavedecode: all passed\n");
    return 0;
}
