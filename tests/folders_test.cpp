// Folders asked about and watched: where a working tree's git folders are
// (fsio.hpp's git_dirs), a command's output told from what the login
// shell's own files print (fs_run), and the files watched by themselves
// let go of (DirWatch::only_files).
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "fsio.hpp"
#include "watch.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void write(const std::string& path, const std::string& text) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

static std::string dirs(const std::string& top) {
    std::string own, common;
    return git_dirs(top, &own, &common) ? own + " " + common : "none";
}

// The folders heard of within `ms` (until one is).
static std::string heard(DirWatch& w, int ms) {
    for (int waited = 0; waited <= ms; waited += 20) {
        std::string out;
        for (const std::string& d : w.take().dirs) out += (out.empty() ? "" : " ") + d;
        if (!out.empty()) return out;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return "nothing";
}

int main() {
    std::string at = (std::filesystem::temp_directory_path() / "blit-folders-XXXXXX").string();
    if (!::mkdtemp(at.data())) return std::puts("FAIL: no folder to test in"), 1;
    at = std::filesystem::canonical(at).string();

    write(at + "/repo/.git/HEAD", "ref: refs/heads/main\n");
    write(at + "/repo/.git/worktrees/side/commondir", "../..\n");
    write(at + "/side/.git", "gitdir: " + at + "/repo/.git/worktrees/side\n");
    write(at + "/repo/.git/modules/sub/HEAD", "x\n");
    write(at + "/repo/sub/.git", "gitdir: ../.git/modules/sub\n");
    write(at + "/odd/.git", "nothing of git's\n");
    write(at + "/plain/a", "");
    check("a repository's", dirs(at + "/repo"), at + "/repo/.git " + at + "/repo/.git");
    check("a linked worktree's: its own, and the repository's", dirs(at + "/side"), at + "/repo/.git/worktrees/side " + at + "/repo/.git/worktrees/side/../..");
    check("a submodule's", dirs(at + "/repo/sub"), at + "/repo/sub/../.git/modules/sub " + at + "/repo/sub/../.git/modules/sub");
    check("a file that is none", dirs(at + "/odd"), "none");
    check("a folder with none", dirs(at + "/plain"), "none");

    // A login shell whose files say something before the command does.
    write(at + "/loud", "#!/bin/sh\necho 'Welcome, uv 9.9 fans'\nshift\nexec /bin/sh -c \"$@\"\n");
    ::chmod((at + "/loud").c_str(), 0755);
    ::setenv("SHELL", (at + "/loud").c_str(), 1);
    std::string out;
    check("a command run", fs_run(at, "echo one; echo two", &out, 10'000) ? "ok" : "failed", "ok");
    check("its output alone", out, "one\ntwo\n");
    check("one that fails", fs_run(at, "echo said; exit 3", &out, 10'000) ? "ok" : "failed", "failed");
    check("what it said, still", out, "said\n");
    write(at + "/ends", "#!/bin/sh\necho 'This account is closed'\nexit 0\n");
    ::chmod((at + "/ends").c_str(), 0755);
    ::setenv("SHELL", (at + "/ends").c_str(), 1);
    (void)fs_run(at, "echo one", &out, 10'000);
    check("a shell that runs nothing: nothing said", out, "");

    // Files watched by themselves, with no top folder.
    write(at + "/in/a.log", "a\n");
    write(at + "/other/b.log", "b\n");
    const std::string a = at + "/in/a.log", b = at + "/other/b.log";
    for (const int poll : {DirWatch::kPollNever, DirWatch::kPollAlways}) {
        const std::string how = poll == DirWatch::kPollAlways ? " (looked at)" : "";
        DirWatch w;
        w.set_poll(poll, 200);
        w.only_files({a, b});
        std::this_thread::sleep_for(std::chrono::milliseconds(500));  // (a Mac's stream begun)
        (void)w.take();
        std::ofstream(a, std::ios::app) << "more\n" << std::flush;
        check(("a file written" + how).c_str(), heard(w, 10'000), at + "/in");
        w.only_files({b});
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        (void)w.take();
        std::ofstream(a, std::ios::app) << "more\n" << std::flush;
        check(("one no longer watched" + how).c_str(), heard(w, 1000), "nothing");
        std::ofstream(b, std::ios::app) << "more\n" << std::flush;
        check(("the other still is" + how).c_str(), heard(w, 10'000), at + "/other");
        w.only_files({a, b});
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        (void)w.take();
        std::ofstream(a, std::ios::app) << "more\n" << std::flush;
        check(("and watched again" + how).c_str(), heard(w, 10'000), at + "/in");
    }

    std::error_code ec;
    std::filesystem::remove_all(at, ec);
    if (!failed) std::puts("folders: ok");
    return failed ? 1 : 0;
}
