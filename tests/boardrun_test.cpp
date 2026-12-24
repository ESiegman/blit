// A board script planned and run (boardrun.hpp) with no simulator: the
// names it uses found in a devicetree, what a simulator cannot do said
// before it starts, and then the run, the board played here a line at a
// time. And the simulators' own words (boardsim.hpp): what Renode's
// monitor is told and answers, QEMU's command line and devices, gdb's packets.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>

#include "boardsim.hpp"
#include "dtfind.hpp"
#include "gdbpacket.hpp"

using namespace blit;

static int failed = 0;
static std::string g_dir;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static std::string joined(const std::vector<std::string>& v, const char* by = " ") {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : by) + x;
    return s;
}

static const DtTree& tree(std::string_view named) {
    const std::string name(named);
    static std::map<std::string, DtTree> all;
    if (!all.contains(name)) {
        const DtLoaded l = dt_load(dt_source_of(g_dir + "/" + name), {});
        check(name + " is read", l.ok ? "" : l.why, "");
        all[name] = l.tree;
    }
    return all[name];
}
static const std::vector<const SimModels*> kRows{&sim_models()};
static const SimBoard& board(std::string_view named) {
    const std::string name(named);
    static std::map<std::string, SimBoard> all;
    if (!all.contains(name)) all[name] = sim_board(tree(name), kRows, {});
    return all[name];
}
static SimLook look() {
    SimLook l;
    l.symbol = [](const std::string& name) { return name == "mode" ? std::optional<u64>(0x20000010) : std::nullopt; };
    l.read = [](const std::string& path, std::string* text, std::string* why) {
        if (path == "warm.csv") return *text = "time,celsius\n0,25.5\n1,28\n", true;
        if (path == "gps.txt") return *text = "$GPGGA,1\r\n$GPGGA,2\n", true;
        return *why = "there is none", false;
    };
    return l;
}
static const SimCan& can(std::string_view name) {
    for (const SimKind& k : sim_kinds())
        if (k.can.name == name) return k.can;
    std::printf("FAIL: no simulator %s\n", std::string(name).c_str());
    std::exit(1);
}
static SimPlan plan(const std::string& script, const std::string& dts = "arm.dts", std::string_view on = "renode") { return sim_plan(sim_script_read(script), tree(dts), kRows, board(dts), can(on), look()); }

static void planned() {
    const SimPlan p = plan("device modem on modem\n    \"A\" -> \"B\"\npress sw0\nstick bit 11 of mode high\nset uart4+0x1c = 1\n");
    check("problems", p.problems.empty() ? "" : p.problems[0].message, "");
    check("its ports, the console first", joined(p.uart_names), "usart1 uart4");
    check("the buttons", p.buttons.size() == 1 ? std::to_string(p.buttons[0].pin) + (p.buttons[0].active_low ? " low" : "") : "?", "13 low");
    char b[40];
    std::snprintf(b, sizeof b, "0x%llx.%d 0x%llx", static_cast<unsigned long long>(p.ops.at(1).at), p.ops.at(1).bit, static_cast<unsigned long long>(p.ops.at(2).at));
    check("a variable's bit, a device's register", b, "0x20000011.3 0x40004c1c");

    const auto wrong = [](const std::string& script, const std::string& part, const std::string& dts = "arm.dts", std::string_view on = "renode") {
        const SimPlan w = plan(script, dts, on);
        if (w.problems.empty() || !w.problems[0].message.contains(part)) check(script + " on " + std::string(on), w.problems.empty() ? "no problem" : w.problems[0].message, part);
    };
    wrong("press sw9", "the devicetree has no sw9");
    wrong("press usart1", "is on no pin");
    wrong("press gpioc.16", "gpioc has pins 0 to 15");
    wrong("set usart1.3 high", "usart1 (st,stm32-usart) is no GPIO port");
    wrong("send gpioc \"x\"", "is no serial port");
    wrong("stick bit 1 of nothing high", "no address, no variable of the program and no device: nothing");
    wrong("set hts221 temperature 20", "blit has no Renode model of hts221 (st,hts221): say its registers");
    wrong("set tmp108 0x00 = 1f", "has a model of its own: say its channels", "thermo-arm.dts");
    wrong("feed sw0 from none.csv every 1ms", "none.csv: there is none");
    wrong("console uart9\nwait 1s", "the devicetree has no uart9");
    // What QEMU cannot do, said for its lines alone.
    wrong("stick bit 1 of uart4+0x1c high", "QEMU can hold a bit of memory, not a register's: 0x40004c1c", "arm.dts", "qemu");
    wrong("drop 1 reply from tmp105", "QEMU has no faults on a bus", "lm3s.dts", "qemu");
    wrong("set tmp105 pressure 3", "QEMU's tmp105 has Temperature, not Pressure", "lm3s.dts", "qemu");
    wrong("set tmp108 temperature 3", "QEMU has no tmp108", "thermo-arm.dts", "qemu");
    check("another simulator's line", std::to_string(plan("renode: stick bit 1 of uart4+0x1c high", "arm.dts", "qemu").problems.size()), "0");
}

