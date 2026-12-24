// A Windows machine worked on from here (windowshost.hpp): its paths, the
// lines its programs print and the problems read from them, what wsl.exe
// lists, and the command that starts blit's agent there.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "base64.hpp"
#include "buildscan.hpp"
#include "hops.hpp"
#include "remote.hpp"
#include "windowshost.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string utf16(const std::string& s) {
    std::string out;
    for (const char c : s) out += c, out += '\0';
    return out;
}

static std::string distros(const std::string& said) {
    std::string out;
    for (const WslDistro& d : wsl_list_parse(said)) out += (d.usual ? "*" : "") + d.name + "/" + d.state + "/" + std::to_string(d.version) + " ";
    return out;
}

static std::string line(const std::string& l, size_t at) {
    const std::string out = windows_line(l, &at);
    return out + " @" + (at < out.size() ? std::string(1, out[at]) : std::string("end"));
}

static std::string problems(const std::string& dir, const std::string& output) {
    BuildScan scan(dir);
    scan.feed(output);
    scan.finish();
    std::string out;
    for (const BuildProblem& p : scan.found())
        out += (p.severity == 1 ? "E " : "W ") + p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + " " + p.code + " " + p.message + "\n";
    return out;
}

int main() {
    // ---- which are Windows machines
    for (const char* s : {"Windows x86_64", "MINGW64_NT-10.0-22631 x86_64", "MSYS_NT-10.0-26100 x86_64", "CYGWIN_NT-10.0 x86_64"}) check(s, windows_system(s) ? "yes" : "no", "yes");
    for (const char* s : {"Linux x86_64", "Darwin arm64", ""}) check(s, windows_system(s) ? "yes" : "no", "no");
    const char* const tmp = std::getenv("TMPDIR");
    ::setenv("BLIT_STATE_DIR", (std::string(tmp ? tmp : "/tmp") + "/state").c_str(), 1);
    check("not known yet", windows_host("box") ? "yes" : "no", "no");
    windows_host_note("box", true);
    windows_host_note("me@lab:2222", true);
    windows_host_note("other", false);
    check("known from then on", std::string(windows_host("box") ? "yes" : "no") + (windows_hosts().size() == 2 ? " two" : " not two"), "yes two");
    windows_host_note("box", false);
    check("and no more", windows_host("box") ? "yes" : "no", "no");
    check("one not connected to, known from before", remote_system("ssh://me@lab:2222/C:/x"), "Windows x86_64");
    check("one not known", remote_system("ssh://other/x"), "");
    check("this one", remote_system("/x"), "");

    // ---- paths
    check("a path of Windows's", windows_path("C:\\Users\\me\\a b.cpp"), "/C:/Users/me/a b.cpp");
    check("with slashes", windows_path("d:/x"), "/D:/x");
    check("a drive", windows_path("C:"), "/C:");
    check("as a server may say it", windows_path("/c:/x/y"), "/C:/x/y");
    check("a share", windows_path("\\\\nas\\src\\a"), "//nas/src/a");
    for (const char* p : {"/home/me", "a\\b", "x:y", "/C:x", ""}) check("no path of Windows's", windows_path(p), p);
    check("and back", windows_native("/C:/Users/me/a b.cpp") + " " + windows_native("/C:") + " " + windows_native("/home"), "C:\\Users\\me\\a b.cpp C:\\ /home");
    check("on its host", remote_path("box", "C:\\src\\a.cpp"), "ssh://box/C:/src/a.cpp");
    check("a drive in WSL", wsl_mounted("/C:/Users/me") + " " + wsl_mounted("/D:") + " [" + wsl_mounted("/home/me") + "]", "/mnt/c/Users/me /mnt/d []");
    check("a Windows folder", std::string(windows_folder("/C:/x") ? "1" : "0") + (windows_folder("/C:") ? "1" : "0") + (windows_folder("/C:x") ? "1" : "0") + (windows_folder("/home") ? "1" : "0"), "1100");

    // ---- lines
    check("MSVC's, and a place after it", line("C:\\src\\a.cpp(12): error C2065: 'x'", 5), "/C:/src/a.cpp(12): error C2065: 'x' @c");
    check("a place before one", line("see C:\\a.h", 1), "see /C:/a.h @e");
    check("spaces and (x86)", line("C:\\Program Files (x86)\\VC\\inc\\vector(300,5): warning C4244", 0), "/C:/Program Files (x86)/VC/inc/vector(300,5): warning C4244 @C");
    check("two, one in brackets", line("C:/a/b.cpp(5): note [C:\\a\\b.vcxproj]", 0), "/C:/a/b.cpp(5): note [/C:/a/b.vcxproj] @C");
    check("one after the other", line("C:\\a C:\\b\\c", 8), "/C:/a /C:/b/c @b");
    check("as blit gave it", line("cd '/C:/src/x'", 8), "cd '/C:/src/x' @s");
    check("no paths", line("a:\\ is not b:c, http://x/C:/y, abC:\\d", 0), "/A:/ is not b:c, http://x/C:/y, abC:\\d @A");

    // ---- problems
    check("cl's", problems("ssh://box/C:/src/app", "main.cpp\r\nC:\\src\\app\\main.cpp(5): error C2065: 'missing': undeclared identifier\r\nlib\\b.cpp(7,3): warning C4996: 'old': deprecated\r\n"),
          "E ssh://box/C:/src/app/main.cpp:5:0 C2065 'missing': undeclared identifier\nW ssh://box/C:/src/app/lib/b.cpp:7:3 C4996 'old': deprecated\n");
    check("MSBuild's", problems("ssh://box/C:/src/app", "C:\\src\\app\\main.cpp(5,13): error C2065: 'missing': undeclared identifier [C:\\src\\app\\build\\hi.vcxproj]\r\n"),
          "E ssh://box/C:/src/app/main.cpp:5:13 C2065 'missing': undeclared identifier\n");
    check("its linker's", problems("ssh://box/C:/src/app",
          "main.obj : error LNK2019: unresolved external symbol \"int __cdecl f(void)\" [C:\\src\\app\\build\\hi.vcxproj]\r\nC:\\src\\app\\build\\hi.exe : fatal error LNK1120: 1 unresolved externals\r\n"
          "LINK : fatal error LNK1104: cannot open file 'x.lib'\r\ncl : Command line error D8021 : invalid numeric argument '/Wx'\r\n"),
          "E ssh://box/C:/src/app/link:1:0 LNK2019 unresolved external symbol \"int __cdecl f(void)\" (main.obj)\nE ssh://box/C:/src/app/link:1:0 LNK1120 1 unresolved externals (hi.exe)\n"
          "E ssh://box/C:/src/app/link:1:0 LNK1104 cannot open file 'x.lib'\nE ssh://box/C:/src/app/cl:1:0 D8021 invalid numeric argument '/Wx'\n");
    check("GCC's there", problems("ssh://box/C:/src/app", "C:/src/app/a.cpp:3:5: error: no\n"), "E ssh://box/C:/src/app/a.cpp:3:5  no\n");
    check("CMake's", problems("ssh://box/C:/src/app", "CMake Error at C:/src/app/x.cmake:3 (message):\n  no\n\n"), "E ssh://box/C:/src/app/x.cmake:3:0  no\n");
    check("on another system a backslash is a letter", problems("ssh://box/src", "a\\b.cpp:3:5: error: no\n"), "E ssh://box/src/a\\b.cpp:3:5  no\n");

    // ---- wsl.exe
    const std::string list = "  NAME            STATE           VERSION\r\n* Ubuntu-24.04    Running         2\r\n  Debian          Stopped         1\r\n  docker-desktop  Running         2\r\n";
    check("its list", distros(list), "*Ubuntu-24.04/Running/2 Debian/Stopped/1 ");
    check("as it writes it", distros(utf16(list)), "*Ubuntu-24.04/Running/2 Debian/Stopped/1 ");
    check("in another language", distros("  NAME      STATUS             VERSION\r\n* Ubuntu    Wird ausgef\xC3\xBChrt    2\r\n"), "*Ubuntu/Wird ausgef\xC3\xBChrt/2 ");
    check("none", distros(utf16("Windows Subsystem for Linux has no installed distributions.\r\n")), "");
    check("its text", windows_text(utf16("abc")) + windows_text("d\xC3\xBC") + windows_text(std::string("\xFF\xFE\xFC\0", 4)), "abcd\xC3\xBC\xC3\xBC");

    check("PowerShell's asides", std::string(powershell_aside("#< CLIXML\r") ? "y" : "n") + (powershell_aside("<Objs Version=\"1.1.0.1\" xmlns=") ? "y" : "n") + (powershell_aside("blit: Access is denied.") ? "y" : "n"), "yyn");

    // ---- the bootstrap
    const std::string command = windows_bootstrap("");
    const size_t at = command.rfind(' ');
    check("the command", command.substr(0, at), "powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -InputFormat None -OutputFormat Text -EncodedCommand");
    std::string script = windows_text(from_base64(command.substr(at + 1)));
    check("its folder", script.contains("$d=$env:LOCALAPPDATA+'\\blit';") ? "there" : script, "there");
    script = windows_text(from_base64(windows_bootstrap("~/it's here").substr(at + 1)));
    check("a folder of the host's settings", script.contains("$d=$HOME+'\\it''s here';") ? "there" : script, "there");
    script = windows_text(from_base64(windows_bootstrap("D:/tools").substr(at + 1)));
    check("a whole one", script.contains("$d='D:\\tools';") ? "there" : script, "there");
    // (cmd.exe takes no line longer than 8191 characters.)
    check("short enough for cmd.exe", command.size() < 7800 ? "yes" : std::to_string(command.size()), "yes");

    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
