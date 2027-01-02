// An application's logic with its hardware calls made on a board
// (hostlogic.hpp, boardcalls.hpp), nothing of a board started here: the
// project's configurations read and written, a compiler's list of files, a
// linker's complaints in words, the build and what a change reaches, a
// recording read, replayed and shown, and a program's calls answered by a
// link made up in memory.
//
// "blit_hostlogic_test board PROJECT" writes the board's side of a project
// (tests/hostlogic/make.sh builds it), and "... live PROJECT NAME SESSION
// serial:PORT|gdb:HOST:PORT ELF" runs its logic against a board that is
// there, prints the calls, and keeps what was asked and answered: the
// recorded sessions that tests/fake-callboard.py plays.
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>

#include "boardcalls.hpp"
#include "hostlogic.hpp"
#include "process.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }
static void has(const char* what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    no \"%s\" in\n%s\n", what, part.c_str(), text.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static void spew(const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
static std::string hex(std::string_view b) {
    std::string s;
    char x[3];
    for (const char c : b) std::snprintf(x, sizeof x, "%02x", static_cast<unsigned>(static_cast<u8>(c))), s += x;
    return s;
}
static std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : "|") + x;
    return s;
}

// What a link carries kept as it goes: a recorded session's lines.
struct Kept : CallLink {
    std::unique_ptr<CallLink> to;
    std::string lines;
    bool ask(std::string_view body, std::string* told, std::string* why, int ms, const std::atomic<bool>& stop) override {
        const u64 from = now_ns();
        if (!to->ask(body, told, why, ms, stop)) return false;
        if (!body.starts_with('\1')) lines += "[" + std::to_string((now_ns() - from) / 1000) + ",\"" + hex(body) + "\",\"" + hex(*told) + "\"]\n";
        return true;
    }
    bool opened_again() override { return to->opened_again(); }
    void rest() override { to->rest(); }
    void open() override { to->open(); }
    void let_go(std::function<void()> gone) override { to->let_go(std::move(gone)); }
    void close(const std::string& why) override { to->close(why); }
    bool held() const override { return to->held(); }
};

static std::shared_ptr<const HwGate> open_gate() {
    auto g = std::make_shared<HwGate>();
    g->arm(~u64{0});
    return g;
}

static int run_logic(const HostLogicBuild& b, const HostLogic& c, std::string* out) {
    ProcessSpec p;
    p.argv = {b.program};
    p.argv.insert(p.argv.end(), c.args.begin(), c.args.end());
    p.err = Stdio::kOut;
    return process_run(std::move(p), out, 60000);
}

