// System calls on a timeline (systrace.hpp): strace's output (-f -ttt -T:
// processes and threads told apart by clone, named by execve, calls cut by
// another thread's and resumed, failures, signals and exits; -tt's times of
// day; a line it doesn't know), fs_usage's (-w: its end times, errors,
// a process whose name has spaces), times of day across midnight, the
// command lines, the name fs_usage watches, and bpftrace's JSON lines.
#include <cstdio>
#include <string>

#include "systrace.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }

// The tracks as a line: "name<parent" each, then each span as
// "track:name@t0+length" (ns from the start), instants as "track!name@t".
static std::string tracks(const TraceIndex& ix) {
    std::string out;
    for (const TraceTrack& t : ix.tracks()) out += (out.empty() ? "" : " | ") + t.name + (t.parent >= 0 ? "<" + ix.tracks()[static_cast<size_t>(t.parent)].name : std::string());
    return out;
}

static std::string spans(const TraceIndex& ix, u32 track) {
    std::string out;
    for (const TraceSpan& s : ix.spans())
        if (s.track == track) out += (out.empty() ? "" : " ") + ix.name_of(s.name) + "@" + std::to_string(s.t0) + "+" + std::to_string(s.t1 - s.t0);
    for (const auto& [t, name] : ix.instants(track)) out += " !" + ix.name_of(name) + "@" + std::to_string(t);
    return out;
}

static u32 track_named(const TraceIndex& ix, const std::string& name) {
    for (u32 i = 0; i < ix.tracks().size(); ++i)
        if (ix.tracks()[i].name == name) return i;
    return ~0u;
}

// (strace 7.3's -f -ttt -T -yy -o, on Arch: sh runs ls, then python3, which starts a thread.)
static const char* kStrace = R"(2899  1797877327.382497 execve("/usr/bin/sh", ["sh", "-c", "ls /nonexist; python3"], 0x7fffc64e13f0 /* 13 vars */) = 0 <0.000142>
2899  1797877327.382812 access("/etc/ld.so.preload", R_OK) = -1 ENOENT (No such file or directory) <0.000002>
2899  1797877327.383780 clone(child_stack=NULL, flags=CLONE_CHILD_CLEARTID|CLONE_CHILD_SETTID|SIGCHLD, child_tidptr=0x7ff5f8eb6e50) = 2900 <0.000030>
2900  1797877327.383846 set_robust_list(0x7ff5f8eb6e60, 24 <unfinished ...>
2900  1797877327.383859 <... set_robust_list resumed>) = 0 <0.000011>
2899  1797877327.383861 wait4(-1 <unfinished ...>
2900  1797877327.383960 execve("/usr/bin/ls", ["ls", "/nonexist"], 0x562669b6a800 /* 13 vars */) = 0 <0.000130>
2900  1797877327.384661 statx(AT_FDCWD</tmp>, "/nonexist", AT_STATX_SYNC_AS_STAT|AT_NO_AUTOMOUNT, STATX_MODE, 0x7ffe412b1220) = -1 ENOENT (No such file or directory) <0.000010>
2900  1797877327.384758 exit_group(2)   = ?
2900  1797877327.384808 +++ exited with 2 +++
2899  1797877327.384815 <... wait4 resumed>, [{WIFEXITED(s) && WEXITSTATUS(s) == 2}], 0, NULL) = 2900 <0.000952>
2899  1797877327.384843 --- SIGCHLD {si_signo=SIGCHLD, si_code=CLD_EXITED, si_pid=2900, si_uid=1000, si_status=2, si_utime=0, si_stime=0} ---
2899  1797877327.384966 clone(child_stack=NULL, flags=CLONE_CHILD_CLEARTID|CLONE_CHILD_SETTID|SIGCHLD, child_tidptr=0x7ff5f8eb6e50) = 2901 <0.000020>
2901  1797877327.385125 execve("/usr/bin/python3", ["python3"], 0x562669b6de10 /* 13 vars */) = 0 <0.000097>
2901  1797877327.402832 clone3({flags=CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD|CLONE_SYSVSEM|CLONE_SETTLS|CLONE_PARENT_SETTID|CLONE_CHILD_CLEARTID, child_tid=0x7f75f6cffce8, exit_signal=0} => {parent_tid=[2902]}, 88) = 2902 <0.000016>
2902  1797877327.402900 write(1</dev/pts/0>, "hi\n", 3) = 3</dev/pts/0> <0.000005>
2902  1797877327.403000 futex(0x7f75f6cffce8, FUTEX_WAIT, 0, NULL <unfinished ...>
2902  1797877327.403100 +++ exited with 0 +++
2901  1797877327.404254 exit_group(0)   = ?
2901  1797877327.404300 +++ exited with 0 +++
this line is no system call
)";

