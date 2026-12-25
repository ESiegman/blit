// The provenance log's reading of a command (provlog.hpp): its words, which
// of them it writes, and which files it names are sources it read; and a run
// written as a line and read back.
#include <stdlib.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <stop_token>
#include <string>

#include "provlog.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Each word, one the command writes after a ">".
static std::string words(const char* cmd) {
    std::string out;
    for (const ProvWord& w : prov_words(cmd)) out += (out.empty() ? "" : "|") + std::string(w.output ? ">" : "") + w.text;
    return out;
}

int main() {
    check("a compiler's output", words("gcc -O2 -o app main.c"), "gcc|-O2|-o|>app|main.c");
    check("one said with an equals sign", words("tool --output=out.csv in.csv"), "tool|>out.csv|in.csv");
    check("dd's", words("dd if=a.img of=b.img"), "dd|if=a.img|>b.img");
    check("redirections", words("./run.sh <in.txt >out.txt 2>err.txt && cat out.txt"), "./run.sh|in.txt|>out.txt|>err.txt|cat|out.txt");
    check("appended, forced, both, and none", words("a >> b; c >| d; e &> f; g 2>&1 | h"), "a|>b|c|>d|e|>f|g|>1|h");
    check("quotes, a quoted sign no redirection", words("python 'my script.py' -o \"a b.csv\" '>' x"), "python|my script.py|-o|>a b.csv|>|x");
    check("the next command's words are its own", words("tool -o; ls x"), "tool|-o|ls|x");
    check("a quote not closed", words("echo 'a b"), "echo|a b");
    check("nothing", words("  "), "");
    auto source = [](const char* path, const char* head) { return std::string(prov_is_source(path, head) ? "source" : "output"); };
    check("a script by its name", source("/p/gen.py", "im"), "source");
    check("a script by how it starts", source("/p/gen", "#!"), "source");
    check("a makefile", source("/p/Makefile", "al"), "source");
    check("a program", source("/p/app", "\x7f" "E"), "output");
    check("data", source("/p/out.csv", "a,"), "output");
    check("a folder's dot is not the name's", source("/p.py/app", ""), "output");
    ProvRun r;
    r.cmd = "gcc -o app main.c", r.dir = "/p", r.started = 5, r.ended = 6;
    r.inputs.push_back({"/p/main.c", "ab", 3}), r.written.push_back({"/p/app", "cd", 9});
    const std::vector<ProvRun> back = prov_runs_read(prov_line(r) + "\nnot a run\n");
    check("a run read back", back.size() == 1 ? back[0].cmd + " " + back[0].inputs.at(0).path + " " + back[0].written.at(0).path : std::to_string(back.size()), "gcc -o app main.c /p/main.c /p/app");
    // Files as they are now, against what was kept of them.
    std::string dir = (std::getenv("TMPDIR") ? std::getenv("TMPDIR") : std::string("/tmp")) + "/provlog-XXXXXX";
    if (!::mkdtemp(dir.data())) return std::perror("mkdtemp"), 1;
    const std::string small = dir + "/small", large = dir + "/large";
    auto write = [](const std::string& path, const char* text, i64 at) {
        std::FILE* f = std::fopen(path.c_str(), at ? "r+b" : "wb");
        if (!f || ::fseeko(f, at, SEEK_SET) != 0 || std::fputs(text, f) < 0) std::perror(path.c_str()), ++failed;
        if (f) std::fclose(f);
    };
    write(small, "one", 0);
    ProvFile then{small, {}, 0};
    then.hash = prov_hash(small, &then.size);
    check("its hash and size", then.hash + " " + std::to_string(then.size), "3822b9513ee0e701 3");
    check("the same", prov_now(then), "the same");
    write(small, "two", 0);
    check("changed, as long as it was", prov_now(then), "**changed**");
    write(small, "three", 0);
    check("longer", prov_now(then), "**changed**");
    check("gone", prov_now({dir + "/none", "ab", 1}), "gone");
    check("not read then", prov_now({small, "", 0}), "not known (it could not be read then)");
    std::stop_source stop;
    stop.request_stop();
    check("stopped", prov_hash(small, nullptr, stop.get_token()), "");
    // A file of 1 GiB of zeros (a hole: it takes no room) and one byte more: that byte counts.
    constexpr u64 kGiB = 1ull << 30, kPrime = 1099511628211ull;
    u64 h = 1469598103934665603ull, p = kPrime;
    for (int i = 0; i < 30; ++i) p *= p;  // (a zero's step is a multiplication by kPrime: 2^30 of them)
    h *= p;
    const std::string zeros = std::format("{:016x}", h), whole = std::format("{:016x}", (h ^ 'x') * kPrime);
    write(large, "", 0);
    write(large, "x", static_cast<i64>(kGiB));
    check("the last byte of a large file counts", prov_now({large, whole, kGiB + 1}), "the same");
    check("an older log's, of its first GiB", prov_now({large, zeros, kGiB}), "the same in its first GB (no more of it was kept)");
    std::filesystem::remove_all(dir);
    std::printf(failed ? "%d failed\n" : "provlog: all passed\n", failed);
    return failed ? 1 : 0;
}
