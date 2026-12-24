// The board and the sources, probed across. tests/kicad/led is a KiCad 9
// project (made by tests/kicad/make/led.py from KiCad's own libraries, and
// opened by KiCad 9.0.8): an iCE40 and an STM32G030, an LED on each, an
// interrupt between them, a serial line to a connector; blinky.v with its
// constraints, main.h and led.ioc are their sources. Its layout is read and
// drawn (kicadpcb.hpp, boardsketch.hpp), the firmware's pins found
// (fwpins.hpp), its signals followed (signalchain.hpp); and what goes
// between blit and a KiCad that is running is made and read (kicadlink.hpp:
// the answers here are KiCad 9.0.8's own).
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "boardsketch.hpp"
#include "flowpage.hpp"
#include "fwpins.hpp"
#include "kicad.hpp"
#include "kicadlink.hpp"
#include "kicadpcb.hpp"
#include "loopback.hpp"
#include "signalchain.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static std::string pick_text(const BoardPick& p) { return p.net + "|" + p.part + "|" + p.pin; }

static std::string pins_text(const std::vector<SketchPin>& pins) {
    std::string s;
    for (const auto& [ref, pin] : pins) s += (s.empty() ? "" : " ") + ref + "." + pin;
    return s;
}

static std::string board_text(const KicadBoard& b) {
    std::string s = std::to_string(b.parts.size()) + " parts";
    for (const KicadCopper& n : b.nets) {
        if (!n.name.starts_with('/')) continue;
        s += "; " + n.name + ":";
        for (const KicadNode& k : n.pads) s += " " + k.ref + "." + k.pin;
        s += " " + kicad_copper_words(n);
    }
    return s;
}

// The layout as KiCad 10 writes it: its nets by their names, no table of numbers.
static std::string as_kicad_10(const std::string& nine) {
    std::map<std::string, std::string> names;
    std::string out;
    for (size_t at = 0; at < nine.size();) {
        size_t nl = nine.find('\n', at);
        if (nl == std::string::npos) nl = nine.size();
        std::string line = nine.substr(at, nl - at);
        at = nl + 1;
        const size_t net = line.find("(net ");
        if (net != std::string::npos) {
            const size_t end = line.find_first_of(" )", net + 5), quote = line.find('"', net);
            const std::string number = line.substr(net + 5, end - net - 5);
            if (net == 1 && quote != std::string::npos) {  // (the table's)
                names[number] = line.substr(quote, line.rfind('"') + 1 - quote);
                continue;
            }
            line = line.substr(0, net) + "(net " + names[number] + ")";
        }
        out += line + "\n";
    }
    return out;
}

