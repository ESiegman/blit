// The unsaved text kept for a crash (unsaved.hpp): a list's lines written
// and read; what this run and another going on have in a folder left to
// them; what a run that ended left found, taken over and taken away; a
// session's own snapshots, from a blit before there were lists; and a
// folder that cannot be written in.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "fsio.hpp"
#include "scratch.hpp"
#include "unsaved.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string text_of(const std::string& path) {
    std::string t;
    return fs_read(path, &t) ? t : "(none)";
}

static bool put(const std::string& folder, const std::string& name, const std::string& text) {
    std::string why;
    const Piece p{text.data(), static_cast<u32>(text.size()), 0};
    return unsaved_write(folder, name, std::span(&p, 1), &why);
}

static size_t count(const std::string& folder) {
    std::error_code ec;
    size_t n = 0;
    for (auto it = std::filesystem::directory_iterator(folder, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) ++n;
    return n;
}

int main(int argc, char** argv) {
    // Another run: its text and list kept in the folder, then it waits to be ended.
    if (argc == 4) {
        const std::string runs = argv[1], folder = argv[2], run = unsaved_run(runs);
        std::string why;
        const bool ok = put(folder, run + ".1", argv[3]) && unsaved_list_write(folder, run, unsaved_line({run + ".1", "/p/other.txt", 1, 2, 3}), &why);
        std::printf("%s\n", ok ? run.c_str() : "failed");
        std::fflush(stdout);
        char c;
        return ::read(0, &c, 1) < 0;
    }
    std::string tmp = scratch_name("blit-unsaved-XXXXXX");
    if (!::mkdtemp(tmp.data())) return std::printf("FAIL: no folder\n"), 1;
    const std::string runs = tmp + "/running", folder = tmp + "/f.unsaved";
    std::string why;

    UnsavedText t;
    check("a line, read back", unsaved_line_read("snap\t1-a.2\t3\t4\t5\t/p/with\ta tab", &t) ? t.name + " " + t.path + " " + std::to_string(t.line + t.col) + " " + std::to_string(t.stamp) : "(not read)", "1-a.2 /p/with\ta tab 7 5");
    check("written the same", unsaved_line(t), "snap\t1-a.2\t3\t4\t5\t/p/with\ta tab\n");
    check("a name that leads out of the folder: refused", unsaved_line_read("snap\t../x\t3\t4\t5\t/p", &t) || unsaved_line_read("snap\t..\t3\t4\t5\t/p", &t) ? "read" : "refused", "refused");

    // Another blit in the folder, going on.
    int in[2], out[2];
    if (::pipe(in) != 0 || ::pipe(out) != 0) return 1;
    const pid_t child = ::fork();
    if (child == 0) {
        ::dup2(in[0], 0), ::dup2(out[1], 1);
        for (const int fd : {in[0], in[1], out[0], out[1]}) ::close(fd);
        ::execl(argv[0], argv[0], runs.c_str(), folder.c_str(), "the other's", static_cast<char*>(nullptr));
        ::_exit(127);
    }
    ::close(in[0]), ::close(out[1]);
    std::string other;
    for (char c; ::read(out[0], &c, 1) == 1 && c != '\n';) other += c;
    const std::string mine = unsaved_run(runs);
    check("a run's name of its own", other.empty() || other == mine ? "the same" : "another", "another");
    check("both go on", std::string(unsaved_running(runs, other) ? "yes" : "no") + (unsaved_running(runs, mine) ? "yes" : "no"), "yesyes");

    check("a text and the list written", put(folder, mine + ".1", "mine") && unsaved_list_write(folder, mine, unsaved_line({mine + ".1", {}, 0, 0, 0}), &why) ? "ok" : why, "ok");
    std::set<std::string> files;
    const size_t none = unsaved_left(folder, runs, {}, &files).size();
    check("nothing left by a run that ended", std::to_string(none) + std::to_string(files.size()), "00");
    put(folder, mine + ".2", "newer");
    unsaved_clean(folder, runs, {mine + ".2"}, {});
    check("only this run's own taken away", text_of(folder + "/" + mine + ".1") + " " + text_of(folder + "/" + other + ".1"), "(none) the other's");

    ::kill(child, SIGKILL);
    ::waitpid(child, nullptr, 0);
    ::close(in[1]), ::close(out[0]);
    check("killed: it does not go on", unsaved_running(runs, other) ? "yes" : "no", "no");
    const std::vector<UnsavedText> left = unsaved_left(folder, runs, {}, &files);
    check("its text left, and whose it is", left.size() == 1 ? left[0].path + " " + text_of(folder + "/" + left[0].name) : "(none)", "/p/other.txt the other's");
    check("its files to take away", std::to_string(files.size()), "2");
    unsaved_clean(folder, runs, {mine + ".2"}, files);
    check("taken away once they are", std::to_string(count(folder)), "2");  // (this run's text and list)
    (void)unsaved_list_write(folder, mine, {}, &why);
    unsaved_clean(folder, runs, {}, {});
    check("nothing left: the folder goes", fs_kind(folder) ? "there" : "gone", "gone");

    // A session of a blit before there were lists names its texts itself (PID-N).
    put(folder, "999999999-1", "old");
    files.clear();
    const size_t found = unsaved_left(folder, runs, {{"999999999-1", "/p/a", 0, 0, 0}, {"999999999-2", "/p/gone", 0, 0, 0}}, &files).size();
    check("an older blit's, named by its session", std::to_string(found) + " " + (files.empty() ? "(none)" : *files.begin()), "1 999999999-1");

    if (::geteuid() != 0) {  // (root writes anywhere)
        ::chmod(folder.c_str(), 0555);
        why.clear();
        check("a folder that cannot be written in: said", put(folder, mine + ".3", "x") ? "written" : "not", "not");
        check("the list too", unsaved_list_write(folder, mine, "x\n", &why) ? "written" : why.empty() ? "no reason" : "not", "not");
        ::chmod(folder.c_str(), 0755);
    }
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    if (!failed) std::printf("unsaved: ok\n");
    return failed != 0;
}
