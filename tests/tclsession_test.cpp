// A Tcl session (tclsession.hpp): what a program writes read into answers, a
// command an interrupt cut short told as ended, whether a process outlives
// SIGINT asked of the system, and a running command interrupted in a session
// that then takes the next one.
#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

#include "tclsession.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string told(const std::vector<TclEvent>& events) {
    std::string out;
    for (const TclEvent& e : events) {
        if (e.kind == TclEvent::kText) out += "text(" + e.text + ") ";
        if (e.kind == TclEvent::kLine) out += "line(" + e.text + ") ";
        if (e.kind == TclEvent::kEnded) out += "ended ";
        if (e.kind == TclEvent::kAnswer) out += (e.ok ? "ok" : "error") + std::to_string(e.id) + "(" + e.output + "|" + e.result + ") ";
    }
    return out;
}

static std::string read(const std::vector<std::string>& lines) {
    TclFrames f;
    std::vector<TclEvent> out;
    for (const std::string& l : lines) f.line(l, &out);
    return told(out);
}

// What sh says to a command.
static std::string sh(const std::string& command) {
    std::string out;
    FILE* p = ::popen(command.c_str(), "r");
    if (!p) return out;
    char buf[256];
    while (std::fgets(buf, sizeof buf, p)) out += buf;
    ::pclose(p);
    return out;
}

static const char* name(TclInterrupt t) { return t == TclInterrupt::kTakes ? "takes" : t == TclInterrupt::kEnds ? "ends" : "unknown"; }

// The session's events until one of `kind` with `id` has come (20 s at most).
static std::string until(TclSession& s, u64 id, TclEvent::Kind kind) {
    std::vector<TclEvent> all;
    for (int i = 0; i < 2000; ++i) {
        for (TclEvent& e : s.poll()) {
            all.push_back(e);
            if (e.kind == kind && e.id == id) return told(all);
        }
        ::usleep(10'000);
    }
    return told(all) + "(and no more)";
}

// A program that reads lines as a Tcl shell does, in sh: "slow" marks waits
// till it is interrupted, any other command answers at once. With `cut`, an
// interrupt gives up the whole line, its end mark too.
static std::string shell(bool cut) {
    return std::string(R"SH(stop=
trap 'stop=1' INT
while :; do
    IFS= read -r l || { [ -n "$stop" ] && stop= && continue; exit 0; }
    case "$l" in
        *'[pid]'*) printf '\001P%s\n' $$ ;;
        'puts "'*) n=${l#*001Z}; printf '\001Z%s\n' "${n%%\"*}" ;;
        *blit_c*)
            n=${l#*001B}; n=${n%%\\*}; n=${n%%\"*}
            printf '\001B%s\n' "$n"
            case "$l" in *slow*)
                echo routing
                while [ -z "$stop" ]; do sleep 0.05; done
                stop=
                )SH") + (cut ? "continue ;;" : "printf '\\001E%s\\ncancelled\\n\\001Z%s\\n' \"$n\" \"$n\"; continue ;;") + R"SH(
            esac
            printf '\001R%s\ndone\n\001Z%s\n' "$n" "$n" ;;
    esac
done
)SH";
}

static void interrupted(bool cut) {
    TclSession s;
    std::string err;
    if (!s.start({"/bin/sh", "-c", shell(cut)}, "/", [] {}, &err)) return check("the session starts", err, "");
    const u64 slow = s.send("slow");
    check("what it prints as it runs", until(s, slow, TclEvent::kLine), "line(routing) ");
    check("its process id is known", s.pid() ? "yes" : "no", "yes");
    check("it takes an interrupt", name(tcl_takes_interrupt(sh(tcl_interrupt_probe(s.pid())))), "takes");
    const u64 next = s.send("quick");
    check("interrupted", s.interrupt(slow) ? "sent" : "not sent", "sent");
    const std::string got = until(s, next, TclEvent::kAnswer);
    check(cut ? "cut short: it ended, and the next command ran" : "it ended in its error, and the next command ran", got,
          cut ? "error1(routing|interrupted) ok2(|done) " : "error1(routing|cancelled) ok2(|done) ");
    check("the session goes on", s.ended() ? "ended" : "up", "up");
    const u64 last = s.send("again");
    check("and takes one more", until(s, last, TclEvent::kAnswer), "ok3(|done) ");
}