// The actions and what is said, as a line each.
struct Play {
    BoardRun run;
    const DtTree& t;
    std::string did, said;
    explicit Play(const std::string& script, const std::string& dts = "arm.dts", std::string_view on = "renode") : run(plan(script, dts, on)), t(tree(dts)) {
        const SimPlan p = plan(script, dts, on);
        if (!p.problems.empty()) check(script, p.problems[0].message, "no problem");
        run.start(0);
        take();
    }
    void take() {
        for (const SimAction& a : run.actions()) {
            static constexpr const char* kNames[] = {"pin", "send", "channel", "register", "write", "drop", "plug", "stick", "free", "off", "on", "monitor"};
            did += kNames[a.kind];
            if (a.node >= 0) did += " " + t.title(a.node);
            if (a.kind == SimAction::kPin) did += "." + std::to_string(a.pin);
            if (a.kind == SimAction::kPin || a.kind == SimAction::kPlug || a.kind == SimAction::kStick) did += a.high ? " 1" : " 0";
            if (!a.text.empty()) did += " " + sim_shown(a.text);
            if (a.kind == SimAction::kChannel) did += " " + std::to_string(static_cast<int>(a.value * 10));
            if (a.count) did += " " + std::to_string(a.count);
            did += "\n";
        }
        for (const BoardRun::Said& s : run.said()) said += std::string(1, "-+!|"[s.kind]) + std::to_string(s.line) + " " + s.text + "\n";
    }
    void at(double ms) { run.look(static_cast<u64>(ms * 1e6)), take(); }
    void hears(size_t uart, std::string_view text, double ms) { run.heard(uart, text, static_cast<u64>(ms * 1e6)), take(); }
    std::string done() { return std::exchange(did, {}); }
    std::string words() { return std::exchange(said, {}); }
    std::string end() const { return !run.over() ? "running" : run.passed() ? "passed" : "failed"; }
};

static void buttons() {
    Play p("press sw0 for 80ms\nwait 100ms\nstick sw0 low\npress sw0\nrelease sw0\nfree sw0\nset gpioa.4 high\nset sw0 on\n");
    check("up at the start, then down", p.done(), "pin gpioc.13 1\npin gpioc.13 0\n");
    check("until", std::to_string(p.run.next()), "80000000");
    p.at(80);
    check("let go", p.done(), "pin gpioc.13 1\n");
    p.at(100);
    // (Stuck, a press of it changes nothing; freed, it is as it was last.)
    check("stuck", p.done(), "pin gpioc.13 0\npin gpioc.13 1\npin gpioa.4 1\npin gpioc.13 0\n");
    check("the end", p.end(), "passed");
}

static void devices() {
    Play p("device modem on uart4\n    \"AT\\r\" -> \"OK\\r\\n\" after 5ms\n    \"AT+CSQ\\r\" -> \"+CSQ: 21\\r\\n\"\n"
           "wait 50ms\ndrop 1 reply from modem\nwait 50ms\nunplug modem for 20ms\nwait 50ms\n");
    p.done(), p.words();
    p.hears(1, "A", 1), p.hears(1, "T\r", 2);
    check("not yet", p.done(), "");
    p.at(7);
    check("an answer", p.done(), "send uart4 OK\\r\\n\n");
    p.hears(1, "AT+CSQ\r", 8), p.at(8);
    check("the longer rule", p.done(), "send uart4 +CSQ: 21\\r\\n\n");
    p.at(50), p.words();
    p.hears(1, "AT\r", 60), p.at(70);
    check("dropped", p.done() + p.words(), "-2 modem: a reply dropped, \"OK\\r\\n\"\n");
    p.hears(1, "AT\r", 71), p.at(76);
    check("the next one comes", p.done(), "send uart4 OK\\r\\n\n");
    p.at(100), p.words();
    p.hears(1, "AT\r", 101), p.at(110);
    check("unplugged", p.done() + p.words(), "");
    p.at(120);
    check("plugged in", p.words(), "-7 modem plugged in\n");
    p.hears(1, "AT\r", 121), p.at(126);
    check("answers again", p.done(), "send uart4 OK\\r\\n\n");
    p.at(150);
    check("the end", p.end(), "passed");
}