static bool until(const std::function<bool()>& is, int ms = 10000) {
    for (int i = 0; i < ms / 5; ++i) {
        if (is()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return is();
}

static int live(const std::string& root, const std::string& name, const std::string& session, const std::string& link, const std::string& elf) {
    HostLogics all;
    std::string why;
    if (!hostlogics_read(slurp(root + "/.blit/hostlogic.json"), &all, &why)) return std::printf("%s\n", why.c_str()), 1;
    const HostLogic& c = *hostlogic_find(all, name);
    const HostLogicBuild b = hostlogic_build(root, c);
    if (!b.ok) return std::printf("%s\n%s", b.why.c_str(), b.output.c_str()), 1;
    HostLink l;
    if (!host_link_read(link, &l)) return std::printf("not a link: %s\n", link.c_str()), 1;
    auto kept = std::make_unique<Kept>();
    Kept* const k = kept.get();
    if (l.kind == HostLink::kSerial) {
        HwLinkSpec s;
        s.name = "board", s.port.path = l.port, s.gate = open_gate();
        k->to = call_link_serial(std::move(s));
    } else {
        CallProbe p;
        p.server.gate = open_gate(), p.kind = l.server, p.end = l.end;
        p.box = [elf](CallProbe::Box* box, std::string* no) { return hostlogic_box(elf, &box->at, &box->big, no); };
        k->to = call_link_probe(std::move(p));
    }
    CallsSpec s;
    s.layer = b.layer, s.name = c.name, s.link = link, s.folder = hostlogic_folder(root, c), s.limits = c.limits, s.answer_ms = c.answer_ms;
    s.board = std::move(kept);
    CallBroker broker(std::move(s));
    broker.board()->open();
    std::string out;
    const int st = run_logic(b, c, &out);
    std::printf("%sexit %d\n\n", out.c_str(), st);
    until([&] { return !broker.look().running; });
    const CallBroker::Look look = broker.look();
    CallsShown shown;
    shown.title = c.name + " on " + link, shown.functions = &look.functions, shown.tallies = &look.tallies, shown.cost = look.cost, shown.measured = look.measured;
    shown.limits = c.limits, shown.calls = &look.calls, shown.made = look.made;
    if (!look.why.empty()) shown.notes.push_back(look.why);
    ChipText text;
    calls_text(&text, shown);
    std::printf("%s", text.text.c_str());
    if (!session.empty()) spew(session, k->lines);
    return st;
}

// ---------------------------------------------------------------- the settings

static void settings() {
    const std::string text = R"({ "active": "b", "configs": [
      { "name": "a", "logic": { "sources": ["m.c"] }, "hardware": { "headers": ["hal.h"] } },
      { "name": "b", "logic": { "sources": ["x/m.c", "x/n.cpp"], "incdirs": ["x"], "defines": ["PC=1"], "cflags": ["-Wall"], "ldflags": ["-lz"], "args": ["3", "a b"], "compiler": "clang -m64", "cxx": "clang++" },
        "hardware": { "headers": ["hal/hal.h", "hal/more.h"], "board_files": "fw/calls", "slow_ms": 2.5, "answer_ms": 900,
                      "calls": { "wait": "here", "fifo": { "data": "out[8]", "slow_ms": 20 } } },
        "link": "gdb:127.0.0.1:3333", "board": "Nucleo", "elf": "fw/fw.elf" },
      { "name": "c", "logic": { "build": "make host", "program": "host/app" }, "hardware": { "headers": ["hal.h"] }, "link": "serial:/dev/ttyACM0 9600 8E1" } ] })";
    HostLogics all, again;
    std::string why;
    if (!hostlogics_read(text, &all, &why)) return check("the settings", why, "read");
    const HostLogic& b = *hostlogic_find(all);
    check("the active one", b.name, "b");
    check("its sources", joined(b.sources) + " " + joined(b.args) + " " + b.compiler, "x/m.c|x/n.cpp 3|a b clang -m64");
    check("a function of the logic's own", b.said.at("wait").here, true);
    check("a parameter told", b.said.at("fifo").params.at("data"), "out[8]");
    check("a function's own limit", static_cast<long long>(b.limits.of("fifo")), 20000);
    check("the others'", static_cast<long long>(b.limits.of("other")), 2500);
    check("written and read again", hostlogics_read(hostlogics_text(all), &again, &why) ? hostlogics_text(again) : why, hostlogics_text(all));
    check("all of it", again.configs.size() == 3 && again.configs[1].limits.own_us == b.limits.own_us && again.configs[1].elf == b.elf && again.configs[2].build == "make host", true);
    check("the usual ones", all.configs[0].compiler + " " + all.configs[0].link + " " + all.configs[0].board_files, "cc serial board_calls");
    HostLink l;
    check("a port and its speed", host_link_read(all.configs[2].link, &l) ? l.port + ", " + l.speed : "no", "/dev/ttyACM0, 9600 8E1");
    check("a server", host_link_read(b.link, &l) && l.kind == HostLink::kProbe ? l.server + " " + l.end.text() : "no", "gdb 127.0.0.1:3333");
    check("the board's probe", host_link_read("probe", &l) && l.kind == HostLink::kProbe && l.server.empty(), true);
    const auto no = [&](const std::string& t, const std::string& say) {
        check(say.c_str(), hostlogics_read(t, &again, &why) ? "read" : why, say);
    };
    no("{", "not JSON (at line 1, column 2)");
    no("{}", "no \"configs\" list");
    no(R"({"configs":[{"name":"../x"}]})", "../x: its name is a folder's: no / in it, no . before it");
    no(R"({"configs":[{"name":"x"}]})", "x: the logic is its \"sources\", or a \"build\" command and the \"program\" it makes");
    no(R"({"configs":[{"name":"x","logic":{"build":"make"}}]})", "x: which \"program\" the logic's \"build\" makes is not said");
    no(R"({"configs":[{"name":"x","logic":{"sources":["a.c"]}}]})", "x: the \"hardware\" has no \"headers\" (those that declare the functions to call on the board)");
    no(R"({"configs":[{"name":"x","logic":{"sources":["a.c"]},"hardware":{"headers":["h.h"],"slow_ms":0}}]})", "x: \"slow_ms\" is a number of milliseconds");
    no(R"({"configs":[{"name":"x","logic":{"sources":["a.c"]},"hardware":{"headers":["h.h"],"calls":{"f":"there"}}}]})", "x: f is \"here\" (the logic has its own), or {\"PARAMETER\": \"out[6]\"}");
    no(R"({"configs":[{"name":"x","logic":{"sources":["a.c"]},"hardware":{"headers":["h.h"]},"link":"usb"}]})",
       "x: its \"link\" is \"serial\", \"serial:/dev/ttyACM0 115200\", \"probe\", \"gdb:127.0.0.1:3333\" or \"openocd:127.0.0.1:6666\"");
}

