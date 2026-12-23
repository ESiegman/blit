// Who has each device, one owner at a time (devicedesk.hpp): when two names
// are one device, which uses of it clash, a device borrowed from those who
// have it and given back, one taken for good, those who will not let go, and
// what a flash left said to whoever is given it back. The holders are lines
// in a log: no device, no program.
#include <cstdio>
#include <functional>
#include <map>
#include <string>

#include "build.hpp"
#include "devicedesk.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got, bool want) { check(what, std::string(got ? "yes" : "no"), std::string(want ? "yes" : "no")); }

namespace {

DeviceId dev(const char* usb, const char* serial, const char* kind, std::vector<std::string> ports = {}, const char* host = "") {
    return {.host = host, .usb = usb, .serial = serial, .kind = kind, .ports = std::move(ports), .address = {}};
}

DeviceClaim claim(DeviceId d, DevicePart part, const char* what) {
    DeviceClaim c;
    c.device = std::move(d), c.part = part, c.what = what;
    return c;
}

// A holder that keeps a log: what it holds by key, whether it answers at once.
struct Log {
    std::string text;
    void say(const std::string& s) { text += (text.empty() ? "" : ", ") + s; }
    std::string take() { return std::exchange(text, {}); }
};
struct Fake {
    std::string name;
    Log& log;
    DeviceDesk& desk;
    std::map<u64, DeviceClaim> has;
    bool later = false;  // (it lets go once `answer` is called)
    std::string refuses;
    std::vector<std::function<void()>> answers;
    Fake(std::string n, Log& l, DeviceDesk& d) : name(std::move(n)), log(l), desk(d) {
        desk.holder({
            .name = name,
            .claims =
                [this] {
                    std::vector<DeviceClaim> out;
                    for (const auto& [k, c] : has) out.push_back(c), out.back().key = k;
                    return out;
                },
            .let_go =
                [this](const DeviceClaim& c, std::function<void(std::string)> gone) {
                    if (!refuses.empty()) return gone(refuses);
                    auto now = [this, k = c.key, gone = std::move(gone)] {
                        log.say(name + " lets go");
                        has.erase(k);
                        gone({});
                    };
                    if (later) answers.push_back(now);
                    else now();
                },
            .take_back =
                [this](const DeviceClaim& c, const DeviceLeft& left) {
                    has[c.key] = c;
                    log.say(name + (left.how == DeviceAfter::kAsWas ? " again" : left.how == DeviceAfter::kNewProgram ? " again, new " + left.program : " again, unknown"));
                },
        });
    }
    void answer() {
        for (auto& f : std::exchange(answers, {})) f();
    }
};

}  // namespace