static void layout(const std::string& dir) {
    const std::string nine = slurp(dir + "/led.kicad_pcb");
    const KicadBoard b = kicad_board(nine);
    auto sorted = [](KicadBoard k) {
        for (KicadCopper& n : k.nets) std::ranges::sort(n.pads, {}, [](const KicadNode& p) { return std::pair(p.ref, p.pin); });
        return board_text(k);
    };
    check("KiCad 9's layout", sorted(b), "8 parts; /HOST_RX: J1.1 R3.1 2 pads, 9.2 mm on F.Cu; /IRQ: U1.C9 U2.12 2 pads, 17.7 mm on F.Cu and B.Cu, 2 vias; "
                                         "/LED_FPGA: R1.2 U1.A11 2 pads, 14.2 mm on F.Cu; /LED_MCU: R2.1 U2.11 2 pads, 7.4 mm on F.Cu; /UART_TX: R3.2 U1.B9 2 pads, 15.1 mm on F.Cu");
    check("a layout with its nets by name, as KiCad 10's", sorted(kicad_board(as_kicad_10(nine))), sorted(b));
    check("what is no layout", !kicad_board("(kicad_sch (version 1))").ok && !kicad_board("").ok);
    check("a layout cut short", kicad_board(std::string_view(nine).substr(0, nine.size() / 2)).ok);
    const KicadPlaced* u1 = b.part("U1");
    check("a part's value", u1 ? u1->value : "none", "ICE40HX8K-BG121");
    bool there = false;
    check("a pad's net", b.net_at("U2", "12", &there), "/IRQ");
    check("its pad is there", there);
    check("a pad that is not there", b.net_at("U2", "99", &there), "");
    check("and that said", !there);
    // As the design a board alone gives: the schematic's own nets.
    const KicadDesign of_board = kicad_board_design(b), of_sheet = kicad_schematic(slurp(dir + "/led.kicad_sch"), [](const std::string&) { return std::string(); });
    auto nets = [](const KicadDesign& d) {
        std::string s;
        for (const KicadNet& n : d.nets) {
            std::vector<std::string> on;
            for (const KicadNode& k : n.nodes) on.push_back(k.ref + "." + k.pin);
            std::ranges::sort(on);
            s += n.name + ":";
            for (const std::string& k : on) s += " " + k;
            s += "\n";
        }
        return s;
    };
    check("the layout's nets are the schematic's", nets(of_board), nets(of_sheet));

    // Drawn: what is under a point is what is lit there.
    DiagramFont font;  // (not opened: no words)
    SketchStyle st;
    st.font = &font;
    std::vector<BoardSketch> sheets;
    kicad_schematic(slurp(dir + "/led.kicad_sch"), [](const std::string&) { return std::string(); }, &sheets);
    check("one sheet", std::to_string(sheets.size()) + (sheets.empty() ? "" : " " + sheets[0].name), "1 /");
    for (const BoardSketch* s : {&b.sketch, sheets.empty() ? &b.sketch : &sheets[0]}) {
        const std::string on = s->layout ? "the layout" : "the sheet";
        SketchAt at;
        SketchShown shown;
        const RasterImage plain = sketch_draw(*s, shown, st, &at);
        check(on + " drawn", plain.w() > 200 && plain.h() > 200);
        auto under = [&](const BoardPick& p) {
            SketchShown w;
            w.pick = p;
            RasterPoint m;
            if (!sketch_middle(*s, at, w, &m)) return std::string("not drawn");
            return pick_text(sketch_hit(*s, at, m.x, m.y));
        };
        check(on + ": a pin", under({{}, "R1", "2"}), "/LED_FPGA|R1|2");
        check(on + ": a net", under({"/IRQ", {}, {}}).substr(0, 5), "/IRQ|");
        check(on + ": a part that is not there", under({{}, "R9", {}}), "not drawn");
        shown.pick.net = "/LED_FPGA";
        const std::vector<bool> lit = sketch_lit(*s, shown);
        check(on + ": one net lit", std::to_string(std::ranges::count(lit, true)), "1");
        SketchAt lit_at;
        RasterImage with = sketch_draw(*s, shown, st, &lit_at);
        check(on + ": the lit one is another picture", with.w() == plain.w() && with.pixels() != RasterImage(plain).pixels());
        shown.around = true;
        SketchAt near;
        (void)sketch_draw(*s, shown, st, &near);
        check(on + ": closer, round what is lit", near.mm > at.mm);
        // (Another name for the net: found by its pins.)
        SketchShown other;
        other.pick.net = "Net-(R1-Pad2)", other.pins = {{"U1", "A11"}, {"R1", "2"}};
        check(on + ": the net by its pins", sketch_has(*s, other));
        other.pins.clear();
        check(on + ": not by a name it has not", !sketch_has(*s, other));
    }
    for (const SketchNet& n : sheets.empty() ? b.sketch.nets : sheets[0].nets)
        if (n.name == "/IRQ") check("the sheet's net has its pins", pins_text(n.pins), "U1.C9 U2.12");
}

static std::string fw_text(const std::vector<FwPin>& pins) {
    std::string s;
    for (const FwPin& p : pins) s += (s.empty() ? "" : "; ") + p.name + " " + (p.pins.empty() ? "" : p.pins.front()) + " " + p.file + ":" + std::to_string(p.line);
    return s;
}