static void words() {
    check("a compiler's list of files", joined(deps_read("obj/0-m.c.o: app/m.c app/a\\ b.h \\\n  /usr/include/x$$y.h \\\r\n  c.h\n\napp/a\\ b.h:\n")), "app/m.c|app/a b.h|/usr/include/x$y.h|c.h");
    check("one with a drive in it", joined(deps_read("C:/x/m.o: C:/x/m.c")), "C:/x/m.c");
    check("an empty one", joined(deps_read("m.o:\n")) + joined(deps_read("")), "");
    HwLayer l;
    HwFunction on, wait;
    on.name = "hal_on", on.why = "f is a function: the board cannot call the logic";
    wait.name = "hal_wait";
    l.left_out = {on}, l.calls = {wait};
    const std::string left = "hal_on cannot be called on the board: f is a function: the board cannot call the logic";
    check("GNU ld's missing function", hostlogic_link_words("/usr/bin/ld: m.o: in function `main':\nm.c:3:(.text+0x9): undefined reference to `hal_on'\n", l), left);
    check("a Mac's", hostlogic_link_words("Undefined symbols for architecture arm64:\n  \"_hal_on\", referenced from:\n      _main in m.o\n", l), left);
    check("lld's", hostlogic_link_words("ld.lld: error: undefined symbol: hal_on\n>>> referenced by m.c:3\n", l), left);
    check("another's name with it in", hostlogic_link_words("undefined reference to `hal_once'\n", l), "");
    check("one defined twice", hostlogic_link_words("ld: calls.o: multiple definition of `hal_wait'; m.o: first defined here\n", l), "the logic has a hal_wait of its own: say \"hal_wait\": \"here\" under \"calls\"");
    check("a Mac's", hostlogic_link_words("duplicate symbol '_hal_wait' in:\n    m.o\n", l), "the logic has a hal_wait of its own: say \"hal_wait\": \"here\" under \"calls\"");
    check("no main", hostlogic_link_words("(.text+0x1b): undefined reference to `main'\n", l), "none of the logic's sources has a main(): add one that sets it up and runs it");
    check("a function defined", hostlogic_defines("void hal_wait(int ms) ;\nvoid hal_wait(int ms)\n{\n}", "hal_wait"), true);
    check("only called and declared", hostlogic_defines("void hal_wait(int (*f)(int));\nint main(void) { if (hal_wait(2)) { } my_hal_wait(1) ; }", "hal_wait"), false);
}

// ---------------------------------------------------------------- a build

static bool has_cc() {
    ProcessSpec p;
    p.argv = {"cc", "--version"};
    std::string out;
    return process_run(std::move(p), &out) == 0;
}

static void write_project(const std::string& from, const std::string& root) {
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    for (const char* const d : {"app", "hal", "board"}) fs::copy(from + "/" + d, root + "/" + d, fs::copy_options::recursive);
    spew(root + "/.blit/hostlogic.json", slurp(from + "/project.json"));
}

static void replaced(const std::string& path, const std::string& a, const std::string& b) {
    std::string t = slurp(path);
    if (const size_t at = t.find(a); at != std::string::npos) t.replace(at, a.size(), b);
    else check("there to replace", a, "in " + path);
    spew(path, t);
}