int main(int argc, char** argv) {
    // (systrace_test fs_usage FILE COMMAND: the command line that watches it, for tests/drive/trace.py.)
    if (argc == 4 && std::string_view(argv[1]) == "fs_usage") return std::printf("%s\n", fs_usage_command(argv[2], argv[3]).c_str()), 0;
    {
        check("strace's output known", looks_like_strace(kStrace), 1);
        check("fs_usage's is not strace's", looks_like_fs_usage(kStrace), 0);
        TraceIndex ix;
        TraceAbout about;
        std::string why;
        check("read", read_strace(kStrace, {}, &ix, &about, &why), 1);
        check("its kind, and its failed calls", about.kind, "strace, 2 failed calls");
        check("the program: the first process's", about.program, "sh");
        check("its times the wall clock's: time 0 when its first call began", static_cast<long long>(ix.start()), 1797877327382497000LL);
        check("on the wall clock", about.wall_clock, 1);
        check("the line it doesn't know, said", static_cast<long long>(about.skipped), 1);
        check("processes and their threads: a fork its own (named by execve), a CLONE_THREAD its maker's", tracks(ix),
              "sh 2899 | 2899<sh 2899 | ls 2900 | 2900<ls 2900 | python3 2901 | 2901<python3 2901 | thread 2902<python3 2901");
        check("sh's calls: wait4 from when it was cut to its length; a failure named with its error; SIGCHLD", spans(ix, track_named(ix, "2899")),
              "execve@0+142000 access ENOENT@315000+2000 clone@1283000+30000 wait4@1364000+952000 clone@2469000+20000 !SIGCHLD@2346000");
        check("ls's: resumed, exit_group an instant, its end", spans(ix, track_named(ix, "2900")),
              "set_robust_list@1349000+11000 execve@1463000+130000 statx ENOENT@2164000+10000 !exit_group@2261000 !exited with 2@2311000");
        check("the thread's: a call never resumed an instant", spans(ix, track_named(ix, "thread 2902")),
              "write@20403000+5000 !futex (unfinished)@20503000 !exited with 0@20603000");
        const TraceSpan* stat = nullptr;
        for (const TraceSpan& s : ix.spans())
            if (ix.name_of(s.name) == "statx ENOENT") stat = &s;
        check("a call's line its detail", stat ? ix.detail_of(stat->detail) : "",
              "statx(AT_FDCWD</tmp>, \"/nonexist\", AT_STATX_SYNC_AS_STAT|AT_NO_AUTOMOUNT, STATX_MODE, 0x7ffe412b1220) = -1 ENOENT (No such file or directory)");
    }
    {
        // -tt (times of day, one process: no pid) and strace's own [pid N] form.
        const char* tt = "13:22:07.512031 execve(\"/usr/bin/true\", [\"true\"], 0x7ffe26de4820 /* 13 vars */) = 0 <0.000434>\n"
                         "13:22:07.512523 openat(AT_FDCWD, \"/etc/ld.so.cache\", O_RDONLY|O_CLOEXEC) = 3 <0.000005>\n";
        check("-tt known", looks_like_strace(tt), 1);
        TraceIndex ix;
        TraceAbout about;
        std::string why;
        SysClock clock;
        clock.ref_ns = 1797859400LL * 1'000'000'000;  // (2026-12-21 13:23:20 UTC: written a minute after)
        check("read", read_strace(tt, clock, &ix, &about, &why), 1);
        check("a time of day as that day's", static_cast<long long>(ix.start()), 1797859327512031000LL);
        check("the tracks: one process, its one thread", tracks(ix), "true | calls<true");
        check("strace's own [pid N] form", looks_like_strace("[pid  4242] 13:22:07.512523 openat(AT_FDCWD, \"/x\", O_RDONLY) = 3 <0.000005>\n"), 1);
    }
    {
        TraceIndex ix;
        TraceAbout about;
        std::string why;
        check("no times: said how to record it", read_strace("execve(\"/bin/true\", [\"true\"]) = 0\n", {}, &ix, &about, &why), 0);
        check("why", why, "no times in strace's lines: record with strace -f -ttt -T");
        check("a trace that is not strace's", looks_like_strace("{\"traceEvents\": []}\n"), 0);
    }
    {
        // Times of day: the last such time at or before the file was
        // written, a minute's leeway; across midnight; in a zone east of UTC.
        SysClock c;
        c.ref_ns = 1797859400LL * 1'000'000'000;  // 2026-12-21 13:23:20 UTC (its midnight 1797811200)
        check("earlier today", sys_time_of_day(13LL * 3600'000'000'000, c), 1797858000LL * 1'000'000'000);
        check("later than written: yesterday's", sys_time_of_day(23LL * 3600'000'000'000, c), (1797858000LL + 10 * 3600 - 86400) * 1'000'000'000);
        check("a moment after it was written (its mtime is coarse)", sys_time_of_day((13LL * 3600 + 23 * 60 + 50) * 1'000'000'000, c), 1797859430LL * 1'000'000'000);
        c.utc_offset_s = 3600;  // (14:23:20 there)
        check("an hour east: 14:00 there is 13:00 UTC", sys_time_of_day(14LL * 3600'000'000'000, c), 1797858000LL * 1'000'000'000);
    }
    {
        // fs_usage -w (its format, fs_usage.c's): the time the call ended, its length, W where it waited.
        const char* fs = "10:15:32.123456  open              F=3        (R_____________)  /usr/share/zoneinfo/UTC                    0.000021   cat.4821\n"
                         "10:15:32.123460  write             F=1    B=0x2a                                                     0.000009   cat.4821\n"
                         "10:15:32.124001  stat64            [  2]           /nonexist                                         0.000004   cat.4822\n"
                         "10:15:32.200000  connect           F=5                                                               0.050000 W Google Chrome H.99\n"
                         "\n"
                         "fs_usage: some note\n";
        check("fs_usage's output known", looks_like_fs_usage(fs), 1);
        check("not strace's", looks_like_strace(fs), 0);
        TraceIndex ix;
        TraceAbout about;
        std::string why;
        SysClock clock;
        clock.ref_ns = 1797880800LL * 1'000'000'000;  // (2026-12-21 19:20 UTC)
        check("read", read_fs_usage(fs, clock, &ix, &about, &why), 1);
        check("its kind", about.kind, "fs_usage, 1 failed calls");
        check("each process a group, its threads by number (a name with spaces)", tracks(ix), "cat | thread 4821<cat | thread 4822<cat | Google Chrome H | thread 99<Google Chrome H");
        check("time 0: the first call's start (its end less its length)", static_cast<long long>(ix.start()), 1797848132123435000LL);
        check("the calls", spans(ix, track_named(ix, "thread 4821")), "open@0+21000 write@16000+9000");
        check("an error by its number, as its name", spans(ix, track_named(ix, "thread 4822")), "stat64 ENOENT@562000+4000");
        check("waited", spans(ix, track_named(ix, "thread 99")), "connect@26565000+50000000");
        const TraceSpan& open = ix.spans()[0];
        check("a call's detail", ix.detail_of(open.detail), "open  F=3        (R_____________)  /usr/share/zoneinfo/UTC");
        check("nothing of fs_usage's", read_fs_usage("fs_usage: must be run as root\n", clock, &ix, &about, &why), 0);
    }
    {
        // fs_usage 2026's own lines (macOS 27.2, `-w -f filesys -f network -f
        // exec ls`, 2026-12-21; paths cut short): an errno after F=, a path
        // from a descriptor ("[3]/..."), exit's status, a disk write of
        // another process's (fs_usage reports those whatever it watches).
        const char* fs = "14:16:03.074281    WrData[S]       D=0x01982d10  B=0x1000   /dev/disk3s5  /Users/u/Cache_Data/cd2d_0          0.000442 W Claude Helper.9529\n"
                         "14:16:03.563305  exit                                                              0.000003   ls.4316984\n"
                         "14:16:03.563539  openat            F=4        (R______________)  [3]/../../System/Volumes/Preboot/Cryptexes/OS     0.000008   ls.4316985\n"
                         "14:16:03.563679  ioctl             F=3  [ 13] <CMD=0x80086804>                                                 0.000002   ls.4316985\n"
                         "14:16:03.563690  access                 [  2] (___F)    /AppleInternal/XBS/.isChrooted                         0.000004   ls.4316985\n"
                         "14:16:03.564283  exit                   [  1]                                                                  0.000003   ls.4316985\n";
        TraceIndex ix;
        TraceAbout about;
        std::string why;
        SysClock clock;
        clock.ref_ns = 1797880800LL * 1'000'000'000;
        check("fs_usage's own: known", looks_like_fs_usage(fs), 1);
        check("fs_usage's own: read", read_fs_usage(fs, clock, &ix, &about, &why), 1);
        check("fs_usage's own: the processes", tracks(ix), "Claude Helper | thread 9529<Claude Helper | ls | thread 4316984<ls | thread 4316985<ls");
        std::string names;
        for (const TraceSpan& sp : ix.spans()) names += ix.name_of(sp.name) + ", ";
        check("fs_usage's own: errors, not a path's descriptor nor exit's status", names, "WrData[S], exit, openat, ioctl EACCES, access ENOENT, exit, ");
    }
    {
        check("strace's command line", strace_command("/c/strace-x.txt", "./app --n 'a b'"), "strace -f -ttt -T -yy -s 96 -o /c/strace-x.txt -- sh -c './app --n '\\''a b'\\'''");
        check("attached, as root", strace_attach_command("/c/s.txt", 42, true), "sudo strace -f -ttt -T -yy -s 96 -o /c/s.txt -p 42");
        check("fs_usage's: sudo asked first, fs_usage behind the command by its name, stopped after it", fs_usage_command("/c/f s.txt", "./build/app -v"),
              "sudo -v && (sudo -n fs_usage -w -f filesys -f network -f exec app > '/c/f s.txt' 2>&1 & p=$!; "
              "trap 'trap \"\" INT TERM HUP; sudo -n pkill -INT -P $p; wait $p' EXIT; trap 'exit 130' INT; trap 'exit 143' TERM; trap 'exit 129' HUP; "
              "sleep 1; sh -c './build/app -v'; s=$?; sleep 0.5; exit $s)");
        check("fs_usage attached", fs_usage_attach_command("/c/f.txt", 7), "sudo fs_usage -w -f filesys -f network -f exec 7 > /c/f.txt");
        check("the name watched", fs_usage_name("./build/app --x"), "app");
        check("past env's settings and runners", fs_usage_name("env A=1 nice -n 5 python3 x.py"), "python3");
        check("quoted", fs_usage_name("'/opt/my tool/run' a"), "run");
        check("nothing", fs_usage_name("  "), "");
        check("past a cd", fs_usage_name("cd build && ./app -v"), "app");
        check("as root", fs_usage_name("sudo ./app"), "app");
        check("as another user, for a time", fs_usage_name("sudo -u postgres timeout -k 5 10s ./server --port 1"), "server");
        check("a setting that is a path", fs_usage_name("CARGO_TARGET_DIR=/tmp/t cargo build"), "cargo");
        check("a setting that is a command's output", fs_usage_name("N=$(nproc; echo x) OUT=\"a b\" ./run.sh | tee log"), "run.sh");
        check("what sh does itself, and its words", fs_usage_name("export A=1; if ! ./check; then exit 1; fi"), "check");
        check("its output to a file first", fs_usage_name("> log.txt 2>&1 ./app"), "app");
        check("a program whose name has an =", fs_usage_name("./a=b/app"), "app");
        check("a ; in quotes", fs_usage_name("'my;tool' x"), "my;tool");
        check("bpftrace's: a file", bpftrace_command("/c/b.json", "/p/x.bt", true), "sudo bpftrace -f json -o /c/b.json /p/x.bt");
        check("bpftrace's: a program", bpftrace_command("/c/b.json", "kprobe:vfs_read { @r = count(); }", false), "sudo bpftrace -f json -o /c/b.json -e 'kprobe:vfs_read { @r = count(); }'");
    }
    {
        // bpftrace -f json (its output/json.cpp's lines).
        auto vals = [](const char* line) {
            BpfLine b;
            if (!bpftrace_line(line, &b)) return std::string("not one");
            std::string out;
            for (const auto& [n, v] : b.values) out += n + "=" + std::to_string(static_cast<long long>(v)) + " ";
            for (const std::string& t : b.text) out += "[" + t + "] ";
            if (!b.said.empty()) out += (b.error ? "error: " : "said: ") + b.said;
            return out;
        };
        check("a map", vals(R"({"type": "map", "data": {"@x": 42}})"), "x=42 ");
        check("a map with keys", vals(R"({"type": "map", "data": {"@x": {"bash": 3, "cat": 1}}})"), "x_bash=3 x_cat=1 ");
        check("a stats map", vals(R"({"type": "stats", "data": {"@lat": 12}})"), "lat=12 ");
        check("@ alone", vals(R"({"type": "map", "data": {"@": 5}})"), "map=5 ");
        check("a number too big for a double, as a string", vals(R"({"type": "map", "data": {"@b": "123"}})"), "b=123 ");
        check("print's value", vals(R"({"type": "value", "data": 7})"), "value=7 ");
        check("printf's lines", vals(R"({"type": "printf", "data": "lat=12 size=4096\nsecond\n"})"), "[lat=12 size=4096] [second] ");
        check("probes attached", vals(R"({"type": "attached_probes", "count": 2, "data": {"probes": 2}})"), "said: Attached 2 probes");
        check("a histogram, not plotted", vals(R"({"type": "hist", "data": {"@h": [{"min": 0, "max": 0, "count": 0}]}})").substr(0, 32), "said: A histogram is not plotted");
        check("an error", vals(R"({"type": "runtime_error", "msg": "no such probe", "filename": "stdin", "line": 1, "col": 1})"), "error: no such probe");
        check("events lost", vals(R"({"type": "lost_events", "count": 3, "data": {"events": 3}})"), "said: bpftrace lost 3 events");
        check("not JSON", vals("Attaching 1 probe..."), "not one");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("systrace: all passed\n");
    return failed ? 1 : 0;
}