static void firmware(const std::string& dir) {
    check("STM32 HAL's pairs", fw_text(fw_pins({{"main.h", slurp(dir + "/main.h")}})), "LED PA4 main.h:3; FPGA_IRQ PA5 main.h:5");
    check("a pair in two files, through another name",
          fw_text(fw_pins({{"a.h", "#define USER_LED_PIN LED2_PIN\n#define USER_LED_PORT GPIOC\n"}, {"b.h", "// x\n#define LED2_PIN GPIO_PIN_13 // the board's\n"}})), "USER_LED PC13 a.h:1");
    check("ESP-IDF, nRF, AVR, mbed, plain numbers",
          fw_text(fw_pins({{"p.c",
                            "#define BLINK_GPIO GPIO_NUM_5\n"
                            "#define NRF_LED NRF_GPIO_PIN_MAP(0,13)\n"
                            "#define STATUS_LED PB5\n"
                            "#define RELAY PA_5\n"
                            "const int kButtonPin = 3;\n"
                            "constexpr uint8_t LED_PIN{0};\n"
                            "static constexpr gpio_num_t LED = GPIO_NUM_2;\n"
                            "const LED_PIN_RS: u8 = 25;\n"
                            "#define LED_COUNT 8\n"
                            "#define PIN_COUNT 9\n"
                            "#define PIN_MASK (1 << 3)\n"
                            "#define LED_ON(x) set(x, 1)\n"
                            "int pin = 4;\n"}})),
          "BLINK_GPIO GPIO5 p.c:1; NRF_LED P0.13 p.c:2; STATUS_LED PB5 p.c:3; RELAY PA5 p.c:4; kButtonPin GPIO3 p.c:5; LED_PIN GPIO0 p.c:6; LED GPIO2 p.c:7; LED_PIN_RS GPIO25 p.c:8");
    auto line = [](std::string_view l, size_t col) {
        const FwPin p = fw_pin_on_line(l, col);
        return p.name.empty() ? std::string("none") : p.name;
    };
    check("a line's own pin", line("    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, 1);", 6) + " " + line("let led = Output::new(p.PB7, Level::High);", 0) + " " + line("x = y + 1;", 0), "PA5 PB7 none");
    check("the one nearest the cursor", line("swap(GPIOA, GPIO_PIN_1, GPIOB, GPIO_PIN_2);", 26), "PB2");
    check("a symbol's pin names", std::string(fw_pin_is("PA4/ADC_IN4", "PA4") ? "1" : "0") + (fw_pin_is("PC14-OSC32_IN", "PC14") ? "1" : "0") + (fw_pin_is("P0.13/AIN1", "P0.13") ? "1" : "0") + (fw_pin_is("IO25", "IO25") ? "1" : "0") +
                                      (fw_pin_is("GPIO25_ADC2", "GPIO25") ? "1" : "0") + (fw_pin_is("PA41", "PA4") ? "1" : "0") + (fw_pin_is("GPIO5", "IO5") ? "1" : "0"),
          "1111100");
}

static ChainSignal signal(const std::string& name, const std::string& pin, const std::string& file, u32 line) {
    ChainSignal g;
    g.name = name, g.words = {name}, g.file = file, g.line = line;
    if (!pin.empty()) g.pins = {pin};
    return g;
}

static std::string chain_text(const SignalChain& c) {
    // The steps in the order they are walked, from what nothing leads to.
    std::string s;
    std::vector<bool> to(c.steps.size());
    for (const ChainLink& l : c.links) to[l.to] = true;
    std::function<void(size_t, std::string)> go = [&](size_t i, std::string before) {
        before += (before.empty() ? "" : " > ") + c.steps[i].name;
        bool end = true;
        for (const ChainLink& l : c.links)
            if (l.from == i) end = false, go(l.to, before);
        if (end) s += (s.empty() ? "" : "; ") + before;
    };
    for (size_t i = 0; i < c.steps.size(); ++i)
        if (!to[i]) go(i, {});
    for (const std::string& n : c.notes) s += " (" + n + ")";
    return s;
}

