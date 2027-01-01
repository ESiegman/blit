// Compile times kept at each commit (compiletimes.hpp), in a folder of its
// own: a file's last at each commit, a build folder's apart from another's;
// and what has grown, worked out: a file that steps up at a commit and
// stays, one that is slow once, a busier machine, every file alike.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "scratch.hpp"
#include "blitstate.hpp"
#include "compiletimes.hpp"
#include "statedb.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Files a, b, c... at commits 1, 2, 3...: a row of times for each file.
static std::vector<CompileTime> times(const std::vector<std::vector<double>>& files) {
    std::vector<CompileTime> out;
    for (size_t f = 0; f < files.size(); ++f)
        for (size_t c = 0; c < files[f].size(); ++c)
            if (files[f][c] > 0) out.push_back({std::string(1, static_cast<char>('a' + f)), std::to_string(c + 1), static_cast<i64>(100 * (c + 1)), files[f][c]});
    return out;
}

static std::string growth(const std::vector<std::vector<double>>& files) {
    const CompileGrowth g = compile_growth(times(files));
    char t[64];
    std::snprintf(t, sizeof t, "%.2f", g.all);
    std::string s = "all " + std::string(t) + (g.all_commit.empty() ? "" : "@" + g.all_commit);
    for (const CompileGrowth::File& f : g.files) {
        std::snprintf(t, sizeof t, " %s %.0f>%.0f@%s", f.out.c_str(), f.before, f.now, f.commit.c_str());
        s += t;
    }
    return s;
}

int main() {
    check("one commit: nothing to compare", growth({{1000}, {2000}}), "all 1.00");
    check("a file that steps up and stays", growth({{1000, 1010, 2000, 2050}, {500, 500, 500, 500}}), "all 1.00 a 1005>2050@3");
    check("a file slow once", growth({{1000, 2000, 1000}, {500, 500, 500}}), "all 1.00");
    check("a small file's, too little to matter", growth({{100, 250}, {500, 500}}), "all 1.00");
    check("not built at every commit", growth({{1000, 0, 0, 1700}, {500, 500, 500, 500}}), "all 1.00 a 1000>1700@4");
    // (The third build ran with the machine half as fast: no file stands
    // out, and it is as fast again at the fourth.)
    check("a busy machine", growth({{1000, 1000, 2000, 1000}, {500, 500, 1000, 500}, {800, 800, 1600, 800}, {900, 900, 1800, 900}, {700, 700, 1400, 700}}), "all 1.00");
    check("every file alike, for good, and one more than the rest",
          growth({{1000, 1000, 1500, 1500}, {500, 500, 750, 750}, {800, 800, 1200, 1200}, {900, 900, 1350, 1350}, {700, 700, 1050, 1050}, {600, 600, 1800, 1800}}), "all 1.50@3 f 900>1800@3");

    {
        // (Seven builds: the first two too old to count, one of the last five answered by a cache.)
        std::string got;
        for (const auto& [out, ms] : compile_times_usual(times({{9000, 9000, 1000, 1100, 5, 1200, 1300}, {400, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0}}))) got += out + " " + std::to_string(static_cast<int>(ms)) + "; ";
        check("how long each file usually takes", got, "a 1100; b 400; ");
    }

    std::string dir = scratch_name("blit-compiletimes-XXXXXX");
    if (!::mkdtemp(dir.data())) return 1;
    std::string why;
    const std::unique_ptr<StateDb> db = StateDb::open(dir + "/state.db", project_state_schema(""), &why);
    if (!db) {
        std::printf("FAIL: the state opens: %s\n", why.c_str());
        return 1;
    }
    GitHead one, two;
    one.commit = "one", two.commit = "two";
    bool ok = compile_times_add(*db, one, 10, "/p/b", {{"a.o", 100}, {"b.o", 200}}) && compile_times_add(*db, one, 20, "/p/b", {{"a.o", 150}}) &&
              compile_times_add(*db, two, 30, "/p/b", {{"a.o", 175.5}}) && compile_times_add(*db, two, 30, "/p/release", {{"a.o", 900}}) && compile_times_add(*db, {}, 40, "/p/b", {{"a.o", 1}});
    std::string got = ok ? "" : "not added";
    for (const CompileTime& t : compile_times_of(*db, "/p/b")) {
        char x[64];
        std::snprintf(x, sizeof x, "%s@%s %lld %.1f; ", t.out.c_str(), t.commit.c_str(), static_cast<long long>(t.at), t.ms);
        got += x;
    }
    check("each file's last at each commit, this folder's", got, "b.o@one 10 200.0; a.o@one 20 150.0; a.o@two 30 175.5; ");
    std::filesystem::remove_all(dir);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("compiletimes: ok\n");
    return failed ? 1 : 0;
}
