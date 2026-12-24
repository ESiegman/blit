// The first step whose result changes (stepcheck.hpp), read from what its
// script said: of a race in an OpenCL kernel under PoCL (recorded,
// tests/steps/pocl.txt), and of each other way a run can differ; and what
// type a buffer's values look like. The script itself and blit_steps.c are run
// by tests/drive/stepcheck.py.
#include <bit>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "stepcheck.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool good) { check(what, good ? "yes" : "no", "yes"); }

static StepsReport read(const std::string& out, u32 runs = 6, std::string* doing = nullptr) {
    StepsReader r;
    for (const std::string_view l : str_split(out, '\n'))
        if (r.line(l) && doing) *doing += (doing->empty() ? "" : "|") + r.doing();
    return r.report({"./race", runs});
}
static std::string text(const StepsReport& r, const std::string& root, std::vector<StepsRow>* rows) {
    ViewText t;
    rows->clear();
    steps_text(&t, rows, r, root);
    check("a row for each line", rows->size() == str_split(t.text, '\n').size() - 1);
    return t.text;
}

static void recorded() {
    std::ifstream in("tests/steps/pocl.txt");
    std::stringstream s;
    s << in.rdbuf();
    std::string doing;
    StepsReport r = read(s.str(), 6, &doing);
    check("how far it is", doing.starts_with("run 1 of 6, kernel by kernel|run 2 of 6") && doing.ends_with("run 2 of 6 at most, for the step's values"));
    check("the step", steps_headline(r), "The first result that changes is smooth's (step 3 of 4)");
    check("what of it, and the step before", r.what == StepsReport::kResult && r.before == "scale" && r.changed_runs == 3 && !r.overlapping);
    check("its place: libc's have none", r.places.size() == 1 && r.places[0].file == "/tmp/cl/race.c" && r.places[0].line == 18 && r.places[0].function == "main");
    check("one buffer, as floats", r.buffers.size() == 1 && r.buffers[0].type == "f4" && r.buffers[0].values == 1048576 && r.buffers[0].differ == 305834);
    std::vector<StepsRow> rows;
    const std::string t = text(r, "/tmp/cl", &rows);
    check("the tab", t.find("  race.c:18  in main\n") != std::string::npos && t.find("Buffer 1  4194304 bytes: 305834 of 1048576 values differ, read as f32") != std::string::npos);
    const std::vector<BuildProblem> p = steps_problems(r, "/tmp/cl");
    check("a problem at its place", p.size() == 1 && p[0].line == 18 && p[0].message == "The first result that changes is smooth's (step 3 of 4), in 3 of the 5 runs after the first" && p[0].notes.size() == 1);
    steps_read_as(&r.buffers[0], "f2");
    check("read as another type", r.buffers[0].values == 2097152 && r.buffers[0].differ == 606207 && !r.buffers[0].some.empty());
}

static const std::string kHead = "\n==blit== part head\n";