static void chains(const std::string& dir) {
    const KicadDesign d = kicad_schematic(slurp(dir + "/led.kicad_sch"), [](const std::string&) { return std::string(); });
    const std::string pcb = slurp(dir + "/led.kicad_pcb");
    const KicadBoard b = kicad_board(pcb);
    ChainSource rtl, fw;
    rtl.name = "blinky", rtl.by_number = true;
    rtl.signals = {signal("clk", "", "blinky.v", 4), signal("led", "A11", "blinky.v", 5), signal("uart_tx", "B9", "blinky.v", 6), signal("irq", "C9", "blinky.v", 7)};
    fw.name = "firmware", fw.part = "STM32G030F6Px";
    fw.signals = {signal("LED", "PA4", "main.h", 3), signal("FPGA_IRQ", "PA5", "main.h", 5)};
    const ChainBoard on = chain_board(d, &b, {rtl, fw});
    check("the chips", on.chips[0].ref + " " + std::to_string(on.chips[0].found) + "/" + std::to_string(on.chips[0].asked) + on.chips[0].why + ", " + on.chips[1].ref + " " + std::to_string(on.chips[1].found) + "/" + std::to_string(on.chips[1].asked) + on.chips[1].why,
          "U1 3/3, U2 2/2");
    check("the LED from Verilog", chain_text(chain_signals(on, 0, {1})), "led > U1 pin A11 > /LED_FPGA > R1 > Net-(D1-A) > D1 > GND");
    check("the LED from the firmware", chain_text(chain_signals(on, 1, {0})), "LED > U2 pin 11 > /LED_MCU > R2 > Net-(D2-A) > D2 > GND");
    check("to the connector", chain_text(chain_signals(on, 0, {2})), "uart_tx > U1 pin B9 > /UART_TX > R3 > /HOST_RX > J1 pin 1");
    check("one chip to the other", chain_text(chain_signals(on, 0, {3})), "irq > U1 pin C9 > /IRQ > U2 pin 12 > FPGA_IRQ");
    check("and back", chain_text(chain_signals(on, 1, {1})), "FPGA_IRQ > U2 pin 12 > /IRQ > U1 pin C9 > irq");
    check("a port with no pin", chain_text(chain_signals(on, 0, {0})), "clk (clk has no pin set)");
    check("a net, to the signals on it", chain_text(chain_net(on, "/HOST_RX")), "/HOST_RX > J1 pin 1; /HOST_RX > R3 > /UART_TX > U1 pin B9 > uart_tx");
    check("a supply is not followed", chain_text(chain_net(on, "GND")), "GND");
    check("a net that is not there", chain_net(on, "/NOPE").why, "No net /NOPE in the schematic");

    // The constraint's pin wired to nothing, and one the chip has not.
    ChainSource odd = rtl;
    odd.signals[0].pins = {"A10"}, odd.signals[1].pins = {"Z99"};
    const ChainBoard wrong = chain_board(d, &b, {odd});
    check("a pin wired to nothing", chain_text(chain_signals(wrong, 0, {0})), "clk > U1 pin A10 (U1 pin A10, clk's, is connected to nothing on the board)");
    check("a pin the chip has not", chain_text(chain_signals(wrong, 0, {1})), "led (U1 has no pin Z99, which led is on)");
    ChainSource none = rtl;
    for (ChainSignal& g : none.signals) g.pins = {"Z99"};
    const ChainBoard nowhere = chain_board(d, nullptr, {none});
    check("no chip with the pins", nowhere.chips[0].ref + nowhere.chips[0].why, "no chip on the board has blinky's pins (Z99, Z99, ...)");

    // A layout behind its schematic: R1's pad 2 still on another net.
    std::string old = pcb;
    const size_t r1 = old.find("\"R1\""), pad = old.find("(pad \"2\"", r1), net = old.find("(net ", pad), end = old.find(')', net);
    old.replace(net, end - net, "(net 0 \"\"");
    const KicadBoard behind = kicad_board(old);
    const SignalChain c = chain_signals(chain_board(d, &behind, {rtl}), 0, {1});
    check("the layout does not agree", c.notes.empty() ? "" : c.notes[0], "R1 pad 2 is on no net on the layout, on /LED_FPGA in the schematic: update the board from the schematic");

    const DiagramPage page = chain_page(chain_signals(on, 0, {2}), "led", "/p");
    check("its page", page.title + "; " + page.heading + "; " + std::to_string(page.nodes.size()), "Signal: uart_tx; uart_tx on led; 6");
    check("its table", page.details.find("| Connector | J1 pin 1 | HOST |") != std::string::npos && page.details.find("| Through | R3 | 100 |") != std::string::npos);
    check("parts", std::string(chain_connector(d, "J1") ? "1" : "0") + (chain_connector(d, "U1") ? "1" : "0") + (chain_connector(d, "R1") ? "1" : "0"), "100");
}