static void expects() {
    Play p("expect \"ready\" within 200ms\nexpect \"go\"\nnever \"HardFault\"\nwait 1s\n");
    p.hears(0, "boot\r\nrea", 10);
    check("lines whole", p.words(), "|0 boot\n");
    p.hears(0, "dy, go\r\n", 20);
    check("both of one line", p.words(), "|0 ready, go\n+1 \"ready\" came, after 20ms\n+2 \"go\" came, after 0ms\n");
    p.hears(0, "Hard", 30);
    check("half of it", p.end(), "running");
    p.hears(0, "Fault", 40);
    check("never", p.end() + ": " + p.words(), "failed: |0 HardFault\n!3 \"HardFault\" came, which it never should\n");

    Play late("wait 10ms\nexpect \"ready\" within 200ms\n");
    late.at(10), late.at(209);
    check("in time yet", late.end(), "running");
    late.at(210);
    check("too late", late.end() + ": " + late.words(), "failed: !2 \"ready\" did not come within 200ms\n");

    Play stopped("wait 1s\n");
    stopped.run.stop("Renode ended", 5), stopped.take();
    check("its simulator gone", stopped.end() + ": " + stopped.words(), "failed: !1 Renode ended\n");
}

static void sensors() {
    Play p("feed tmp108 temperature from warm.csv column celsius every 100ms\nfeed uart4 from gps.txt every 50ms\nwait 120ms\ndrop 2 replies from tmp108\nunplug tmp108\nplug tmp108\nbrownout 30ms\n", "thermo-arm.dts");
    check("the first of each", p.done(), "pin gpioc.13 1\nchannel tmp108 Temperature 255\nsend uart4 $GPGGA,1\\r\\n\n");
    p.at(50), p.at(100);
    check("the next ones", p.done(), "send uart4 $GPGGA,2\\r\\n\nchannel tmp108 Temperature 280\n");
    p.at(120);
    check("on the bus", p.done(), "drop tmp108 2\nplug tmp108 0\nplug tmp108 1\noff\n");
    check("off", p.run.powered() ? "on" : "off", "off");
    p.at(150);
    // (Pins and what is measured outlast the supply, the board's memory does not.)
    check("the supply back", p.done(), "on\npin gpioc.13 1\nchannel tmp108 Temperature 280\n");
    check("the end", p.end(), "passed");

    Play q("set tmp105 temperature -4.5\n", "lm3s.dts", "qemu");
    check("QEMU's own unit", q.done(), "channel tmp105 temperature -45000\n");
}

static void renode() {
    const SimBoard& b = board("thermo-arm.dts");
    const DtTree& t = tree("thermo-arm.dts");
    const auto told = [&](const SimAction& a) { return joined(renode_commands(a, b, [](int) { return 1; }), "; "); };
    const int port = dt_named(t, "gpioc"), sensor = dt_named(t, "tmp108");
    check("a pin", told({.kind = SimAction::kPin, .node = port, .pin = 13, .high = true, .text = {}}), "blit Level sysbus.gpioc 13 true -1");
    check("bytes", told({.kind = SimAction::kSend, .node = dt_named(t, "uart4"), .text = "OK\r\n"}), "blit Put 1 \"4f4b0d0a\"");
    check("a channel", told({.kind = SimAction::kChannel, .node = sensor, .text = "Temperature", .value = -4.5}), "blit Channel \"tmp108\" \"Temperature\" \"-4.5\"");
    check("a reply", told({.kind = SimAction::kDrop, .node = sensor, .text = {}, .count = 2}), "blit Drop \"tmp108\" 2");
    check("a bit", told({.kind = SimAction::kStick, .high = true, .text = {}, .at = 0x40021001, .bit = 6}), "blit Stick sysbus 0x40021001 6 true");

    const std::string raw = "sysbus ReadDoubleWord 0x10\n\r0x00000020\r\r\n(blit) ";
    check("whole", std::to_string(renode_ready(raw)) + std::to_string(renode_ready(raw.substr(0, 40))) + std::to_string(renode_ready("(monitor) ")) + std::to_string(renode_ready("a (note) ")), "1010");
    check("an answer", renode_answer(raw, "sysbus ReadDoubleWord 0x10"), "0x00000020");
    check("no error", renode_error("0x00000020"), "");
    check("an error", renode_error("There was an error executing command 'blit Tap'\nthere is no device at this address"), "there is no device at this address");
    check("no such thing", renode_error("No such command or device: sysbus.x"), "No such command or device: sysbus.x");
    check("the version", renode_version("Renode, version 1.17.1 (1.17.1+20261123gite91f8232b)"), "1.17.1");
    const SimHeard heard = renode_heard("<0:41 0:54 1:0d 0:0a >");
    std::string all;
    for (const auto& [uart, bytes] : heard) all += std::to_string(uart) + "=" + sim_shown(bytes) + " ";
    check("what was printed", all, "0=AT 1=\\r 0=\\n ");
    check("nothing printed", std::to_string(renode_heard("<>").size()), "0");
}