static void builds(const std::string& from, const std::string& root) {
    write_project(from, root);
    HostLogics all;
    std::string why;
    if (!hostlogics_read(slurp(root + "/.blit/hostlogic.json"), &all, &why)) return check("the sample's settings", why, "read");
    HostLogic c = all.configs[0];
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    HostLogicBuild b = hostlogic_build(root, c);
    if (!b.ok) return check("the sample builds", b.why + "\n" + b.output, "built");
    check("each source once", static_cast<long long>(b.compiled), 4);
    check("the board's side written", b.board_new && b.program_new, true);
    for (const char* const f : {"blit_wire.h", "blit_board.h", "blit_board.c", "blit_board_calls.c"}) check(f, fs::exists(root + "/board/calls/" + f), true);
    check("the header among what it reads", b.reads.contains(root + "/hal/hal.h") && b.reads.contains(root + "/app/control.h") && b.reads.contains(root + "/app/main.c"), true);
    b = hostlogic_build(root, c);
    check("again: nothing to do", b.ok && !b.compiled && !b.program_new && !b.board_new, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    replaced(root + "/app/control.c", "#define GAIN 4", "#define GAIN 8");
    b = hostlogic_build(root, c);
    check("one source changed: it alone", b.ok && b.program_new && !b.board_new ? static_cast<long long>(b.compiled) : -1, 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    spew(root + "/app/control.h", slurp(root + "/app/control.h") + "\n");
    check("a header: what includes it", static_cast<long long>(hostlogic_build(root, c).compiled), 2);
    replaced(root + "/app/control.c", "return c->heater;", "return c->heating;");
    b = hostlogic_build(root, c);
    check("one that does not compile", b.ok ? "built" : b.why, "the logic does not compile");
    has("what the compiler said, from the project's folder", b.output, "app/control.c:");
    check("the program before it still there", fs::exists(b.program.empty() ? hostlogic_folder(root, c) + "/logic" : b.program), true);
    replaced(root + "/app/control.c", "return c->heating;", "return c->heater;");
    b = hostlogic_build(root, c);
    check("put right", b.ok && b.program_new, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    replaced(root + "/hal/hal.h", "void hal_heater(unsigned percent);", "void hal_heater(unsigned percent);\nvoid hal_fan(uint8_t speed);");
    b = hostlogic_build(root, c);
    check("a call more: the board's side too", b.ok && b.program_new && b.board_new, true);
    c.said.clear();
    b = hostlogic_build(root, c);
    check("a function of the logic's own, not said", b.ok ? "built" : b.why, "the logic has a hal_delay_ms of its own: say \"hal_delay_ms\": \"here\" under \"calls\"");
    c = all.configs[0];
    replaced(root + "/app/main.c", "    printf(\"done\\n\");", "    hal_on_button(0, 0);\n    printf(\"done\\n\");");
    b = hostlogic_build(root, c);
    check("a call that cannot be carried", b.ok ? "built" : b.why, "hal_on_button cannot be called on the board: pressed is a function: the board cannot call the logic");
    c.sources = {"app/none.c"};
    check("a source that is not there", hostlogic_build(root, c).why, "there is no app/none.c");
    c.headers = {"hal/none.h"};
    check("a header that is not there", hostlogic_build(root, c).why, "there is no hal/none.h");
    // The project's own command.
    c = all.configs[0];
    replaced(root + "/app/main.c", "    hal_on_button(0, 0);\n", "");
    c.sources.clear(), c.build = "cc -pthread -Ihal -Iapp app/main.c app/control.c {files} -o own", c.program = "own";
    b = hostlogic_build(root, c);
    check("a build of the project's own", b.ok ? b.program : b.why + b.output, root + "/own");
    c.program = "other";
    check("one that makes something else", hostlogic_build(root, c).why, "the build made no other");
}

// ---------------------------------------------------------------- a board made up in memory

struct Fake : CallLink {
    struct State {
        std::mutex mu;
        u32 layer = 0;
        bool here = true, again = true;
        int asked = 0, opens = 0;
        double byte_us = 0;
        std::function<std::string(u64 call, std::string_view args)> answer;
    };
    std::shared_ptr<State> s;
    explicit Fake(std::shared_ptr<State> st) : s(std::move(st)) {}
    bool ask(std::string_view body, std::string* told, std::string* why, int, const std::atomic<bool>&) override {
        std::unique_lock l(s->mu);
        if (!s->here) return l.unlock(), std::this_thread::sleep_for(std::chrono::milliseconds(20)), *why = "the board does not answer", false;
        size_t at = 0;
        u64 call = 0;
        hw_get_u(body, &at, &call);
        *told = std::string(1, '\0');
        if (!call) hw_put_u(told, s->layer), hw_put_u(told, 128), hw_put_u(told, 4);
        else if (call == 1) *told += body.substr(at);
        else ++s->asked, *told = s->answer(call - 2, body.substr(at));
        const double us = s->byte_us * static_cast<double>(body.size() + told->size());
        l.unlock();
        // (Watched, not slept: a busy Mac makes 5 ms of a sleep of 0.1 ms,
        // each time, and a link that slow is over the calls' limit by itself.)
        for (const u64 from = now_ns(); static_cast<double>(now_ns() - from) < us * 1000;) {}
        return true;
    }
    bool opened_again() override {
        const std::lock_guard l(s->mu);
        return std::exchange(s->again, false);
    }
    void rest() override {}
    void open() override {
        const std::lock_guard l(s->mu);
        ++s->opens;
    }
    void let_go(std::function<void()> gone) override { gone(); }
    void close(const std::string&) override {}
    bool held() const override { return true; }
};

static std::string shown(const CallBroker& b, const CallLimits& limits) {
    const CallBroker::Look l = b.look();
    CallsShown s;
    s.title = "title", s.functions = &l.functions, s.tallies = &l.tallies, s.cost = l.cost, s.measured = l.measured, s.limits = limits, s.calls = &l.calls, s.made = l.made;
    ChipText t;
    calls_text(&t, s);
    return t.text;
}

static void broker(const std::string& from, const std::string& root) {
    write_project(from, root);
    HostLogics all;
    std::string why;
    (void)hostlogics_read(slurp(root + "/.blit/hostlogic.json"), &all, &why);
    HostLogic c = all.configs[0];
    c.args = {"4"};
    HostLogicBuild b = hostlogic_build(root, c);
    if (!b.ok) return check("the sample builds", b.why + "\n" + b.output, "built");
    auto st = std::make_shared<Fake::State>();
    st->layer = b.layer.number() ^ 1;
    st->byte_us = 5;
    int temperature = 2000;
    st->answer = [&](u64 call, std::string_view) -> std::string {
        const std::string& name = b.layer.calls[static_cast<size_t>(call)].name;
        std::string a(1, '\0');
        if (name == "hal_i2c_read") return a + std::string("\0\x5a\0\x32\x10", 5);
        if (name == "hal_sensor_read") {
            a += '\0', hw_put_u(&a, static_cast<u64>(temperature += 10) << 1), hw_put_u(&a, 400);
            return a + '\1';
        }
        if (name == "hal_page_write") std::this_thread::sleep_for(std::chrono::milliseconds(12));
        return name == "hal_led" || name == "hal_heater" ? a : a + '\0';
    };
    const std::string dir = hostlogic_folder(root, c);
    std::string out;
    {
        CallsSpec s;
        s.layer = b.layer, s.name = c.name, s.link = "a board made up", s.folder = dir, s.limits = c.limits, s.answer_ms = 400;
        s.limits.own_us["hal_i2c_read"] = 1;  // (what no link does)
        const CallLimits limits = s.limits;
        s.board = std::make_unique<Fake>(st);
        CallBroker k(std::move(s));
        k.board()->open();
        check("a board with another header's program", until([&] { return k.look().state == CallBroker::kOther; }), true);
        check("the logic is told", run_logic(b, c, &out), 4);
        check("in a sentence", out, "board: the board's program was built with another hardware header than the logic: build and flash it\n");
        {
            const std::lock_guard l(st->mu);
            st->layer = b.layer.number(), st->again = true;
        }
        check("flashed", until([&] { return k.look().state == CallBroker::kReady; }), true);
        check("the logic runs", run_logic(b, c, &out), 0);
        check("with the board's answers", out, "sensor 5a003210\n20.10 C, heater 35%\n20.20 C, heater 32%\n20.30 C, heater 30%\n20.40 C, heater 27%\ndone\n");
        until([&] { return !k.look().running; });
        const CallBroker::Look l = k.look();
        check("its calls", static_cast<long long>(l.made), 2 + 4 * 3 + 1);
        check("the measured link", l.measured, true);
        const std::string t = shown(k, limits);
        has("a call that takes too long", t, "  over its limit the one time");
        has("one the link cannot make in time", t, "  too slow for this link, which takes ");
        has("a call, read", t, "  hal_i2c_read(address: 68, length: 4) = HAL_OK, data: [5a 00 32 10]\n");
        has("a struct given back", t, "  hal_sensor_read() = HAL_OK, out: {centi_c: 2040, permille: 400, valid: true}\n");
        // Built again, run again: the same link.
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        replaced(root + "/app/control.c", "#define GAIN 4", "#define GAIN 2");
        const HostLogicBuild b2 = hostlogic_build(root, c);
        k.layer(b2.layer);
        check("the logic changed, run again", run_logic(b2, c, &out), 0);
        has("with its change", out, "20.50 C, heater 50%\n");
        until([&] { return !k.look().running; });
        check("the board was opened once", st->opens, 1);
        check("runs", static_cast<long long>(k.look().runs), 2);
        // A call the board does not answer; one it cannot carry.
        {
            const std::lock_guard g(st->mu);
            st->answer = [](u64, std::string_view) { return std::string("\2"); };
        }
        check("a call with no room for it", run_logic(b2, c, &out), 4);
        check("says which", out, "board: hal_i2c_write: it takes more bytes than the board's program has room for (BLIT_BOARD_ROOM, 128 there)\n");
        {
            const std::lock_guard g(st->mu);
            st->here = false;
        }
        check("a board gone", run_logic(b2, c, &out), 4);
        has("says so", out, "board: ");
        has("what was not made", k.look().failed, "the board does not answer");
        check("another program than the header's", hostlogic_build(root, c).ok, true);
    }
    check("the way to blit taken away with it", fs::exists(dir + "/link"), false);
    check("the logic alone", run_logic(b, c, &out), 4);
    check("says what to do", out, "board: blit has no link to the board open (\"Run the logic here, its hardware calls on the board\")\n");
}

// ---------------------------------------------------------------- recordings

static void recordings(const std::string& from, const std::string& root) {
    CallRecording r, again;
    r.name = "app", r.link = "ttyACM0, \"115200\"", r.when = "2026-12-23 21:40", r.cost = {812.5, 87};
    HwFunction get, led;
    hw_function_read("get(address:u8,data:out u8[],length:u32)->i32", &get);
    hw_function_read("led(on:bool)->void", &led);
    r.functions = {get, led};
    r.calls = {{10, 900, 0, std::string("\x48\3\2", 3), std::string("\0\1\2", 3), false}, {2000, 700, 1, "\1", "", false}, {3000, 700, 0, std::string("\x48\3\2", 3), std::string("\0\3\4", 3), false}};
    std::string text = call_recording_head(r), why;
    for (const CallMade& c : r.calls) text += call_recording_line(c);
    check("a call's line", call_recording_line(r.calls[0]), "[10,900,0,\"480302\",\"000102\"]\n");
    if (!call_recording_read(text, &again, &why)) return check("a recording", why, "read");
    check("read again", again.name + again.link + again.when + again.functions[0].text() + again.calls[2].told, r.name + r.link + r.when + get.text() + r.calls[2].told);
    check("the link's cost", static_cast<long long>(again.cost.of(10)), 1682);
    check("one cut off as it was written", call_recording_read(text + "[4000,7", &again, &why) ? static_cast<long long>(again.calls.size()) : -1, 3);
    const auto no = [&](const std::string& t, const std::string& say) { check(say.c_str(), call_recording_read(t, &again, &why) ? "read" : why, say); };
    no("", "it is empty");
    no("hello\n", "it is no recording of a board's calls");
    no("{\"blit calls\":2}\n", "it was made by a newer blit");
    no(call_recording_head(r) + "[1,2,9,\"\",\"\"]\n", "line 2 is no call of a recording's");
    no(call_recording_head(r) + "[1,2,0,\"4g\",\"\"]\n", "line 2 is no call of a recording's");

    CallReplay p(std::make_shared<CallRecording>(r));
    CallMade c;
    check("the first", p.answer(get, r.calls[0].asked, &c) ? hex(c.told) : "none", "000102");
    check("in order", static_cast<long long>(p.apart()), 0);
    check("one no longer made is stepped over", p.answer(get, r.calls[0].asked, &c) ? hex(c.told) : "none", "000304");
    check("and said", p.first_apart(), "call 2 is get(address: 72, length: 2), and the recording has led(on: true)");
    check("past its end: the last one there was", p.answer(get, r.calls[0].asked, &c) && c.apart ? hex(c.told) : "none", "000304");
    check("with other arguments, the function's last answer", p.answer(led, std::string(1, '\0'), &c) && c.apart ? "given" : "none", "given");
    HwFunction other;
    hw_function_read("get(address:u16)->i32", &other);
    check("a function it has not", p.answer(other, "\1", &c), false);

    CallTally t;
    for (const u32 us : {300u, 100u, 9000u}) t.add({0, us, 0, "ab", "c", false}, 5000);
    check("a function's times", std::to_string(t.typical_us()) + " " + std::to_string(t.worst_us) + " " + std::to_string(t.late) + " " + std::to_string(t.bytes), "300 9000 1 9");

    // The run before, with no board.
    HostLogics all;
    (void)hostlogics_read(slurp(root + "/.blit/hostlogic.json"), &all, &why);
    HostLogic h = all.configs[0];
    h.args = {"4"};
    write_project(from, root + "-replay");
    const std::string there = root + "-replay";
    const HostLogicBuild b = hostlogic_build(there, h);
    auto kept = std::make_shared<CallRecording>();
    // (The third of the runs above is the one before the last: neither was whole. So the sample's, recorded here first.)
    const std::string dir = hostlogic_folder(there, h);
    auto st = std::make_shared<Fake::State>();
    st->layer = b.layer.number();
    st->answer = [&](u64 call, std::string_view) -> std::string {
        const std::string& name = b.layer.calls[static_cast<size_t>(call)].name;
        const std::string a(1, '\0');
        if (name == "hal_i2c_read") return a + std::string("\0\1\2\3\4", 5);
        if (name == "hal_sensor_read") return a + std::string("\0\x90\x1f\x64\1", 5);
        return name == "hal_led" || name == "hal_heater" ? a : a + '\0';
    };
    const auto spec = [&] {
        CallsSpec s;
        s.layer = b.layer, s.name = h.name, s.link = "a board made up", s.folder = dir;
        return s;
    };
    std::string first, second;
    {
        CallsSpec s = spec();
        s.board = std::make_unique<Fake>(st);
        CallBroker k(std::move(s));
        check("recorded", run_logic(b, h, &first), 0);
        until([&] { return !k.look().running; });
    }
    if (!call_recording_read(slurp(dir + "/last.calls"), kept.get(), &why)) return check("the recording of a run", why, "read");
    check("each call in it", static_cast<long long>(kept->calls.size()), 15);
    {
        CallsSpec s = spec();
        s.replay = kept;
        CallBroker k(std::move(s));
        check("replayed", run_logic(b, h, &second), 0);
        check("as it was", second, first);
        until([&] { return !k.look().running; });
        const CallBroker::Look l = k.look();
        check("in step", static_cast<long long>(l.apart + l.left), 0);
        check("the board was asked nothing more", st->asked, 15);
        h.args = {"6"};
        check("a longer run", run_logic(b, h, &second), 0);
        until([&] { return !k.look().running; });
        has("leaves the recording", k.look().first_apart, "call 16 is hal_sensor_read(), and the recording ends there");
    }
    check("a replay records nothing", fs::exists(dir + "/previous.calls"), false);
}

// ---------------------------------------------------------------- each kind of call, over a port, to C built for a board

static void kinds(const std::string& from, const std::string& root) {
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::copy(from + "/kinds", root, fs::copy_options::recursive);
    HostLogic c;
    c.name = "kinds", c.sources = {"app.c"}, c.headers = {"kinds.h"}, c.cflags = {"-Wall", "-Wextra", "-Werror"};
    const HostLogicBuild b = hostlogic_build(root, c);
    if (!b.ok) return check("each kind of call builds", b.why + "\n" + b.output, "built");
    std::string out;
    ProcessSpec cc;
    cc.argv = {"cc", "-Wall", "-Wextra", "-Werror", "-I.", "-Iboard_calls", "board.c", "board_calls/blit_board.c", "board_calls/blit_board_calls.c", "-o", "board"}, cc.cwd = root, cc.err = Stdio::kOut;
    if (process_run(std::move(cc), &out, 60000)) return check("the board's side builds", out, "built");
    ProcessSpec bp;
    bp.argv = {root + "/board"}, bp.in = Stdio::kPipe, bp.err = Stdio::kAppend, bp.log = root + "/heard";
    Process board;
    std::string why, port;
    if (!process_start(bp, &board, &why)) return check("the board", why, "started");
    for (char ch; ::read(board.out, &ch, 1) == 1 && ch != '\n';) port += ch;
    {
        CallsSpec s;
        s.layer = b.layer, s.name = c.name, s.link = port, s.folder = hostlogic_folder(root, c);
        HwLinkSpec l;
        l.name = "board", l.port.path = port, l.gate = open_gate();
        s.board = call_link_serial(std::move(l));
        CallBroker k(std::move(s));
        k.board()->open();
        check("every kind of call", run_logic(b, c, &out), 0);
        check("what the logic was given", out,
              "adc 65003\nwrite 0 -1, read -1 0 1 4 9 16\ntransfer -3 10 20 30\nimu 1 -32768 0 7 21.25 2.9\nscale -10.625\nname a board \xC2\xB5\ntimer -1073741822 0\nmac 02 2a\n");
        check("what the board was", slurp(root + "/heard"), "init\npin 13 4\nport 40020000 a5a5\nwrite 72 0 1 0 255 \nwrite 16 null\nlog a \"line\"\n\nlog null\nlevels -5 of 3\n");
        c.args = {"much"};
        check("a call of more than there is room for", run_logic(b, c, &out), 4);
        has("says so", out, "board: levels: what it is given is more than 64 KB\n");
    }
    ::close(board.in), ::close(board.out);
    (void)process_wait(board.pid, 5000);
}

// One thing changed in .blit/hostlogic.json by blit: the rest of its text as somebody wrote it.
static void kept() {
    const std::string had = R"({
  "configs": [
    /* The bench's. */
    { "name": "a", "logic": { "sources": ["a.c"], "why": "ours" }, "hardware": { "headers": ["hal.h"] }, "link": "serial" }  // (the port is asked for)
  ]
}
)";
    HostLogics all;
    std::string why, text = had;
    check("comments", named_parse(kHostLogics, had, &all, &why) ? "read" : why, "read");
    const std::string was = hostlogics_text(all);
    all.configs.at(0).link = "serial:/dev/ttyACM0";
    const auto again = [](const std::string& t, std::string* out, std::string* bad) {
        HostLogics back;
        return named_parse(kHostLogics, t, &back, bad) && (*out = hostlogics_text(back), true);
    };
    check("changed", named_change(kHostLogics.file, &text, was, hostlogics_text(all), again, &why) ? "done" : why, "done");
    std::string want = had;
    want.replace(want.find("\"serial\""), 8, "\"serial:/dev/ttyACM0\"");
    check("that alone", text, want);
}

int main(int argc, char** argv) {
    if (argc >= 3 && !std::strcmp(argv[1], "board")) {
        HostLogics all;
        std::string why;
        if (!hostlogics_read(slurp(std::string(argv[2]) + "/.blit/hostlogic.json"), &all, &why)) return std::printf("%s\n", why.c_str()), 1;
        const HostLogicBuild b = hostlogic_build(argv[2], *hostlogic_find(all));
        std::printf("%s%s\n", b.output.c_str(), b.ok ? "built" : b.why.c_str());
        for (const HwFunction& f : b.layer.calls) std::printf("%s\n", f.text().c_str());
        for (const HwFunction& f : b.layer.left_out) std::printf("left out: %s, %s\n", f.name.c_str(), f.why.c_str());
        return !b.ok;
    }
    if (argc >= 7 && !std::strcmp(argv[1], "live")) return live(argv[2], argv[3], argv[4], argv[5], argv[6]);
    std::signal(SIGPIPE, SIG_IGN);
    const std::string from = argc > 1 ? argv[1] : "tests/hostlogic";
    settings();
    kept();
    words();
    if (!has_cc()) return std::printf("no cc: the builds are not tried\n"), failed != 0;
    const char* const tmp = std::getenv("TMPDIR");
    const std::string root = fs::canonical(tmp && *tmp ? tmp : "/tmp").string() + "/hostlogic-" + std::to_string(::getpid());
    builds(from, root);
    broker(from, root);
    recordings(from, root);
    kinds(from, root);
    // (A run before the board's program was built: said with what to do, not
    // the ELF reader's words for a file that is not there.)
    std::string no;
    u64 at = 0;
    bool big = false;
    check("no ELF yet", hostlogic_box(root + "/logic.elf", &at, &big, &no) ? "read" : no, "logic.elf is not there: build the board's program and flash it");
    std::error_code ec;
    if (!failed)
        for (const std::string& d : {root, root + "-replay"}) fs::remove_all(d, ec);
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed != 0;
}
