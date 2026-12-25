// Who holds a device or a port (holders.hpp), read from canned text: what
// is asked, lsof -F's fields, Linux's /proc/net/tcp and udp with each
// process's open files and ps, the script's two ways told apart, and what a
// process was started as.
#include <cstdio>
#include <string>

#include "holders.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string list(const std::vector<Holder>& hs) {
    std::string out;
    for (const Holder& h : hs) out += std::to_string(h.pid) + " " + h.command + " " + h.user + " " + h.fd + " " + h.what + "|";
    return out;
}

static std::string asked(const char* typed) {
    HoldQuery q;
    std::string why;
    if (!hold_query(typed, &q, &why)) return "no: " + why;
    return (q.port ? "port " + (q.proto.empty() ? std::string("any") : q.proto) + " " + std::to_string(q.number) : "path " + q.path) + " = " + q.said();
}

int main() {
    // What is asked.
    check(":3333", asked(" :3333 "), "port any 3333 = :3333");
    check("3333", asked("3333"), "port any 3333 = :3333");
    check("tcp:", asked("TCP:2331"), "port tcp 2331 = tcp:2331");
    check("udp:", asked("udp:5353"), "port udp 5353 = udp:5353");
    check("a device", asked("/dev/ttyACM0"), "path /dev/ttyACM0 = /dev/ttyACM0");
    check("a pattern", asked("/dev/cu.usbmodem*"), "path /dev/cu.usbmodem* = /dev/cu.usbmodem*");
    check("too big", asked(":70000"), "no: Not a port (:3333, udp:5353) nor a device's path (/dev/ttyACM0): :70000");
    check("words", asked("openocd"), "no: Not a port (:3333, udp:5353) nor a device's path (/dev/ttyACM0): openocd");
    check("nothing", asked("  "), "no: Nothing asked");

    // lsof -F pcLftPnT: a gdb server listening and a gdb connected to it;
    // a process with two files.
    const char* lsof =
        "p4242\ncopenocd\nLeren\nf5u\ntIPv4\nPTCP\nn127.0.0.1:3333\nTST=LISTEN\nTQR=0\nTQS=0\n"
        "f6u\ntIPv4\nPTCP\nn127.0.0.1:3333->127.0.0.1:51234\nTST=ESTABLISHED\n"
        "p4300\ncarm-none-eabi-gdb\nLeren\nf9u\ntIPv4\nPTCP\nn127.0.0.1:51234->127.0.0.1:3333\nTST=ESTABLISHED\n";
    check("lsof: ports", list(holders_from_lsof(lsof)),
          "4242 openocd eren 5u TCP 127.0.0.1:3333 (LISTEN)|4242 openocd eren 6u TCP 127.0.0.1:3333->127.0.0.1:51234 (ESTABLISHED)|"
          "4300 arm-none-eabi-gdb eren 9u TCP 127.0.0.1:51234->127.0.0.1:3333 (ESTABLISHED)|");
    check("lsof: a device", list(holders_from_lsof("p77\ncscreen\nLroot\nf3u\ntCHR\nn/dev/cu.usbmodem1101\n")), "77 screen root 3u /dev/cu.usbmodem1101|");
    check("lsof: UDP, no state", list(holders_from_lsof("p9\ncmDNSResponder\nL_mdnsresponder\nf7u\ntIPv6\nPUDP\nn*:5353\n")), "9 mDNSResponder _mdnsresponder 7u UDP *:5353|");
    check("lsof: nothing", list(holders_from_lsof("")), "");

    // Linux's own files.
    const char* tcp =
        "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
        "   0: 0100007F:0D05 00000000:0000 0A 00000000:00000000 00:00000000 00000000  1000        0 31337 1 0000000000000000 100 0 0 10 0\n"
        "   1: 0100007F:C7F2 0100007F:0D05 01 00000000:00000000 00:00000000 00000000  1000        0 31338 1 0000000000000000 20 4 30 10 -1\n"
        "   2: 00000000:0016 00000000:0000 0A 00000000:00000000 00:00000000 00000000     0        0 999 1 0000000000000000 100 0 0 10 0\n";
    const char* tcp6 =
        "  sl  local_address                         remote_address                        st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
        "   0: 00000000000000000000000001000000:0D05 00000000000000000000000000000000:0000 0A 00000000:00000000 00:00000000 00000000  1000        0 31339 1 0000000000000000 100 0 0 10 0\n";
    std::string got;
    for (const NetSocket& s : proc_net_read(std::string(tcp) + tcp6, "TCP")) got += s.local + " " + s.remote + " " + s.state + " " + std::to_string(s.inode) + "|";
    check("/proc/net/tcp", got, "127.0.0.1:3333 *:0 LISTEN 31337|127.0.0.1:51186 127.0.0.1:3333 ESTABLISHED 31338|*:22 *:0 LISTEN 999|[::1]:3333 *:0 LISTEN 31339|");
    const std::string proc = std::string("blit-tcp\n") + tcp + tcp6 +
                             "blit-udp\n  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode ref pointer drops\n"
                             "  5: 00000000:14E9 00000000:0000 07 00000000:00000000 00:00000000 00000000   100        0 555 2 0000000000000000 0\n"
                             "blit-fd\n/proc/4242/fd/0 /dev/null\n/proc/4242/fd/5 socket:[31337]\n/proc/4242/fd/7 socket:[31339]\n/proc/4300/fd/9 socket:[31338]\n"
                             "/proc/88/fd/3 /dev/ttyACM0\n/proc/88/fd/4 /dev/ttyUSB1\n/proc/90/fd/12 socket:[555]\n/proc/1/fd/3 socket:[999]\n"
                             "blit-ps\n    1 root     /sbin/init\n   88 eren     /usr/bin/picocom -b 115200 /dev/ttyACM0\n   90 avahi    avahi-daemon: running\n"
                             " 4242 eren     /usr/local/bin/openocd -f board.cfg\n 4300 eren     arm-none-eabi-gdb fw.elf\n";
    HoldQuery q;
    std::string why, from;
    if (!hold_query(":3333", &q, &why)) check("asked", why, "");
    check("/proc: a port", list(holders_from_proc(proc, q)),
          "4242 openocd eren 5 TCP 127.0.0.1:3333 (LISTEN)|4242 openocd eren 7 TCP [::1]:3333 (LISTEN)|4300 arm-none-eabi-gdb eren 9 TCP 127.0.0.1:51186->127.0.0.1:3333 (ESTABLISHED)|");
    if (!hold_query("udp:5353", &q, &why)) check("asked", why, "");
    check("/proc: UDP", list(holders_from_proc(proc, q)), "90 avahi-daemon: avahi 12 UDP *:5353|");
    if (!hold_query("tcp:5353", &q, &why)) check("asked", why, "");
    check("/proc: TCP only", list(holders_from_proc(proc, q)), "");
    if (!hold_query("/dev/ttyACM0", &q, &why)) check("asked", why, "");
    check("/proc: a device", list(holders_from_proc(proc, q)), "88 picocom eren 3 /dev/ttyACM0|");
    if (!hold_query("/dev/tty[AU]*", &q, &why)) check("asked", why, "");
    check("/proc: a pattern", list(holders_from_proc(proc, q)), "88 picocom eren 3 /dev/ttyACM0|88 picocom eren 4 /dev/ttyUSB1|");

    // (A device's other name, and a pattern of them, by what readlink says they lead to.)
    const std::string by_id = "blit-path\n/dev/ttyACM0\n" + proc;
    if (!hold_query("/dev/serial/by-id/usb-probe-if00", &q, &why)) check("asked", why, "");
    check("/proc: a link to it", list(holders_from_proc(by_id, q)), "88 picocom eren 3 /dev/ttyACM0|");
    if (!hold_query("/dev/serial/by-id/*", &q, &why)) check("asked", why, "");
    check("/proc: a pattern of links", list(holders_from_proc(by_id, q)), "88 picocom eren 3 /dev/ttyACM0|");

    // The script's two ways.
    if (!hold_query("/dev/ttyACM0", &q, &why)) check("asked", why, "");
    check("read: lsof", list(holders_read("blit-lsof\np77\ncscreen\nLroot\nf3u\ntCHR\nn/dev/ttyACM0\n", q, &from)) + from, "77 screen root 3u /dev/ttyACM0|lsof");
    check("read: /proc", list(holders_read("blit-proc\n" + proc, q, &from)) + from, "88 picocom eren 3 /dev/ttyACM0|/proc");
    check("read: neither", list(holders_read("sh: oops\n", q, &from)) + from, "");
    const std::string s = holders_script(q);
    check("script: the device quoted", s.find("-- '/dev/ttyACM0'") != std::string::npos ? "yes" : s, "yes");
    if (!hold_query("/dev/cu.usbmodem*", &q, &why)) check("asked", why, "");
    check("script: a pattern left to sh", holders_script(q).find("-- /dev/cu.usbmodem*") != std::string::npos ? "yes" : holders_script(q), "yes");
    for (const auto& [typed, word] : {std::pair{"/dev/tty[AU]*", "/dev/tty[AU]*"}, {"/dev/tty[!0-9]?", "/dev/tty[!0-9]?"}, {"/dev/a b$(x)*", "/dev/a\\ b\\$\\(x\\)*"}, {"/dev/x[a;b]*", "/dev/x[a\\;b]*"},
                                      {"/dev/x[;*", "/dev/x\\[\\;*"}, {"/dev/x[]a]*", "/dev/x[\\]a]*"}, {"/dev/\\**", "/dev/\\**"}}) {
        if (!hold_query(typed, &q, &why)) check("asked", why, "");
        const std::string script = holders_script(q);
        check(typed, script.contains("-- " + std::string(word) + " 2>") ? "left to sh" : script, "left to sh");
    }
    if (!hold_query("udp:5353", &q, &why)) check("asked", why, "");
    check("script: a port", holders_script(q).find("-i UDP:5353") != std::string::npos ? "yes" : holders_script(q), "yes");

    // What a process was started as.
    Relaunch r;
    check("relaunch: Linux", relaunch_read("/usr/local/bin/openocd -f board.cfg\nblit-cwd\n/home/eren/fw\n", &r) ? r.args + " @ " + r.cwd : "no", "/usr/local/bin/openocd -f board.cfg @ /home/eren/fw");
    check("relaunch: lsof's", relaunch_read("openocd -f board.cfg\nblit-cwd\np4242\nfcwd\nn/Users/eren/fw\n", &r) ? r.args + " @ " + r.cwd : "no", "openocd -f board.cfg @ /Users/eren/fw");
    check("relaunch: gone", relaunch_read("blit-argv\nblit-cwd\n", &r) ? "yes" : "no", "no");
    // (Its arguments as they were given: sh -c "sleep 1; echo it's", in od's words.)
    check("relaunch: arguments with spaces and quotes",
          relaunch_read("sh -c sleep 1; echo it's\nblit-argv\n 73 68 00 2d 63 00 73 6c 65 65 70 20 31 3b 20 65\n 63 68 6f 20 69 74 27 73 00\nblit-cwd\n/w\n", &r) ? r.args + " @ " + r.cwd : "no",
          "sh -c 'sleep 1; echo it'\\''s' @ /w");
    check("relaunch: an empty argument kept", relaunch_read("x  y\nblit-argv\n 78 00 00 79 00\nblit-cwd\n/w\n", &r) ? r.args : "no", "x '' y");
    check("relaunch: ps's words, not sh's", relaunch_read("x a;b $HOME *.c\nblit-argv\nblit-cwd\n/w\n", &r) ? r.args : "no", "x 'a;b' '$HOME' '*.c'");
    relaunch_exact({"y", "a;b $HOME", "*.c"}, &r);
    check("relaunch: another program's arguments left", r.args, "x 'a;b' '$HOME' '*.c'");
    relaunch_exact({"x", "a;b $HOME", "*.c"}, &r);
    check("relaunch: the system's, when they are its own", r.args, "x 'a;b $HOME' '*.c'");
    check("relaunch: the script", relaunch_script(12),
          "ps -o args= -p 12 2>/dev/null; echo blit-argv; od -An -v -tx1 /proc/12/cmdline 2>/dev/null; echo blit-cwd; readlink /proc/12/cwd 2>/dev/null || lsof -a -p 12 -d cwd -Fn 2>/dev/null; true");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("holders: all passed\n");
    return failed ? 1 : 0;
}