static void qemu() {
    const std::vector<QemuRegion> r = {{0, 0x100000000, "/machine/unattached/system[0]"}, {0x40000000, 0x100000, "/machine/soc/apb[0]"}, {0x40013800, 0x400, "/machine/soc/usart[0]/stm32l4x5-usart[0]"}};
    check("the device at an address", qemu_at(r, 0x4001381c), "/machine/soc/usart[0]");
    check("none there", qemu_at({r[2]}, 0x50000000), "");
    QemuStart s;
    s.program = "qemu-system-riscv32", s.machine = "sifive_e", s.elf = "/b/a.elf", s.dir = "/t", s.serials = 1, s.devices = {"tmp105,bus=i2c"}, s.bare = true;
    check("how it is started", joined(qemu_argv(s)),
          "qemu-system-riscv32 -M sifive_e -display none -monitor none -bios none -kernel /b/a.elf -S -qmp unix:/t/qmp,server=on,wait=off -qtest unix:/t/qtest,server=on,wait=off -qtest-log none "
          "-chardev socket,id=blit0,path=/t/blit0,server=on,wait=off -serial chardev:blit0 -device tmp105,bus=i2c");
    check("a packet", gdb_packet("Z2,20000010,1"), "$Z2,20000010,1#98");
    std::string in = "+$OK#9a+$T05thr", body;
    check("the next one", gdb_packet_next(&in, &body) ? body : "none", "OK");
    check("half of one", gdb_packet_next(&in, &body) ? body : "none", "none");
    in += "ead:01;#07";
    check("the rest of it", gdb_packet_next(&in, &body) ? body : "none", "T05thread:01;");
}

static void command_line() {
    BoardSimAsk ask;
    std::string why;
    const std::vector<std::string> args{"a.simscript", "--with", "qemu", "--with", "renode", "--elf", "b.elf", "--board", "c.dts", "--board", "d.overlay", "--root", "/p"};
    check("read", board_sim_args(args, &ask, &why) ? "" : why, "");
    check("its parts", ask.script + " " + joined(ask.with) + " " + ask.elf + " " + joined(ask.board) + " " + ask.root, "a.simscript qemu renode b.elf c.dts d.overlay /p");
    BoardSimAsk again;
    const std::vector<std::string> argv = board_sim_argv(ask);
    check("written and read again", board_sim_args({argv.begin() + 1, argv.end()}, &again, &why) ? joined(board_sim_argv(again)) : why, joined(argv));
    const auto wrong = [](const std::vector<std::string>& a, const std::string& part) {
        BoardSimAsk x;
        std::string w;
        if (board_sim_args(a, &x, &w) || !w.contains(part)) check(joined(a), w, part);
    };
    wrong({}, "a script is needed");
    wrong({"a", "b"}, "one script at a time");
    wrong({"a", "--with", "bochs"}, "no simulator is called bochs");
    wrong({"a", "--elf"}, "--elf needs");
    wrong({"a", "--fast"}, "--fast is not known");
    SimScript s = sim_script_read("run on renode bochs\nwait 1s\nbochs: wait 1s\n");
    sim_script_names(&s);
    check("names of no simulator", std::to_string(s.problems.size()) + " " + std::to_string(s.problems.back().line), "2 3");
}

int main(int argc, char** argv) {
    g_dir = std::filesystem::absolute(argc > 1 ? argv[1] : "tests/boardsim").string();
    planned();
    buttons();
    devices();
    expects();
    sensors();
    renode();
    qemu();
    command_line();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
