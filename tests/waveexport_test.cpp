// The waves on show as CSV and as a drawing (waveexport.cpp).
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

#include "wave.hpp"
#include "waveexport.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n--- got\n%s\n--- want\n%s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static WaveExport dump(const std::string& unit, const std::string& changes) {
    auto w = std::make_shared<Wave>();
    VcdReader r(w.get());
    r.feed("$timescale " + unit + " $end $scope module tb $end $var wire 1 c clk $end $var wire 8 b bus [7:0] $end $var real 64 r level $end $var event 1 e ping $end $var string 1 s state $end $upscope $end $enddefinitions $end\n" + changes);
    r.finish();
    if (!w->error.empty()) std::printf("FAIL: the dump: %s\n", w->error.c_str()), ++failed;
    WaveExport e;
    e.from = w->start, e.to = w->end;
    e.wave = w, e.looks = std::make_shared<WaveLooks>();
    return e;
}

static void row(WaveExport& e, const char* var, WaveFormat f = {}, const char* called = nullptr) {
    const i64 at = e.wave->find(std::string("tb.") + var);
    if (at < 0) return check("a variable", var, "found");
    const std::string name = called ? called : std::string("tb.") + var;
    e.rows.push_back({name, name, e.wave->vars[static_cast<size_t>(at)].lane, f, 0, 0});
}

static std::string table(const WaveExport& e, u64 most = 1000) {
    std::string out, why, clock;
    return wave_export_table(e, most, {}, &out, &clock, &why) ? "[" + clock + "]\n" + out : "no: " + why;
}

// A value of a bus this wide, all of whose bits are given (the highest word first), as fixed point.
static std::string fixed(const char* q, u32 width, std::vector<u64> words) {
    std::ranges::reverse(words);
    WaveFormat f;
    if (!WaveFormat::parse_q(q, width, &f)) return "not one";
    f.radix = WaveRadix::kFixed;
    Lane lane(LaneKind::kBits, width);
    lane.add_bits(0, words.data(), nullptr);
    std::string s;
    wave_value(lane, 0, f, &s);
    double d = 0;
    if (!wave_plottable(lane) || !wave_number(lane, 0, f, &d)) return "no number";
    char b[40];
    std::snprintf(b, sizeof b, " %.10g", d);
    return s + b;
}

static std::string csv(const WaveExport& e, u64 most = 1000) {
    std::string out, why;
    return wave_export_csv(e, most, {}, &out, &why) ? out : "no: " + why;
}

// The words in a drawing, in its order.
static std::string words(const Drawing& d) {
    std::string out;
    for (const DiagramItem& i : d.items)
        if (i.kind == DiagramItem::kText) out += (out.empty() ? "" : "|") + i.text;
    return out;
}