int main() {
    using enum DevicePart;
    // One device, or two.
    const DeviceId arm = dev("0483:374e", "004D0028", "stlink", {"/dev/ttyACM0"});
    check("the same serial number", same_device(arm, dev("", "004D0028", "")), true);
    check("another serial number", same_device(arm, dev("0483:374e", "00FF0001", "stlink")), false);
    check("a port of it", same_device(arm, dev("", "", "", {"/dev/ttyACM0"})), true);
    check("another port", same_device(arm, dev("", "", "", {"/dev/ttyACM1"})), false);
    check("only its kind known", same_device(arm, dev("", "", "stlink")), true);
    check("another kind", same_device(arm, dev("", "", "jlink")), false);
    check("on another machine", same_device(arm, dev("0483:374e", "004D0028", "stlink", {"/dev/ttyACM0"}, "box")), false);
    DeviceId net;
    net.address = "192.168.1.50:5025";
    check("an address", same_device(net, net), true);
    check("an address and a probe", same_device(net, arm), false);

    // Which uses clash.
    const DeviceClaim debugging = claim(arm, kDebug, "debugging fw"), monitor = claim(dev("", "004D0028", "", {"/dev/ttyACM0"}), kPort, "the serial monitor on ttyACM0"),
                      flash = claim(arm, kWhole, "flashing fw");
    check("a debugger and a monitor share a probe", device_clash(debugging, monitor), false);
    check("a flash and a debugger", device_clash(flash, debugging), true);
    check("a flash and a monitor", device_clash(monitor, flash), true);
    check("two debuggers", device_clash(debugging, debugging), true);
    DeviceId two = dev("0403:6010", "210319", "ftdi", {"/dev/ttyUSB0", "/dev/ttyUSB1"});
    DeviceId first = two, second = two;
    first.ports = {"/dev/ttyUSB0"}, second.ports = {"/dev/ttyUSB1"};
    check("two ports of one cable", device_clash(claim(first, kPort, ""), claim(second, kPort, "")), false);
    check("a board that says nothing of its probe", device_clash(claim({}, kWhole, ""), debugging), true);
    check("but no serial monitor's", device_clash(claim({}, kWhole, ""), monitor), false);

    // A board's device: its probe and port; an FPGA's by its flash tool alone.
    Board b;
    b.probe = "004D0028", b.probe_kind = "stlink", b.probe_usb = "0483:374e", b.port = "/dev/no-such-port";
    check("a board's", same_device(board_device(b, {}), arm), true);
    Board f;
    f.flash = "openfpgaloader";
    check("an FPGA's cable", board_device(f, "box").host + " " + board_device(f, "box").kind, "box ftdi");
    check("a folder's machine", device_host("ssh://box/home/x/fw") + "," + device_host("/home/x/fw"), "box,");

    // A flash during a debug session, with a serial monitor, neither closed by hand.
    for (const bool later : {false, true}) {
        Log log;
        DeviceDesk desk;
        Fake dbg("debugger", log, desk), serial("serial", log, desk);
        dbg.has[1] = debugging, serial.has[7] = monitor;
        dbg.later = later;
        check("who is in the way", desk.in_the_way(flash), "debugging fw and the serial monitor on ttyACM0");
        check("but one", desk.in_the_way(flash, "serial"), "debugging fw");
        u64 loan = 0;
        desk.borrow(flash, [&](u64 id, const std::string& why) {
            loan = id;
            log.say(id ? "flash" : "no: " + why);
        });
        if (later) {
            check("not before the debugger has gone", log.take(), "serial lets go");
            desk.look();
            check("nor is it given back meanwhile", log.take(), "");
            dbg.answer();
            check("then", log.take(), "debugger lets go, flash");
        } else {
            check("at once", log.take(), "debugger lets go, serial lets go, flash");
        }
        check("the loan's claim", desk.claims().size() == 1 ? desk.claims().front().what : "?", "flashing fw");
        std::string second_flash;
        desk.borrow(flash, [&](u64 id, const std::string& why) { second_flash = id ? "had" : why; });
        check("a second flash meanwhile", second_flash, "The device is in use: flashing fw");
        // (Something else of the same device begun meanwhile waits for it.)
        desk.give_back(loan, {DeviceAfter::kNewProgram, "/fw/app.elf"});
        check("given back", log.take(), "debugger again, new /fw/app.elf, serial again, new /fw/app.elf");
        check("as it was", desk.in_the_way(flash), "debugging fw and the serial monitor on ttyACM0");
        check("nobody waits", desk.waiting() || desk.lending(), false);
    }

    // The same for an FPGA's cable: Vivado's hardware session and a monitor on its second port.
    {
        Log log;
        DeviceDesk desk;
        Fake ila("ila", log, desk), serial("serial", log, desk);
        ila.has[1] = claim(dev("", "", "ftdi"), kDebug, "Vivado's hardware session");
        serial.has[2] = claim(second, kPort, "the serial monitor on ttyUSB1");
        Board board;
        board.flash = "openfpgaloader", board.probe = "210319";
        desk.borrow(board_claim(board, "/hdl", "programming top"), [&](u64 id, const std::string&) {
            log.say("program");
            desk.give_back(id, DeviceAfter::kUnknown);
        });
        check("an FPGA's cable", log.take(), "ila lets go, serial lets go, program, ila again, unknown, serial again, unknown");
    }

    // One that cannot be asked, one that would not, and those that did let go given it back.
    {
        Log log;
        DeviceDesk desk;
        Fake dbg("debugger", log, desk), meter("ppk2", log, desk);
        dbg.has[1] = debugging, meter.has[1] = claim(arm, kDebug, "the current recorded");
        meter.has[1].busy = "it is recording";
        std::string said;
        desk.borrow(flash, [&](u64 id, const std::string& why) { said = id ? "had" : why; });
        check("a recording is not cut short", said, "The device is in use: the current recorded (it is recording)");
        check("and nobody was asked", log.take(), "");
        meter.has[1].busy.clear(), meter.refuses = "it would not";
        desk.borrow(flash, [&](u64 id, const std::string& why) { said = id ? "had" : why; });
        check("one that would not", said, "it would not");
        check("the others have it again", log.take(), "debugger lets go");
        check("once nobody else does", desk.waiting(), true);
        meter.has.clear();
        desk.look();
        check("now", log.take(), "debugger again");
    }

    // Taken for good: whoever had it waits until it is free.
    {
        Log log;
        DeviceDesk desk;
        Fake dbg("debugger", log, desk), rtt("rtt", log, desk);
        rtt.has[3] = claim(arm, kDebug, "RTT");
        DeviceClaim want = debugging;
        want.holder = "debugger";
        desk.take(want, [&](const std::string& why) {
            log.say(why.empty() ? "session" : why);
            dbg.has[1] = debugging;
        });
        check("taken", log.take(), "rtt lets go, session");
        desk.look();
        check("RTT waits", log.take() + desk.dump(), "debug: debugging fw | waits: RTT");
        dbg.has.clear();
        desk.look();
        check("and has it after", log.take(), "rtt again");
        // Stopped by hand while it waits: not begun again.
        desk.take(want, [&](const std::string&) { dbg.has[1] = debugging; });
        desk.forget("rtt", 3);
        dbg.has.clear();
        desk.look();
        check("forgotten", log.take(), "rtt lets go");
        // Next, but not there yet: nothing is given back over it.
        desk.wait([&] {
            DeviceClaim c = claim(arm, kDebug, "RTT");
            c.holder = "rtt", c.key = 3;
            dbg.has[1] = debugging, dbg.has[1].waiting = true;
            return c;
        }());
        check("one waiting to begin comes first", log.take() + "/" + desk.in_the_way(flash), "/");
        dbg.has.clear();
        desk.look();
        check("then the other", log.take(), "rtt again");
        // Let go of for good (the Devices tab's x).
        DeviceClaim c = desk.claims().front();
        desk.end(c, [&](const std::string& why) { log.say("ended" + why); });
        desk.look();
        check("ended", log.take() + "/" + desk.dump(), "rtt lets go, ended/nothing held");
    }

    // A second flash before the first's monitor has its port again: it is
    // told what the last one left.
    {
        Log log;
        DeviceDesk desk;
        Fake serial("serial", log, desk), other("other", log, desk);
        serial.has[7] = monitor;
        u64 one = 0;
        desk.borrow(flash, [&](u64 id, const std::string&) { one = id; });
        other.has[1] = claim(dev("", "004D0028", "", {"/dev/ttyACM0"}), kPort, "another's");
        desk.give_back(one, DeviceAfter::kAsWas);
        desk.borrow(flash, [&](u64 id, const std::string&) { one = id; });
        desk.give_back(one, {DeviceAfter::kNewProgram, "b.elf"});
        other.has.clear();
        desk.look();
        check("the last flash's word", log.take(), "serial lets go, other lets go, other again, new b.elf, serial again, new b.elf");
    }

    // A script has the monitor's port while a flash needs it: the script has
    // it again after, and the monitor goes on waiting for the script.
    {
        Log log;
        DeviceDesk desk;
        Fake serial("serial", log, desk), scripts("scripts", log, desk);
        serial.has[7] = monitor;
        DeviceClaim want = monitor;
        want.holder = "scripts", want.key = 1;
        desk.take(want, [&](const std::string&) { scripts.has[1] = want; });
        u64 one = 0;
        desk.borrow(flash, [&](u64 id, const std::string&) { one = id; });
        desk.give_back(one, DeviceAfter::kAsWas);
        check("whoever had it last has it again", log.take() + "/" + desk.dump(), "serial lets go, scripts lets go, scripts again/port: the serial monitor on ttyACM0 | waits: the serial monitor on ttyACM0");
        scripts.has.clear();
        desk.look();
        check("then the other", log.take(), "serial again");
    }

    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
