// The shell integration's files (shellint.hpp): built in byte for byte
// from src/editor/shell/ (shell_integration_file), and written by the command a
// terminal tab starts with (shell_integration_argv) as they are built in,
// into a folder named for what is in them, before it starts the shell.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "scratch.hpp"
#include "process.hpp"
#include "shellint.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, std::string_view got, std::string_view want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%.*s]\n    got      [%.*s]\n", what, static_cast<int>(want.size() > 200 ? 200 : want.size()), want.data(), static_cast<int>(got.size() > 200 ? 200 : got.size()), got.data());
    ++failed;
}

static std::string read(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

int main() {
    const std::string src = BLIT_SOURCE_DIR "/src/editor/shell/";
    const std::pair<const char*, const char*> files[] = {{"zsh/.zshenv", "zshenv.zsh"}, {"blit.bash", "bash.bash"}, {"fish/fish/vendor_conf.d/blit.fish", "blit.fish"}};
    for (const auto& [name, file] : files) {
        const std::string want = read(src + file);
        check(name, want.empty() ? "src/editor/shell missing" : shell_integration_file(name), want);
    }
    check("another name: nothing", shell_integration_file("blit.tcsh"), "");

    // The command run with a "shell" that only says where it is: the files
    // written under the folder given, then that shell started as a login one.
    std::string tmpl_name = scratch_name("blit-shellint-XXXXXX");
    char* const tmpl = tmpl_name.data();
    const char* dir = ::mkdtemp(tmpl);
    if (!dir) return std::printf("FAIL: no temporary folder\n"), 1;
    std::vector<std::string> argv = shell_integration_argv("export LANG=C.UTF-8\n", dir);
    check("started by /bin/sh -c", argv.size() == 3 ? argv[0] + " " + argv[1] : "argv of " + std::to_string(argv.size()), "/bin/sh -c");
    const std::string fake = std::string(dir) + "/fake-sh";
    {
        std::ofstream f(fake);
        f << "#!/bin/sh\necho \"started: $1 $LANG\"\n";
    }
    ::chmod(fake.c_str(), 0755);
    std::vector<std::string> env = {"SHELL=" + fake, "PATH=/usr/bin:/bin", "HOME=" + std::string(dir)};
    ProcessSpec spec;
    spec.argv = argv;
    spec.env = &env;
    std::string out;
    const int code = process_run(spec, &out);
    check("the shell started as a login shell, after the prelude", std::to_string(code) + " " + out, "0 started: -l C.UTF-8\n");
    // (The folder the files are in: the one with "ok" in it.)
    std::string made;
    ProcessSpec ls_spec;
    ls_spec.argv = {"/bin/sh", "-c", "cd \"$1\" && ls -d */ok", "sh", dir};
    if (std::string ls; process_run(ls_spec, &ls) == 0 && ls.size() > 4) made = std::string(dir) + "/" + ls.substr(0, ls.size() - 4);
    check("a folder named for the files, its 16 hex digits", made.empty() ? "none" : std::to_string(made.size() - std::string(dir).size() - 1) + " digits", "16 digits");
    for (const auto& [name, file] : files) check((std::string("written: ") + name).c_str(), made.empty() ? "" : read(made + "/" + name), shell_integration_file(name));
    ProcessSpec rm;
    rm.argv = {"rm", "-rf", dir};
    (void)process_run(rm, &out);

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all passed\n");
    return failed ? 1 : 0;
}