int main() {
    const std::string changes = "#0\n0c\nb00000001 b\nr0.5 r\nsIDLE s\n#5\n1c\n#10\n0c\nbx b\n1e\nsGO,\\x20ON s\n#15\n1c\n1e\n#20\n0c\nb11111111 b\nr-2 r\n";
    WaveExport e = dump("1ns", changes);
    WaveFormat dec, bit;
    dec.radix = WaveRadix::kSigned, bit.radix = WaveRadix::kBinary, bit.bit = 0;
    e.rows.push_back({"a group", "", ~0u, {}, 0, 0});
    row(e, "clk"), row(e, "bus"), row(e, "bus", dec), row(e, "level"), row(e, "ping");
    check("signals", std::to_string(e.signals()), "5");
    check("a line a change", csv(e),
          "time (ns),tb.clk,tb.bus (hex),tb.bus (signed),tb.level,tb.ping\n"
          "0,0,01,1,0.5,\n"
          "5,1,01,1,0.5,\n"
          "10,0,xx,x,0.5,1\n"
          "15,1,xx,x,0.5,1\n"
          "20,0,ff,-1,-2,\n");
    e.from = 7, e.to = 16;
    check("a stretch: the values it begins with", csv(e),
          "time (ns),tb.clk,tb.bus (hex),tb.bus (signed),tb.level,tb.ping\n"
          "7,1,01,1,0.5,\n"
          "10,0,xx,x,0.5,1\n"
          "15,1,xx,x,0.5,1\n");
    check("too many", csv(e, 2), "no: more than 2 changes: choose a shorter stretch (v)");

    WaveExport b = dump("10ps", "#3\n0c\nb00000010 b\n#4\nb00000100 b\n#5\nb00000101 b\n#8\n1c\n");
    row(b, "bus", bit, "tb.bus[0]");
    b.from = 0;
    check("one bit of a bus: only its own changes; x before the first; times whole", csv(b), "time (ps),tb.bus[0]\n0,x\n30,0\n50,1\n");
    WaveExport s = dump("100us", "#0\n0c\n#2\n1c\n");
    row(s, "clk", {}, "a \"b\", c");
    check("a name quoted, a unit of many zeros", csv(s), "time (us),\"a \"\"b\"\", c\"\n0,0\n200,1\n");

    // The table: a line for each rise of the clock, the rows as they are halfway to the next.
    e.from = 0, e.to = 12;
    std::string tabs = csv(e);
    std::ranges::replace(tabs, ',', '\t');
    check("a table: one rise is no clock, so a line a change", table(e), "[]\n" + tabs);
    const std::string ticks = "#0\n0c\nb00000001 b\nr0.5 r\nsIDLE s\n#5\n1c\nb00000010 b\n#8\n1e\n#10\n0c\n#15\n1c\nb00000011 b\nsA\\x09\"B s\n#20\n0c\n#26\n1c\nbx b\n#30\n0c\n1e\n";
    WaveExport k = dump("1ns", ticks);
    row(k, "bus"), row(k, "clk"), row(k, "ping");
    check("a line a rise, the last one too", table(k), "[tb.clk]\ntime (ns)\ttb.bus (hex)\ttb.ping\n5\t02\t1\n15\t03\t\n26\txx\t1\n");
    k.from = 15;
    check("a stretch from a rise: that one too", table(k), "[tb.clk]\ntime (ns)\ttb.bus (hex)\ttb.ping\n15\t03\t\n26\txx\t1\n");
    k.from = 0;
    check("too many rises", table(k, 2), "no: more than 2 rises of its clock: choose a shorter stretch (v)");
    k.rows.clear(), row(k, "clk");
    check("the clock alone: its changes", table(k), "[]\ntime (ns)\ttb.clk\n0\t0\n5\t1\n10\t0\n15\t1\n20\t0\n26\t1\n30\t0\n");
    row(k, "bus", bit, "tb.bus[0]"), k.rows.erase(k.rows.begin()), row(k, "clk");
    check("a bit that goes to 1 once is not the clock", table(k).substr(0, 8), "[tb.clk]");

    // Fixed point of any width.
    check("16 bits", fixed("Q8.8", 16, {0xff80}), "-0.5 -0.5");
    check("64 bits, all after the point", fixed("UQ0.64", 64, {u64{1} << 63}), "0.5 0.5");
    check("96 bits", fixed("Q32.64", 96, {3, u64{1} << 62}), "3.25 3.25");
    check("96 bits, less than 0", fixed("Q32.64", 96, {0xffffffff, u64{3} << 62}), "-0.25 -0.25");
    check("the least of 80", fixed("Q16.64", 80, {0x8000, 0}), "-32768 -32768");
    check("unsigned", fixed("UQ80.0", 80, {0xffff, ~u64{0}}), "1208925819614629174706175 1.20892582e+24");
    check("a point in the second word", fixed("Q28.100", 128, {u64{5} << 35, 0}), "2.5 2.5");
    check("more decimals than are written", fixed("Q28.100", 128, {u64{5} << 35, 1}), "2.500000000000 2.5");
    check("all of 128 after the point", fixed("UQ0.128", 128, {u64{0xc0} << 56, 0}), "0.75 0.75");
    check("more after the point than a format holds", fixed("Q44.256", 300, {0, 0, 0, 0, 0}), "not one");
    check("a sum that goes round", fixed("Q18446744073709551615.81", 80, {0, 0}), "not one");

    // The drawing: the names, the values that have the room, a band where changes are too close.
    DiagramFont font;
    DiagramStyle st;
    st.font = &font;
    Drawing d;
    WaveExport p = dump("1ns", changes);
    row(p, "clk"), row(p, "bus"), row(p, "level"), row(p, "state");
    p.marks.emplace_back(10, "a");
    check("drawn", wave_export_draw(p, st, &d) ? "yes" : "no", "yes");
    const std::string said = words(d);
    check("its names", std::string(said.find("tb.clk") != std::string::npos && said.find("tb.level") != std::string::npos ? "there" : said), "there");
    check("its values", std::string(said.find("|01|") != std::string::npos && said.find("ff") == std::string::npos && said.find("IDLE") != std::string::npos ? "there" : said), "there");
    check("its marker", said.substr(said.rfind('|') + 1), "a");
    check("its size", std::to_string(d.w > 1000 * st.unit() && d.h > 4 * 24 * st.unit() ? 1 : 0), "1");
    bool inside = true;
    for (const DiagramItem& i : d.items)
        if (i.kind == DiagramItem::kText) inside = inside && i.x >= 0 && i.x <= d.w && i.y >= 0 && i.y <= d.h;
    check("all in it", inside ? "yes" : "no", "yes");

    std::string busy;
    for (int t = 0; t < 200000; ++t) busy += "#" + std::to_string(t) + "\n" + (t & 1 ? "1c\n" : "0c\n");
    WaveExport q = dump("1ns", busy);
    row(q, "clk");
    Drawing band;
    check("a busy clock", wave_export_draw(q, st, &band) && band.items.size() < 60 ? "a band" : std::to_string(band.items.size()), "a band");
    WaveFormat curve;
    curve.analog = 4;
    WaveExport a = dump("1ns", changes);
    row(a, "level", curve);
    Drawing plot;
    wave_export_draw(a, st, &plot);
    check("a plot says its range", words(plot).find("|0.5|-2") != std::string::npos ? "there" : words(plot), "there");
    std::stop_source stop;
    stop.request_stop();
    st.stop = stop.get_token();
    check("stopped", wave_export_draw(a, st, &plot) ? "yes" : "no", "no");
    if (failed) return 1;
    std::printf("waveexport: ok\n");
    return 0;
}