static void kinds() {
    std::vector<StepsRow> rows;
    StepsReport r = read(kHead + "mode each\nstatus 0\nsteps 40\nchanged 0\noverlapped 1\n\n==blit== end\n");
    check("all the same", steps_headline(r), "40 steps gave the same results in all 6 runs, with the kernels overlapping too");
    check("no problem then", steps_problems(r, "/p").empty());

    r = read(kHead + "mode each\nstatus 0\nsteps 1\nchanged 0\noverlapped 0\n\n==blit== part printed\n< 1.5\n> 1.25\n\n==blit== end\n");
    check("only what is printed differs", steps_headline(r) + "; " + r.printed_first + " " + r.printed_other, "1 step gave the same results in all 6 runs; 1.5 1.25");
    check("and is shown", text(r, "/p", &rows).find("What it printed differs, though\n  1.5\n  1.25\n") != std::string::npos);

    r = read(kHead + "mode waits\nstatus 0\nsteps 3\nchanged 2\nfound 2 out\n\n==blit== part first\nl _Z4fillPf\ns 1 w hipDeviceSynchronize\nl _Z5scalePf\nl _Z3addPf\ns 2 w hipMemcpy\no 1 00\n\n==blit== part lines\n__device_stub__add\t/p/a.hip:3\t\nrun()\t/lib/torch.cpp:7\t\nmain\t/p/a.cpp:9 (discriminator 2)\t\n\n==blit== part buffer 1\n\n==blit== end\n");
    check("overlapping kernels", steps_headline(r), "Results changed by the wait hipMemcpy (wait 2 of 3), only when kernels overlap");
    check("those launched since the wait before", r.launched == std::vector<std::string>{"scale(float*)", "add(float*)"});
    check("the project's own place first, no stub's", r.places.size() == 2 && steps_place(r, "/p") == 1 && steps_place(r, "/q") == 0 && steps_problems(r, "/p")[0].line == 9);
    check("values that were not caught", text(r, "/p", &rows).find("Buffer 1  its values were not caught changing again") != std::string::npos);

    r = read(kHead + "mode each\nstatus 0\nsteps 9\nchanged 5\nfound 4 in\nothers 1\n\n==blit== part first\ns 3 k a\ns 4 k b\n\n==blit== end\n");
    check("the host's doing", steps_headline(r), "b (step 4 of 9) was given other data by the host, before any result changed");
    check("other processes are told of", r.notes.size() == 1);

    r = read(kHead + "mode each\nstatus 0\nsteps 9\nchanged 5\nfound 4 order\n\n==blit== part first\ns 4 k b\n\n==blit== part other\ns 4 k c\n\n==blit== end\n");
    check("another step", steps_headline(r) + "; " + r.other_name, "The steps themselves change, from step 4 of 9 (b); c");

    r = read(kHead + "mode each\nstatus 0\nsteps 0\nchanged 0\n\n==blit== end\n");
    check("no step", r.what == StepsReport::kNoSteps && r.error.empty() && text(r, "/p", &rows).find("-cudart=shared") != std::string::npos);
    check("a command that fails", steps_headline(read(kHead + "mode each\nstatus 127\nsteps 0\n\n==blit== part err\nsh: ./race: not found\n\n==blit== end\n")), "The command failed (status 127): sh: ./race: not found");
    check("a machine that cannot", steps_headline(read("\n==blit== part error\nIt needs Linux\n\n==blit== end\n")), "It needs Linux");
    check("cut short", steps_headline(read("\n==blit== run 1 6 each\n")), "The runs did not come to their end");

    u32 n = 0;
    std::string why;
    check("how many", steps_runs_parse(" 20 ", &n, &why) && n == 20 && !steps_runs_parse("1", &n, &why) && !steps_runs_parse("ten", &n, &why));
}

template <typename T, size_t N>
static StepBuffer pieces(const T (&a)[N], const T (&b)[N]) {
    static_assert(sizeof a == 8);
    StepBuffer x;
    x.bytes = 64;
    x.pieces.push_back({8, std::bit_cast<u64>(a), std::bit_cast<u64>(b)});
    return x;
}

static void types() {
    check("floats", steps_guess(pieces<float, 2>({1.5f, 200.25f}, {1.5f, 200.5f})), "f4");
    check("doubles", steps_guess(pieces<double, 1>({3.0000000000012}, {3.0000000000009})), "f8");
    StepBuffer few = pieces<double, 1>({1.5}, {2});
    check("one float beside a 0, or a double with few digits: a float", steps_guess(few), "f4");
    few.pieces.resize(3, few.pieces[0]);
    check("three of them: doubles", steps_guess(few), "f8");
    check("whole numbers", steps_guess(pieces<i32, 2>({3, -7}, {4, -7})), "i4");
    StepBuffer b = pieces<i32, 2>({3, -7}, {4, -9});
    steps_read_as(&b, "i4");
    check("where they are", b.some.size() == 2 && b.some[1].index == 3 && b.some[1].first == "-7" && b.some[1].other == "-9");
}

int main() {
    recorded();
    kinds();
    types();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("stepcheck: ok\n");
    return failed ? 1 : 0;
}