static std::string bytes(std::string_view hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16));
    return out;
}

static std::string packets(const BoardPick& p, bool layout) {
    std::string s;
    for (const std::string& k : kicad_packets(p, layout)) s += (s.empty() ? "" : "; ") + k;
    return s;
}

static void messages() {
    check("a net", packets({"/LED", {}, {}}, true) + " " + packets({"/LED", {}, {}}, false), "$NET: \"/LED\" $NET: \"/LED\"");
    check("a pin, to the schematic", packets({"/LED", "R1", "2"}, false), "$NET: \"/LED\"; $PART: \"R1\" $PAD: \"2\"");
    check("a pin, to the layout: its net", packets({"/LED", "R1", "2"}, true), "$NET: \"/LED\"");
    check("nothing", packets({}, true), "$CLEAR\n");
    check("a name with a quote", packets({"a\"b", {}, {}}, true), "");
    auto read = [](std::string_view s) {
        const auto p = kicad_packet_read(s);
        return p ? pick_text(*p) : std::string("none");
    };
    check("KiCad's packets", read("$NET: \"/LED\"") + " " + read("$NETS: \"/A,/B\"") + " " + read("$PART: \"R1\" $PAD: \"2\"") + " " + read("$PART: \"U1\"") + " " + read("$CLEAR\n"), "/LED|| /A|| |R1|2 |U1| ||");
    check("its selection", read("$SELECT: 0,FR1") + " " + read("$SELECT: 1,PU1/A11,FR1") + " " + read("$SELECT: 0,PJ1/a{slash}b") + " " + read("$SELECT: 0,"), "|R1| |U1|A11 |J1|a/b ||");
    check("others", read("$CONFIG") + " " + read("") + " " + read("$PART:"), "none none none");

    // Its API: what KiCad 9.0.8 answered (its token and the ids as they were).
    const std::string token = "0a260a2430653530363734662d633534302d346365342d386530312d633331346239653636326561";
    const KicadApiReply open = kicad_api_reply(bytes(token + "120208011a680a42747970652e676f6f676c65617069732e636f6d2f6b696170692e636f6d6d6f6e2e636f6d6d616e64732e4765744f70656e446f63756d656e7473526573706f6e736512220a200803220d6c65642e6b696361645f7063622a0d0a036c656412062f772f6c6564"));
    const std::vector<KicadApiDoc> docs = kicad_api_boards(open.value);
    check("the board it has open", (open.ok ? open.type : open.error) + (docs.size() == 1 ? " " + docs[0].folder + " " + docs[0].project + " " + docs[0].board : ""), "GetOpenDocumentsResponse /w/led led led.kicad_pcb");
    const KicadApiReply sel = kicad_api_reply(
        bytes(token +
              "120208011ac8010a3b747970652e676f6f676c65617069732e636f6d2f6b696170692e636f6d6d6f6e2e636f6d6d616e64732e53656c656374696f6e526573706f6e73651288010a85010a2b747970652e676f6f676c65617069732e636f6d2f6b696170692e626f6172642e74797065732e547261636b12560a260a2465633131"
              "646266652d366464382d346134372d623766352d653039623738373064383733120a0898c6c43410808cfb291a0a08c0c6943010808cfb29220408f09309280130033a0a12082f484f53545f5258"));
    const std::vector<std::string> ids = kicad_api_selected(sel.value);
    check("a track selected there", ids.size() == 1 ? ids[0] : std::to_string(ids.size()), "ec11dbfe-6dd8-4a47-b7f5-e09b7870d873");
    const KicadApiReply no = kicad_api_reply(bytes(token + "12510805124d6e6f2068616e646c657220617661696c61626c6520666f722072657175657374206f662074797065206b696170692e636f6d6d6f6e2e636f6d6d616e64732e436c65617253656c656374696f6e"));
    check("a refusal", std::to_string(no.status) + " " + no.error, "5 no handler available for request of type kiapi.common.commands.ClearSelection");
    check("bytes cut short", !kicad_api_reply(bytes("0a26")).ok && kicad_api_selected(bytes("0a88")).empty() && kicad_api_boards("\xff\xff\xff").empty());
    KicadApiDoc doc;
    doc.raw = "D";
    const std::string type = "type.googleapis.com/kiapi.common.commands.ClearSelection";
    check("a request", kicad_api_request("ClearSelection", "") == bytes("0a061204") + "blit" + bytes("123c0a38") + type + bytes("1200"));
    check("items to select", kicad_api_selection(doc, {"id"}) == bytes("0a030a0144") + bytes("12040a026964"));
    const std::string frame = nng_request(5, "xyz");
    check("nng's frame", frame == bytes("01000000000000000780000005") + "xyz" && nng_length(frame) == 7 && nng_length("short") == 0 && nng_hello(0x30) == bytes("0053500000300000"));
}