// What a program says as it ends: the last line of it has no end.
static void last_words() {
    TclSession s;
    std::string err;
    if (!s.start({"/bin/sh", "-c", "echo one >&2; printf 'no licence' >&2; exit 1"}, "/", [] {}, &err)) return check("the session starts", err, "");
    check("its last words", until(s, 0, TclEvent::kEnded), "text(one) text(no licence) ended ");
}

int main() {
    last_words();
    // The framing.
    check("a command's answer", read({"% \x01" "B1", "one", "\x01" "R1", "42", "\x01" "Z1"}), "line(one) ok1(one|42) ");
    check("its error", read({"\x01" "B1", "\x01" "E1", "it broke", "\x01" "Z1"}), "error1(|it broke) ");
    check("said again after it ended: nothing", read({"\x01" "B1", "\x01" "R1", "42", "\x01" "Z1", "\x01" "Z1"}), "ok1(|42) ");
    check("cut short, then its end said", read({"\x01" "B1", "one", "\x01" "Z1"}), "line(one) error1(one|interrupted) ");
    check("cut short, the next one first", read({"\x01" "B1", "\x01" "B2", "\x01" "R2", "7", "\x01" "Z2", "\x01" "Z1"}), "error1(|interrupted) ok2(|7) ");
    TclFrames f;
    std::vector<TclEvent> none;
    f.line("Vivado% \x01" "P4711", &none);
    check("the program's process id", std::to_string(f.pid()) + " " + told(none), "4711 ");
    check("asked for", tcl_hello(), "puts \"\\001P[pid]\"; flush stdout; catch {fconfigure stdout -buffering line}\n");
    check("a command's start is told at once", tcl_frame(1, "x").find("puts \"\\001B1\"; flush stdout; ") != std::string::npos ? "yes" : "no", "yes");

    // The signals a process catches.
    check("Linux's mask with SIGINT", name(tcl_takes_interrupt("0000000000004002\n")), "takes");
    check("Linux's mask without", name(tcl_takes_interrupt("0000000180014000\n")), "ends");
    check("ps's", name(tcl_takes_interrupt("  6003\n")), "takes");
    check("ps's, none caught", name(tcl_takes_interrupt("       0\n")), "ends");
    check("no answer", name(tcl_takes_interrupt("\n")), "unknown");
    check("words", name(tcl_takes_interrupt("sh: ps: not found\n")), "unknown");
    for (const bool takes : {true, false}) {
        int ready[2];
        if (::pipe(ready) != 0) return 1;
        const pid_t pid = ::fork();
        if (pid == 0) {
            std::signal(SIGINT, takes ? +[](int) {} : SIG_DFL);
            (void)!::write(ready[1], "x", 1);
            for (;;) ::pause();
        }
        char c;
        (void)!::read(ready[0], &c, 1);
        const std::string said = sh(tcl_interrupt_probe(static_cast<u64>(pid)));
        const std::string got = name(tcl_takes_interrupt(said));
        check(takes ? "a process that catches it" : "one that does not", got == "unknown" ? "unknown: " + said : got, takes ? "takes" : "ends");
        ::kill(pid, SIGKILL);
        ::waitpid(pid, nullptr, 0);
        check("one that is gone", name(tcl_takes_interrupt(sh(tcl_interrupt_probe(static_cast<u64>(pid))))), "unknown");
        ::close(ready[0]), ::close(ready[1]);
    }

    interrupted(false);
    interrupted(true);
    if (!failed) std::printf("tclsession: all passed\n");
    return failed != 0;
}
