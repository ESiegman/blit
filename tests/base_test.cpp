// blit_base's helpers, linked alone (so that the library is seen to need
// no other of blit's): words for sh (shell.hpp), trimming, splitting and
// paths (strutil.hpp), CSV records (csv.hpp), JSON strings with control
// characters in them (json.hpp), starting programs (process.hpp), and
// work posted to the main thread (mainqueue.hpp).
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#include <string>
#include <string_view>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "csv.hpp"
#include "json.hpp"
#include "mainqueue.hpp"
#include "process.hpp"
#include "shell.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, std::string_view got, std::string_view want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%.*s]\n    got      [%.*s]\n", what, static_cast<int>(want.size()), want.data(), static_cast<int>(got.size()), got.data());
    ++failed;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += "<" + s + ">";
    return out;
}

int main() {
    // sh
    check("sh_quote, plain", sh_quote("abc"), "'abc'");
    check("sh_quote, a quote", sh_quote("it's"), "'it'\\''s'");
    check("sh_quote, empty", sh_quote(""), "''");
    check("sh_quote_inside", sh_quote_inside("a'b"), "a'\\''b");
    check("sh_word, plain", sh_word("src/a-b_c.d:1"), "src/a-b_c.d:1");
    check("sh_word, a space", sh_word("a b"), "'a b'");
    check("sh_word, empty", sh_word(""), "''");
    check("sh_word, = not plain", sh_word("A=1"), "'A=1'");
    check("sh_word, = made plain", sh_word("A=1", "="), "A=1");
    check("sh_word, $", sh_word("$HOME"), "'$HOME'");
    check("sh_join", sh_join(std::vector<std::string>{"cc", "-o", "a b", "it's"}), "cc -o 'a b' 'it'\\''s'");
    check("sh_join, also plain", sh_join(std::vector<std::string>{"-DX=1", "+define"}, "=+"), "-DX=1 +define");

    check("sh_split, spaces and quotes", joined(sh_split("  a 'b c'  \"d e\"f\t'' ")), "<a><b c><d ef><>");
    check("sh_split, backslashes", joined(sh_split("my\\ app \"a\\nb \\\"q\\\" \\$x\" 'c\\d' \\")), "<my app><a\\nb \"q\" $x><c\\d><\\>");
    check("sh_split, nothing expanded", joined(sh_split("$HOME *.c \"open end")), "<$HOME><*.c><open end>");
    check("sh_split, none", joined(sh_split(" \t ")), "");
    check("sh_run_folder, a program named from the project", sh_run_folder("build/app --n 3", "/p"), "/p");
    check("sh_run_folder, by its full path, quoted", sh_run_folder("\"/opt/my apps/app\" -v", "/p"), "/opt/my apps");
    check("sh_run_folder, variables before it", sh_run_folder("LD_LIBRARY_PATH=/opt/lib N=1 /opt/bin/app", "/p"), "/opt/bin");
    check("sh_run_folder, a path among the arguments", sh_run_folder("./app /etc/hosts", "/p"), "/p");
    check("sh_run_folder, nothing", sh_run_folder("", "/p"), "/p");
    check("sh_split, then sh_join", sh_join(sh_split("--n my\\ app *.c")), "--n 'my app' '*.c'");

    // strings and paths
    check("str_trim", str_trim("  \tx y\r\n"), "x y");
    check("str_trim, a set", str_trim("\"x\" ", " \""), "x");
    check("str_trim, all space", str_trim(" \t "), "");
    check("str_trim_left", str_trim_left("  x  "), "x  ");
    check("str_trim_right", str_trim_right("  x \r"), "  x");
    check("str_trim, \\r of a CRLF line", str_trim("value\r", " \t\r"), "value");
    std::string parts;
    for (std::string_view p : str_split("a,,b,", ',')) parts += "<" + std::string(p) + ">";
    check("str_split", parts, "<a><><b><>");
    parts.clear();
    for (std::string_view p : str_split("", ',')) parts += "<" + std::string(p) + ">";
    check("str_split, empty", parts, "<>");
    check("str_lower", str_lower("AbC-Ä"), "abc-Ä");
    check("path_base", path_base("a/b/c.txt"), "c.txt");
    check("path_base, no slash", path_base("c.txt"), "c.txt");
    check("path_base, a folder", path_base("a/b/"), "");
    check("path_dir", path_dir("a/b/c"), "a/b");
    check("path_dir, root", path_dir("/c"), "/");
    check("path_dir, no slash", path_dir("c"), "");
    check("hex_u64", hex_u64(255), "0xff");
    check("hex_u64, digits", hex_u64(0x1f, 8), "0x0000001f");

    // CSV
    check("csv_fields", joined(csv_fields("a,\"b,c\",\"d\"\"e\",")), "<a><b,c><d\"e><>");
    check("csv_fields, CRLF", joined(csv_fields("x,y\r")), "<x><y>");
    check("csv_fields, \\r in quotes kept", joined(csv_fields("\"a\rb\"")), "<a\rb>");
    check("csv_fields, empty", joined(csv_fields("")), "<>");

    // JSON strings
    check("json::quoted", json::quoted("a\"b\\c"), "\"a\\\"b\\\\c\"");
    check("json::quoted, control characters", json::quoted("a\r\n\tb"), "\"a\\r\\n\\tb\"");
    {
        // (A string read where it stands in a line: its escapes undone, a pair
        // of surrogates as one character, and one cut short to the end.)
        size_t at = 3;
        const std::string line = "k: \"a\\\"b\\n\\u00e9\\ud83d\\ude00\" , x";
        const std::string got = json::unquote(line, &at);
        check("json::unquote", got + "|" + line.substr(at), "a\"b\n\xC3\xA9\xF0\x9F\x98\x80| , x");
        at = 0;
        const std::string cut = json::unquote("\"abc\\u12", &at);
        check("json::unquote, cut short", cut + "|" + std::to_string(at), "abc|8");
    }

    // Starting programs
    {
        auto sh = [](std::string script) {
            ProcessSpec s;
            s.argv = {"/bin/sh", "-c", std::move(script)};
            return s;
        };
        std::string out, err;
        int code = process_run(sh("echo hi; exit 3"), &out);
        check("process_run, output", std::to_string(code) + " " + out, "3 hi\n");
        ProcessSpec cat;
        cat.argv = {"cat"};
        cat.in = Stdio::kPipe;
        const std::string big(300000, 'x');  // (more than a pipe holds: written as it is read)
        code = process_run(cat, &out, 10000, {}, big);
        check("process_run, input", std::to_string(code) + " " + std::to_string(out.size()), "0 300000");
        ProcessSpec both = sh("echo out; echo err >&2");
        both.err = Stdio::kPipe;
        (void)process_run(both, &out, 10000, {}, {}, &err);
        check("process_run, stderr apart", out + err, "out\nerr\n");
        both.err = Stdio::kOut;
        (void)process_run(both, &out);
        check("process_run, stderr with stdout", out, "out\nerr\n");
        ProcessSpec in_tmp = sh("pwd; echo $BLIT_X");
        in_tmp.cwd = "/";
        const std::vector<std::string> env = {"BLIT_X=y", "PATH=/usr/bin:/bin"};
        in_tmp.env = &env;
        (void)process_run(in_tmp, &out);
        check("process_run, folder and environment", out, "/\ny\n");
        check("process_run, time up", std::to_string(process_run(sh("sleep 5"), &out, 100)), std::to_string(kProcessKilled));
        std::stop_source stop;
        stop.request_stop();
        check("process_run, stopped", std::to_string(process_run(sh("sleep 5"), &out, 0, stop.get_token())), std::to_string(kProcessKilled));
        ProcessSpec none;
        none.argv = {"blit-no-such-program"};
        code = process_run(none, &out);
        check("process_run, no such program", std::to_string(code) + (errno == ENOENT ? " ENOENT" : " other"), std::to_string(kProcessFailed) + " ENOENT");
        // (A signal blit ignores is not ignored by what it starts: `yes | head -1` ends.)
        std::signal(SIGPIPE, SIG_IGN);
        code = process_run(sh("yes | head -1"), &out, 5000);
        check("process_run, SIGPIPE as by default", std::to_string(code) + " " + out, "0 y\n");
        // (Nothing of blit's own goes with it: not a pipe_cloexec's ends,
        // which are close-on-exec, nor even what is open and is not.)
        int fds[2];
        if (!pipe_cloexec(fds)) check("pipe_cloexec", "failed", "made");
        check("pipe_cloexec, close-on-exec", (::fcntl(fds[0], F_GETFD) & FD_CLOEXEC) && (::fcntl(fds[1], F_GETFD) & FD_CLOEXEC) ? "yes" : "no", "yes");
        const int open_too = ::fcntl(fds[0], F_DUPFD, 100);  // (not close-on-exec)
        (void)process_run(sh("ls /proc/self/fd 2>/dev/null || ls /dev/fd"), &out);
        bool leaked = false;
        for (const std::string_view f : str_split(out, '\n')) leaked |= f == std::to_string(open_too);
        check("process_run, nothing else handed over", leaked ? "leaked" : "not", "not");
        ::close(fds[0]), ::close(fds[1]), ::close(open_too);
        Process p;
        ProcessSpec waits = sh("read x; exit $x");
        waits.in = Stdio::kPipe;
        waits.out = Stdio::kNull;
        if (!process_start(waits, &p)) check("process_start", "failed", "started");
        check("process_wait, not yet", std::to_string(process_wait(p.pid, 0)), std::to_string(kProcessRunning));
        (void)!::write(p.in, "7\n", 2);
        ::close(p.in);
        check("process_wait", std::to_string(process_wait(p.pid)), "7");
    }

    // ---- the main thread's queue
    {
        std::atomic<int> wakes = 0;
        std::string ran;
        auto q = std::make_unique<MainQueue>([&] { ++wakes; });
        const MainQueue::Handle h = q->handle();
        q->post([&] { ran += "a"; });
        std::thread([&] {
            for (int i = 0; i < 3; ++i) (void)h.post([&, i] { ran += std::to_string(i); });
        }).join();
        q->post([&] { ran += "b"; q->post([&] { ran += "c"; }); });
        check("run: what was posted, in order", std::to_string(q->run()) + " " + ran, "5 a012b");
        check("what a run posts: at the next", std::to_string(q->run()) + " " + ran, "1 a012bc");
        check("each post wakes the main thread", std::to_string(wakes.load()), "6");
        auto alive = std::make_shared<int>(0);
        std::weak_ptr<int> held = alive;
        q->post([alive = std::move(alive), &ran] { ran += "never"; });
        q.reset();
        check("gone: what was queued dropped, not run", ran + (held.expired() ? " freed" : " kept"), "a012bc freed");
        check("gone: a handle posts nothing", h.post([&] { ran += "late"; }) ? "posted" : "dropped", "dropped");
        check("gone: and wakes no one", std::to_string(wakes.load()), "7");
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("base: all passed\n");
    return failed ? 1 : 0;
}
