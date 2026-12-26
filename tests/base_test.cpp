// blit_base's helpers, linked alone (so that the library is seen to need
// no other of blit's): words for sh and read back (shell.hpp), trimming,
// splitting and paths (strutil.hpp), the home folder and programs on PATH
// (paths.hpp), addresses (uri.hpp), sizes and times in words (amount.hpp),
// UTF-8 written (utf8.hpp), CSV records (csv.hpp), JSON strings with control
// characters in them (json.hpp), starting programs (process.hpp), and work
// posted to the main thread (mainqueue.hpp).
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "amount.hpp"
#include "csv.hpp"
#include "json.hpp"
#include "mainqueue.hpp"
#include "paths.hpp"
#include "process.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "uri.hpp"
#include "utf8.hpp"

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

    check("command_words: what sh_join wrote", sh_join(command_words("cc  -o 'a b' 'it'\\''s' \"c \\\"d\\\"\" e\\ f ''")), "cc -o 'a b' 'it'\\''s' 'c \"d\"' 'e f' ''");
    check("command_words, spaces and quotes", joined(command_words("  a 'b c'  \"d e\"f\t'' ")), "<a><b c><d ef><>");
    check("command_words, backslashes", joined(command_words("my\\ app \"a\\nb \\\"q\\\" \\$x\" 'c\\d' \\")), "<my app><a\\nb \"q\" $x><c\\d><\\>");
    check("command_words, nothing expanded", joined(command_words("$HOME *.c \"open end")), "<$HOME><*.c><open end>");
    check("command_words, none", joined(command_words(" \t ")), "");
    check("command_words, then sh_join", sh_join(command_words("--n my\\ app *.c")), "--n 'my app' '*.c'");
    check("sh_run_folder, a program named from the project", sh_run_folder("build/app --n 3", "/p"), "/p");
    check("sh_run_folder, by its full path, quoted", sh_run_folder("\"/opt/my apps/app\" -v", "/p"), "/opt/my apps");
    check("sh_run_folder, variables before it", sh_run_folder("LD_LIBRARY_PATH=/opt/lib N=1 /opt/bin/app", "/p"), "/opt/bin");
    check("sh_run_folder, a path among the arguments", sh_run_folder("./app /etc/hosts", "/p"), "/p");
    check("sh_run_folder, nothing", sh_run_folder("", "/p"), "/p");
    // a command line read back
    check("command_words: quotes, blanks", joined(command_words(" cc  -DA='a b' \"-I/x y\"\t-o ''")), "<cc><-DA=a b><-I/x y><-o><>");
    check("command_words: a backslash", joined(command_words(R"(a\ b \"c\" 'd\e')")), R"(<a b><"c"><d\e>)");
    check("command_words: one in double quotes stays before a letter", joined(command_words(R"("-DP=\"a\\b\"" "C:\dir" "\$x")")), R"(<-DP="a\b"><C:\dir><$x>)");
    check("command_words: a line that goes on", joined(command_words("cc \\\n -c a\\\nb.c")), "<cc><-c><ab.c>");
    check("command_words: nothing expanded, no operators", joined(command_words("a;b $X >c #d")), "<a;b><$X><>c><#d>");
    check("command_words: a quote never closed", joined(command_words("a 'b c")), "<a><b c>");
    check("command_words, windows", joined(command_words(R"(C:\bin\cl.exe "C:\a b\x.c" -DS=\"it's\" /Fo.\)", true)), R"(<C:\bin\cl.exe><C:\a b\x.c><-DS="it's"></Fo.\>)");
    for (const std::string w : {"a b", "it's", "", R"(\)", "\"q\"", "a\nb", "$x`y`"})
        check("what sh_join wrote, read back", joined(command_words(sh_join(std::vector<std::string>{"x", w, "y"}))), "<x><" + w + "><y>");
    check("sh_words: what stands between commands", joined(sh_words("cd 'a b'&&make -j4|tee x>y 2>&1;(ls)")), "<cd><a b><&&><make><-j4><|><tee><x><>><y><2><>&><1><;><(><ls><)>");
    check("sh_words: $( ) is in its word", joined(sh_words("a -o$(B)/$(shell ls (c) d) \"$(echo \"x y\")z\" $(e")), "<a><-o$(B)/$(shell ls (c) d)><$(echo \"x y\")z><$><(><e>");
    check("sh_words: only the words", joined(sh_words("a && b; c", true)), "<a><b><c>");
    {
        const std::string line = "cd 'a b' && \"g++\" -c x.cpp > out\nls";
        std::string at, firsts;
        for (const ShWord& w : sh_line(line)) {
            at += "<" + line.substr(w.at, w.end - w.at) + ">";
            if (w.first) firsts += "<" + w.text + ">";
        }
        check("sh_line: where each is", at, "<cd><'a b'><&&><\"g++\"><-c><x.cpp><>><out><ls>");
        check("sh_line: each command's first", firsts, "<cd><g++><ls>");
    }

    // patterns
    check("wild_match", std::string() + (wild_match("*.cp?", "a.cpp") ? "y" : "n") + (wild_match("a*b*c", "a/x/bbc") ? "y" : "n") + (wild_match("a*b", "abc") ? "y" : "n") +
          (wild_match("", "") ? "y" : "n") + (wild_match("***", "") ? "y" : "n") + (wild_match("?", "") ? "y" : "n") + (wild_match("AB*", "abc") ? "y" : "n") + (wild_match("AB*", "abc", true) ? "y" : "n"), "yynyynny");
    check("wild_match: many stars are not slow", wild_match("*a*a*a*a*a*a*a*a*a*a*a*a*b", std::string(20000, 'a')) ? "y" : "n", "n");

    // the home folder
    {
        const char* was = std::getenv("HOME");
        const std::string kept = was ? was : "";
        ::setenv("HOME", "/home/ann/", 1);
        check("home_dir: no slash at its end", home_dir(), "/home/ann");
        check("tilde_path", tilde_path("/home/ann") + " " + tilde_path("/home/ann/x") + " " + tilde_path("/home/ann2/x") + " " + tilde_path("pc:/home/ann/x"), "~ ~/x /home/ann2/x pc:/home/ann/x");
        check("tilde_text", tilde_text("from /home/ann/a to '/home/ann/b', not /home/ann2/c or /mnt/home/ann/d"), "from ~/a to '~/b', not /home/ann2/c or /mnt/home/ann/d");
        check("from_tilde", from_tilde("~") + " " + from_tilde("~/x") + " " + from_tilde("~bob/x") + " " + from_tilde("a~/x"), "/home/ann /home/ann/x ~bob/x a~/x");
        const std::string root = "/home/ann/p", none;
        check("short_path", short_path("/home/ann/p/a/b", &root) + " " + short_path("/home/ann/pq/a", &root) + " " + short_path("/home/ann/p", &root) + " " + short_path("/etc/x", &none) + " " + short_path("/home/ann/p/a", nullptr), "a/b ~/pq/a ~/p /etc/x ~/p/a");
        ::setenv("HOME", "", 1);
        check("no home folder", tilde_path("/x") + " " + from_tilde("~/x") + " " + tilde_text("/x /y"), "/x ~/x /x /y");
        if (was) ::setenv("HOME", kept.c_str(), 1);
        else ::unsetenv("HOME");
    }

    // programs
    {
        const std::string dir = (std::filesystem::temp_directory_path() / ("blit-base-" + std::to_string(::getpid()))).string();
        for (const char* d : {"/a", "/b", "/b/dir"}) std::filesystem::create_directories(dir + d);
        for (const char* f : {"/a/tool", "/b/tool", "/b/other"}) {
            std::fclose(std::fopen((dir + f).c_str(), "w"));
            ::chmod((dir + f).c_str(), std::string_view(f) == "/a/tool" ? 0644 : 0755);
        }
        std::filesystem::create_directory_symlink(dir + "/b", dir + "/c");
        const std::string path = ":.:" + dir + "/a:" + dir + "/b:" + dir + "/c";
        check("program_on_path: one that cannot be run is passed over", program_on_path("tool", path), dir + "/b/tool");
        check("program_on_path: a folder is no program", program_on_path("dir", path), "");
        check("program_on_path: none", program_on_path("missing", path) + program_on_path("", path) + program_on_path("tool", ""), "");
        const std::filesystem::path before = std::filesystem::current_path();
        std::filesystem::current_path(dir + "/b");
        check("program_on_path: not the folder blit is in", program_on_path("other", ":.:" + dir + "/a"), "");
        std::filesystem::current_path(before);
        check("find_on_path: a folder's other name is not another copy", joined(find_on_path("tool", path)), "<" + dir + "/b/tool>");
        ::setenv("BLIT_PROGRAM_DIRS", "/x:/y", 1);
        check("path_with_installs: after it, each once", path_with_installs("/y:/z"), "/y:/z:/x");
        ::unsetenv("BLIT_PROGRAM_DIRS");
        check("sh_path_with_installs: has no single quote", sh_path_with_installs().contains('\'') ? "one" : "none", "none");
        // (As sh runs it: a folder that is there is put on once, one that is not is not.)
        std::filesystem::create_directories(dir + "/home/.cargo/bin");
        ProcessSpec spec;
        spec.argv = {"/bin/sh", "-c", "HOME='" + dir + "/home'; PATH=/usr/bin:/bin; " + sh_path_with_installs() + sh_path_with_installs() + "echo \"$PATH\""};
        std::string out;
        (void)process_run(spec, &out);
        const std::string want = dir + "/home/.cargo/bin\n";
        check("sh_path_with_installs: run", out.starts_with("/usr/bin:/bin:") && out.ends_with(":" + want) && out.find(want.substr(0, want.size() - 1)) == out.rfind(dir) && !out.contains("/go/bin") ? "right" : out, "right");
        spec.argv[2] = "BLIT_PROGRAM_DIRS='" + dir + "/a:" + dir + "/none:" + dir + "/b'; PATH=/usr/bin; " + sh_path_with_installs() + "echo \"$PATH\"";
        out.clear();
        (void)process_run(spec, &out);
        check("sh_path_with_installs: the tests' own folders", out, "/usr/bin:" + dir + "/a:" + dir + "/b\n");
        std::filesystem::remove_all(dir);
    }

    // addresses
    check("percent_encoded", percent_encoded("a b/c~%ü") + " " + percent_encoded("a b/ü", kUriPath) + " " + percent_encoded("a b/ü", kUriPath, true), "a%20b%2Fc~%25%C3%BC a%20b/%C3%BC a%20b/ü");
    check("percent_escaped", percent_escaped("a b(c)%\n", "()"), "a b%28c%29%25%0A");
    check("percent_decoded", percent_decoded("a%20b%2fc%C3%BC") + " " + percent_decoded("100% %zz %4") + " " + percent_decoded("a+b"), "a b/cü 100% %zz %4 a+b");
    check("file_uri", file_uri("/a b/#c?.txt"), "file:///a%20b/%23c%3F.txt");
    check("file_uri_path", file_uri_path("file:///a%20b/%23c") + " " + file_uri_path("file://localhost/x") + " [" + file_uri_path("http://a/b") + file_uri_path("file://pc") + "]", "/a b/#c /x []");
    {
        const auto at = [](std::string_view text) { return std::string(web_uri_at(text, std::min(text.find("http"), text.find("www.")))); };
        check("web_uri_at: the sentence around it", at("see https://a.b/c, and"), "https://a.b/c");
        check("web_uri_at: its own brackets", at("(see https://a.b/c_(d).)"), "https://a.b/c_(d)");
        check("web_uri_at: a bracket that is not its own", at("[x](https://a.b/c)."), "https://a.b/c");
        check("web_uri_at: in quotes", at("'https://a.b/c' x") + " " + at("\"https://a.b/it's\""), "https://a.b/c https://a.b/it's");
        check("web_uri_at: its name is not written out", at("www.a.b/c."), "www.a.b/c");
        check("web_uri_at: no address", at("https://") + at("http://. x") + std::string(web_uri_at("x", 5)), "");
        const std::string_view line = "a https://a.b/c, http://d/?u=http://e/f z";
        check("web_uri_over: the one there", std::string(web_uri_over(line, 5)) + " " + std::string(web_uri_over(line, line.find("e/f"))), "https://a.b/c http://d/?u=http://e/f");
        check("web_uri_over: beside them", std::string(web_uri_over(line, 0)) + std::string(web_uri_over(line, line.size() - 1)), "");
        check("uri_trimmed", std::string(uri_trimmed("(https://a.b/c).")) + " " + std::string(uri_trimmed("https://a.b/c_(d)")) + " " + std::string(uri_trimmed("https://a.b/c_(d)),")), "https://a.b/c https://a.b/c_(d) https://a.b/c_(d)");
        check("link_close", std::to_string(link_close("[a](b_(c) d) e)", 3)) + " " + (link_close("(a\n)", 0) == std::string_view::npos ? "none" : "one"), "11 none");
    }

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
    check("str_upper", str_upper("aBz-ä1"), "ABZ-ä1");
    check("str_lines", joined(str_owned(str_lines("a\n\nb\r\nc\n"))), "<a><><b><c>");
    check("str_lines, the last without an end", joined(str_owned(str_lines("a\nb\r"))), "<a><b>");
    check("str_lines, a \\r inside", joined(str_owned(str_lines("a\rb\r\r\n"))), "<a\rb\r>");
    check("str_lines, \\r kept", joined(str_owned(str_lines("a\r\nb\n", true))), "<a\r><b>");
    check("str_lines, empty", joined(str_owned(str_lines(""))), "");
    check("str_lines, one empty line", joined(str_owned(str_lines("\n"))), "<>");
    check("str_whole_lines", joined(str_owned(str_whole_lines("a\n\nb\r\nc"))), "<a\n><\n><b\r\n><c>");
    {
        const auto wrapped = [&](std::string_view line, size_t most = 99) {
            std::vector<std::string> out;
            const bool whole = str_wrap(line, most, [](std::string_view s) {
                size_t n = 0;  // (characters, a mark on one with it)
                for (size_t i = 0; i < s.size(); ++i) n += (static_cast<u8>(s[i]) & 0xC0) != 0x80 && !(static_cast<u8>(s[i]) == 0xCC);
                return n <= 10;
            }, &out);
            return joined(out) + (whole ? "" : "...");
        };
        check("str_wrap: at spaces", wrapped("one two three four"), "<one two><three four>");
        check("str_wrap: nothing", wrapped(""), "<>");
        check("str_wrap: a word too wide, from the line it starts on", wrapped("ab 0123456789abcdefghij yz"), "<ab 0123456><789abcdefg><hij yz>");
        check("str_wrap: a path, at its slashes", wrapped("/home/me/projects/a"), "</home/me/><projects/a>");
        check("str_wrap: a slash too near the start is no place", wrapped("/a/0123456789012"), "</a/0123456><789012>");
        check("str_wrap: no space at all, between characters", wrapped("日本語日本語日本語日本語"), "<日本語日本語日本語日><本語>");
        check("str_wrap: a mark stays on its letter", wrapped("012345678e\u0301xy"), "<012345678e\u0301><xy>");
        check("str_wrap: after a full line", wrapped("0123456789 0123456789012"), "<0123456789><0123456789><012>");
        check("str_wrap: cut short, and said", wrapped("one two three four five six", 2), "<one two><three four>...");
        check("str_wrap: a long one is not slow", std::to_string(wrapped(std::string(200000, 'x')).size() > 99), "1");
    }
    check("str_words", joined(str_owned(str_words("  a b\t\tc\r\n"))), "<a><b><c>");
    check("str_words, a set", joined(str_owned(str_words(",a b,,c", ","))), "<a b><c>");
    check("str_words, none", joined(str_owned(str_words(" \t"))), "");
    check("path_base", path_base("a/b/c.txt"), "c.txt");
    check("path_base, no slash", path_base("c.txt"), "c.txt");
    check("path_base, a folder", path_base("a/b/"), "");
    check("path_dir", path_dir("a/b/c"), "a/b");
    check("path_dir, root", path_dir("/c"), "/");
    check("path_dir, no slash", path_dir("c"), "");
    check("path_join", path_join("a/b", "c") + " " + path_join("/", "c") + " " + path_join("a/", "c/d"), "a/b/c /c a/c/d");
    check("path_below", std::string(path_below("/a/b/c", "/a")) + " " + std::string(path_below("/a/b", "/")) + " " + std::string(path_below("ssh://box/a", "ssh://box/")), "b/c a/b a");
    check("path_below, not in it", std::string(path_below("/ab/c", "/a")) + std::string(path_below("/a", "/a")) + std::string(path_below("/a", "")), "");
    check("path_within", std::to_string(path_within("/a/b", "/a")) + std::to_string(path_within("/a", "/")) + std::to_string(path_within("/a", "/a")) + std::to_string(path_within("/", "/")) + std::to_string(path_within("/ab", "/a")), "11000");
    check("hex_u64", hex_u64(255), "0xff");
    check("hex_u64, digits", hex_u64(0x1f, 8), "0x0000001f");

    // sizes: a KB is 1024 bytes everywhere, the unit that of the number shown
    check("size_text, bytes", size_text(0) + "|" + size_text(1) + "|" + size_text(1023), "0 B|1 B|1023 B");
    check("size_text, just so many", size_text(1024) + "|" + size_text(8192) + "|" + size_text(1536) + "|" + size_text(64 << 20), "1 KB|8 KB|1.5 KB|64 MB");
    check("size_text, about", size_text(4100) + "|" + size_text(123456) + "|" + size_text(1500000), "4.0 KB|120.6 KB|1.4 MB");
    check("size_text, never 1024 of a unit", size_text((1 << 20) - 1) + "|" + size_text((u64{1} << 30) - 1), "1.0 MB|1.0 GB");
    check("size_text, large", size_text(u64{3} << 40) + "|" + size_text(~u64{0}), "3 TB|16 EB");
    check("size_text, places", size_text(1500000, 2) + "|" + size_text(1500000, 0) + "|" + size_text(1536, 2), "1.43 MB|1 MB|1.5 KB");

    // times: three figures, the unit chosen after rounding
    check("time_text, ns", time_text(0) + "|" + time_text(0.5) + "|" + time_text(500) + "|" + time_text(999.4), "0 s|0.5 ns|500 ns|999 ns");
    check("time_text, \xC2\xB5s and ms", time_text(12345) + "|" + time_text(4.56e6) + "|" + time_text(250e6), "12.3 \xC2\xB5s|4.56 ms|250 ms");
    check("time_text, never 1000 of a unit", time_text(999.96) + "|" + time_text(999960) + "|" + time_text(999960000), "1.00 \xC2\xB5s|1.00 ms|1.00 s");
    check("time_text, s", time_text(1.234e9) + "|" + time_text(59.94e9) + "|" + time_text(59.96e9), "1.23 s|59.9 s|1 min");
    check("time_text, just so long", time_text(5e9) + "|" + time_text(1.5e6) + "|" + time_text((0.1 + 0.2) * 1e10), "5 s|1.5 ms|3 s");
    check("time_text, min", time_text(60e9) + "|" + time_text(125e9) + "|" + time_text(3599.4e9) + "|" + time_text(3599.9e9), "1 min|2 min 5 s|59 min 59 s|1 h");
    check("time_text, h and days", time_text(12000e9) + "|" + time_text(47 * 3600e9) + "|" + time_text(100 * 3600e9), "3 h 20 min|47 h|4 days 4 h");
    check("time_text, below nothing, and none", time_text(-1.5e6) + "|" + time_text(std::nan("")) + "|" + time_text(HUGE_VAL), "-1.5 ms|?|?");
    check("moment_text", moment_text(0) + "|" + moment_text(-12500) + "|" + moment_text(1234567) + "|" + moment_text(125345000000), "0 ns|-12.5 \xC2\xB5s|1.235 ms|125.345 s");
    check("moment_text, never 1000 of a unit", moment_text(999999999) + "|" + moment_text(1000), "1 s|1 \xC2\xB5s");
    check("ago_text", ago_text(-5) + "|" + ago_text(59) + "|" + ago_text(60) + "|" + ago_text(3599) + "|" + ago_text(3600) + "|" + ago_text(86400), "just now|just now|1 min ago|59 min ago|1 h ago|24 h ago");
    check("ago_text, days on", ago_text(2 * 86400) + "|" + ago_text(13 * 86400) + "|" + ago_text(14 * 86400) + "|" + ago_text(61 * 86400) + "|" + ago_text(800 * i64{86400}), "2 days ago|13 days ago|2 weeks ago|2 months ago|2 years ago");

    // bars
    check("bar_text", bar_text(0.5, 4) + "|" + bar_text(1, 2) + "|" + bar_text(0, 2) + "|" + bar_text(7, 2), "██  |██|  |██");
    check("bar_text, eighths", bar_text(0.3125, 2, ".") + "|" + bar_text(0.0625, 2, "") + "|" + bar_text(std::nan(""), 2), "▋.|▏|  ");
    check("bar_text, some and nearly all", bar_text(1e-9, 2) + "|" + bar_text(0.9999, 2), "▏ |█▉");
    check("left_block", std::string(left_block(0)) + left_block(4) + left_block(8), "▏▌█");
    check("level_block", std::string(level_block(0)) + level_block(1) + level_block(4) + level_block(8) + level_block(99), "▁▁▄██");

    // UTF-8
    check("utf8_of", utf8_of('a') + utf8_of(0xE9) + utf8_of(0x20AC) + utf8_of(0x1F600) + utf8_of(0x10FFFF), "aé€😀\xF4\x8F\xBF\xBF");
    check("utf8_of, a zero", utf8_of(0), std::string_view("", 1));
    check("utf8_of, no character", utf8_of(0xD83D) + utf8_of(0x110000), "\xEF\xBF\xBD\xEF\xBF\xBD");

    // CSV
    check("csv_fields", joined(csv_fields("a,\"b,c\",\"d\"\"e\",")), "<a><b,c><d\"e><>");
    check("csv_fields, CRLF", joined(csv_fields("x,y\r")), "<x><y>");
    check("csv_fields, \\r in quotes kept", joined(csv_fields("\"a\rb\"")), "<a\rb>");
    check("csv_fields, empty", joined(csv_fields("")), "<>");

    check("csv_field", csv_field("a b") + "|" + csv_field("a,b") + "|" + csv_field("say \"x\"") + "|" + csv_field(""), "a b|\"a,b\"|\"say \"\"x\"\"\"|");
    check("csv_field, line ends", csv_field("a\nb") + "|" + csv_field("a\rb"), "\"a\nb\"|\"a\rb\"");
    check("csv_field, read back", joined(csv_fields(csv_field("a\rb") + "," + csv_field("\"c\",d"))), "<a\rb><\"c\",d>");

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
        // (What it leaves running has its output open: not waited for, nor ended.)
        const i64 left = process_now_ms();
        code = process_run(sh("sleep 20 & echo $!; exit 4"), &out, 15000);
        const pid_t still = static_cast<pid_t>(std::atol(out.c_str()));
        check("process_run, a program left running", std::to_string(code) + (process_now_ms() - left < 10000 ? " at once" : " late") + (still > 1 && ::kill(still, SIGKILL) == 0 ? ", going on" : ", gone"), "4 at once, going on");
        check("process_run, time up", std::to_string(process_run(sh("sleep 5"), &out, 100)), std::to_string(kProcessKilled));
        std::stop_source stop;
        stop.request_stop();
        check("process_run, stopped", std::to_string(process_run(sh("sleep 5"), &out, 0, stop.get_token())), std::to_string(kProcessKilled));
        ProcessSpec none;
        none.argv = {"blit-no-such-program"};
        code = process_run(none, &out);
        check("process_run, no such program", std::to_string(code) + (errno == ENOENT ? " ENOENT" : " other"), std::to_string(kProcessFailed) + " ENOENT");
        // (A bare name: on the PATH the program is given, not on blit's own.)
        const std::string temp = std::filesystem::temp_directory_path().string();
        std::string dir = temp + "/blit-base-XXXXXX";
        if (!::mkdtemp(dir.data())) check("mkdtemp", "failed", "made");
        const std::string tool = dir + "/blit-only-there", fish = dir + "/fish";
        auto program = [](const std::string& at, const char* text) {
            if (FILE* f = std::fopen(at.c_str(), "wb")) {
                std::fputs(text, f);
                std::fclose(f);
            }
            ::chmod(at.c_str(), 0755);
        };
        program(tool, "#!/bin/sh\necho found\n");
        const std::vector<std::string> with = {"PATH=/nowhere:" + dir + ":/usr/bin:/bin"}, relative = {"PATH=" + dir.substr(temp.size() + 1)}, without = {"PATH=/usr/bin:/bin"};
        ProcessSpec named;
        named.argv = {"blit-only-there"};
        named.env = &with;
        code = process_run(named, &out);
        check("process_run, on the PATH given", std::to_string(code) + " " + out, "0 found\n");
        named.env = &relative;
        named.cwd = temp;
        code = process_run(named, &out);
        check("process_run, a folder of that PATH from the program's own", std::to_string(code) + " " + out, "0 found\n");
        named.env = &without;
        code = process_run(named, &out);
        check("process_run, not on the PATH given", std::to_string(code) + (errno == ENOENT ? " ENOENT" : " other"), std::to_string(kProcessFailed) + " ENOENT");

        // ---- sh's words in a login shell that may not take them (kLoginSh)
        // (a stand-in for fish: it reads its own files, then takes a command
        // of one line that starts a program, and nothing else of sh's)
        program(fish, "#!/bin/sh\n[ \"$1\" = -lc ] || { echo \"asked $1\"; exit 9; }\ncase \"$2\" in 'exec /bin/sh -c '*) ;; *) echo 'fish: unknown command'; exit 127 ;; esac\n"
                      "FROM_LOGIN=yes; export FROM_LOGIN\neval \"$2\"\n");
        const std::string script = "x='a  b'; for i in 1 2; do printf '%s|' \"$x$i\"; done\nif [ -z \"${BLIT_SH-}\" ]; then echo \"$FROM_LOGIN\"; fi; exit 3";
        auto login = [&](const std::string& shell, const std::string& words) {
            ProcessSpec l;
            l.argv = {"/bin/sh", "-c", std::string(kLoginSh), "sh", words};
            const std::vector<std::string> vars = {"PATH=/usr/bin:/bin", "HOME=" + dir, "FROM_LOGIN=no", "SHELL=" + shell};
            l.env = &vars;
            const int st = process_run(l, &out);
            return std::to_string(st) + " " + out;
        };
        check("a login shell that is not sh's kind", login(fish, script), "3 a  b1|a  b2|yes\n");
        check("one that is", login("/bin/sh", script), "3 a  b1|a  b2|no\n");
        check("an account with none", login("/usr/bin/false", script), "3 a  b1|a  b2|no\n");
        for (const char* real : {"/usr/bin/fish", "/opt/homebrew/bin/fish", "/usr/bin/tcsh", "/bin/tcsh"})
            if (::access(real, X_OK) == 0) check(real, login(real, script), "3 a  b1|a  b2|no\n");
        std::error_code gone;
        std::filesystem::remove_all(dir, gone);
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