// The link itself, against stand-ins for KiCad's editors on ports of the test's own.
static void linked() {
    std::string why;
    u16 port = 0;
    const int schematic = loopback_listen(0, &port, &why);
    const u16 layout_port = loopback_free_port();
    if (schematic < 0 || !layout_port) return check("a port for the test", why, "");
    ::setenv("BLIT_KICAD_PORTS", (std::to_string(layout_port) + "," + std::to_string(port)).c_str(), 1);
    ::setenv("KICAD_API_SOCKET", "/nonexistent/api.sock", 1);
    std::mutex mu;
    std::condition_variable cv;
    int told = 0;
    KicadLink link(kicad_link_options(""), [&] {
        const std::lock_guard l(mu);
        ++told;
        cv.notify_all();
    });
    std::vector<KicadEvent> got;
    auto next = [&](KicadEvent::Kind kind) {
        for (int turn = 0; turn < 50; ++turn) {
            for (KicadEvent& e : link.take()) got.push_back(std::move(e));
            for (size_t i = 0; i < got.size(); ++i)
                if (got[i].kind == kind) {
                    KicadEvent e = got[i];
                    got.erase(got.begin() + static_cast<std::ptrdiff_t>(i));
                    return e;
                }
            std::unique_lock l(mu);
            cv.wait_for(l, std::chrono::milliseconds(200), [&] { return told > 0; });
            told = 0;
        }
        return KicadEvent{};
    };
    check("the schematic editor found", next(KicadEvent::kState).words, "KiCad's schematic editor");
    // (Its packets go to the layout editor's port, which blit has while it does not run.)
    LoopbackEnd end;
    end.port = layout_port;
    const LoopbackConn c = loopback_dial_tcp(end, &why);
    check("blit listens in the other's place", c.in >= 0 ? "" : why, "");
    if (c.in >= 0) {
        const std::string s = "$PART: \"R1\" $PAD: \"2\"";
        (void)!::write(c.in, s.data(), s.size());
        ::close(c.in);
        check("chosen there", pick_text(next(KicadEvent::kPick).pick), "|R1|2");
    }
    link.choose({"/LED", {}, {}}, {});
    std::string heard;
    while (heard.empty()) {
        const int in = ::accept(schematic, nullptr, nullptr);
        if (in < 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        char b[256];
        for (int wait = 0; wait < 100 && heard.empty(); ++wait) {
            const ssize_t n = ::recv(in, b, sizeof b, 0);
            if (n == 0) break;
            if (n > 0) heard.append(b, static_cast<size_t>(n));
            else std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        ::close(in);
    }
    check("chosen here", heard, "$NET: \"/LED\"");
    ::close(schematic);
    check("the editor gone", next(KicadEvent::kState).words, "");
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/kicad/led";
    layout(dir);
    firmware(dir);
    chains(dir);
    messages();
    linked();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("kicadprobe: ok\n");
    return 0;
}
