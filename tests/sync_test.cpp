// Sync instead of an agent (sync.hpp): .blit/sync.json read, what is left
// out, and the commands (the drive test runs them, with real rsync over
// tests/fake-ssh.sh).
#include <cstdio>
#include <string>

#include "sync.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static bool has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }

int main() {
    SyncPlan p;
    std::string why;
    check("read", sync_read("{\"host\": \"me@board\", \"path\": \"~/my proj/\", \"port\": 2222, \"exclude\": [\"build\", \"*.o\", \"/out\"], \"delete\": true, \"build\": \"make\"}", &p, &why) ? p.host + "|" + p.path + "|" + p.port + "|" + std::to_string(p.exclude.size()) + (p.remove ? "|delete" : "") + "|" + p.build : why,
          "me@board|~/my proj|2222|3|delete|make");
    SyncPlan q;
    check("needs a host and a path", sync_read("{\"host\": \"b\"}", &q, &why) ? "read" : why, "it needs \"host\" (as ssh takes it) and \"path\" (the folder there)");
    check("not an option", sync_read("{\"host\": \"-oProxyCommand=x\", \"path\": \"/p\"}", &q, &why) ? "read" : why, "\"host\" can't start with -");
    check("left out", std::string(sync_excluded(p, "build/a.o") ? "y" : "n") + (sync_excluded(p, "src/x.o") ? "y" : "n") + (sync_excluded(p, "out/r.txt") ? "y" : "n") + (sync_excluded(p, "src/out/r.txt") ? "y" : "n") + (sync_excluded(p, "src/main.c") ? "y" : "n"), "yyynn");
    const std::string all = sync_all_command(p, "/w/proj");
    check("the whole folder", has(all, "\"${BLIT_SSH:-ssh}\" -p '2222' 'me@board' 'mkdir -p ~/'\\''my proj'\\''' && rsync -az") && has(all, " --delete --exclude 'build' --exclude '*.o' --exclude '/out' -e \"${BLIT_SSH:-ssh} -p 2222\" '/w/proj/' 'me@board:~/my proj/'") ? "yes" : all, "yes");
    const std::string one = sync_file_command(p, "/w/proj", "src/main.c");
    check("one file, its folders", has(one, "rsync -azR -e \"${BLIT_SSH:-ssh} -p 2222\" '/w/proj/./src/main.c' 'me@board:~/my proj/'") ? "yes" : one, "yes");
    const std::string run = sync_remote_command(p, "/w/proj", "make", false);
    check("a command there, its paths here", has(run, "'me@board' 'cd ~/'\\''my proj'\\'' && make' 2>&1;") && has(run, "| sed 's|~/my proj/|/w/proj/|g'") && has(run, "exit $s") ? "yes" : run, "yes");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("sync: all passed\n");
    return failed ? 1 : 0;
}
