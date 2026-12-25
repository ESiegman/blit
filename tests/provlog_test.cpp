// The provenance log's reading of a command (provlog.hpp): its words, which
// of them it writes, and which files it names are sources it read; and a run
// written as a line and read back.
#include <cstdio>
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
    std::printf(failed ? "%d failed\n" : "provlog: all passed\n", failed);
    return failed ? 1 : 0;
}
