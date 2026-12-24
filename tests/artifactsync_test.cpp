// What a build on another machine sends back (artifactsync.hpp): the rules
// read, which files they name, the lines sh is given run here on a folder of
// this test's own (with each program that writes the sums), and what is to
// be copied, left and taken away. The copies themselves: tests/drive/sync.py.
#include "artifactsync.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <unistd.h>

#include "fsio.hpp"
#include "sha256.hpp"
#include "shell.hpp"

using namespace blit;
namespace fs = std::filesystem;

namespace {

int failed = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAILED %s\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
}
std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}
std::string wanted(const SyncRules& r, const std::vector<std::string>& files) {
    std::vector<std::string> out;
    for (const std::string& f : files)
        if (sync_wants(r, f)) out.push_back(f);
    return joined(out);
}
std::string problem(const char* text) { return sync_rules(text).problem; }
std::string planned(const SyncPlan& p) { return "copy " + joined(p.copy) + " | same " + joined(p.same) + " | remove " + joined(p.remove) + (p.why.empty() ? "" : " | " + p.why); }

void rules() {
    const SyncRules r = sync_rules("to = \"~/boards/blinky/\"\nflash = \"here\"\nafter = \"Build\"\n\n[[files]]\npath = [\"build/*.elf\", \"*.bit\"]\nexcept = \"build/test_*\"\n\n[[files]]\npath = \"out/\"\n");
    check("the rules", r.problem + "|" + r.to + "|" + (r.here ? "here" : "there") + "|" + joined(r.after) + "|" + std::to_string(r.files.size()), "|~/boards/blinky|here|Build|2");
    check("which files", wanted(r, {"build/fw.elf", "build/test_a.elf", "build/sub/fw.elf", "fpga/runs/top.bit", "top.bit", "out/a/b.map", "src/out.c", "build/fw.map"}),
          "build/fw.elf fpga/runs/top.bit top.bit out/a/b.map");
    const auto after = [](const SyncRules& s) { return std::string(sync_after(s, "Build", "") ? "Build " : "") + (sync_after(s, "Bitstream", "synthesis") ? "Bitstream " : "") + (sync_after(s, "Flash fw", "flash") ? "Flash" : ""); };
    check("after the task named", after(r), "Build ");
    check("after every one, but a flash", after(sync_rules("[[files]]\npath = \"*.bit\"\n")), "Build Bitstream ");
    check("only when asked", after(sync_rules("after = []\n[[files]]\npath = \"*.bit\"\n")), "");
    check("no rules, nothing", after(SyncRules{}), "");
    const SyncRules made = sync_rules(sync_template());
    check("a new file's", made.problem + (made.here ? "here" : "there") + " " + wanted(made, {"build/a.elf", "x/y.bit", "a.o"}), "there build/a.elf x/y.bit");

    check("not TOML", problem("to = \"~/a\"\nflash = = 1\n"), ".blit/sync.toml: line 2 is not TOML");
    check("a key it has not", problem("flsh = \"here\"\n"), ".blit/sync.toml: there is no \"flsh\" (to, flash, after, [[files]])");
    check("flash says where", problem("flash = \"yes\"\n"), ".blit/sync.toml: flash is \"here\" (the board is plugged into this machine) or \"there\"");
    check("to is a whole path", problem("to = \"boards\"\n"), ".blit/sync.toml: to is a folder on this machine, a whole path or one from ~/");
    check("a rule needs a path", problem("[[files]]\nexcept = \"a\"\n"), ".blit/sync.toml: a [[files]] needs a path");
    check("a rule's own keys", problem("[[files]]\npath = \"a\"\nfrom = \"b\"\n"), ".blit/sync.toml: a [[files]] has no \"from\" (path, except)");
    check("nothing outside the project", problem("[[files]]\npath = \"../other/*.elf\"\n"), ".blit/sync.toml: ../other/*.elf is outside the project");
}

void paths() {
    check("made plain", sync_path("./build//fw.elf"), "build/fw.elf");
    check("outside", sync_path("build/../../fw.elf") + sync_path("/etc/passwd") + sync_path("..") + sync_path("") + sync_path(".blit-fetched.json"), "");
    ::setenv("HOME", "/home/me", 1);
    ::setenv("BLIT_STATE_DIR", "/state", 1);
    SyncRules r;
    const std::string own = sync_folder("ssh://box/home/me/blinky", r);
    check("blit's own folder", std::to_string(own.starts_with("/state/projects/blinky-") && own.ends_with("/fetched")), "1");
    check("another machine's project of that name has another", std::to_string(own != sync_folder("ssh://lab/home/me/blinky", r)), "1");
    r.to = "~/boards/blinky";
    check("the one said", sync_folder("ssh://box/p", r), "/home/me/boards/blinky");
}

void commands(const std::string& dir) {
    const auto put = [&](const std::string& rel, const std::string& text) {
        std::string why;
        if (!fs_mkdirs(parent_of(dir + "/" + rel), &why) || !fs_write(dir + "/" + rel, text, &why)) check("a file written", why, "");
    };
    put("build/fw.elf", "elf");
    put("build/it's $(a) name.elf", "odd");
    put("build/.git/x.elf", "no");
    put("fpga/top.bit", "bit");
    put("node_modules/x.bit", "no");
    put(".pio/build/uno/firmware.elf", "pio");
    std::error_code ec;
    fs::create_symlink("fw.elf", dir + "/build/latest.elf", ec);
    fs::create_directory_symlink("../fpga", dir + "/build/folder.elf", ec);

    std::string out;
    std::vector<std::string> files;
    const auto listed = [&](const char* text) {
        const SyncRules r = sync_rules(text);
        files.clear();
        fs_run(dir, sync_list_command(r), &out);
        if (!sync_list_read(out, &files)) return std::string("not read");
        std::erase_if(files, [&](const std::string& f) { return !sync_wants(r, f); });
        std::string all;
        for (const std::string& f : files) all += (all.empty() ? "" : ", ") + f;
        return all;
    };
    check("bitstreams of any folder", listed("[[files]]\npath = \"*.bit\"\n"), "fpga/top.bit");
    check("a hidden folder named", listed("[[files]]\npath = [\".pio/build/*/firmware.elf\", \"none/*.elf\"]\n"), ".pio/build/uno/firmware.elf");
    check("only the folder named is walked", std::to_string(sync_list_command(sync_rules("[[files]]\npath = [\"build/a/*.elf\", \"build/*.elf\"]\n")).find("build/a") == std::string::npos), "1");
    check("programs", listed("[[files]]\npath = \"build/*.elf\"\n"), "build/folder.elf, build/fw.elf, build/it's $(a) name.elf, build/latest.elf");
    check("cut short", std::to_string(sync_list_read("motd\nblit-sync: begin\n./build/fw.elf\n", &files)), "0");
    const bool whole = sync_list_read("./motd\nblit-sync: begin\n./build/fw.elf\n./../x\nblit-sync: end\n", &files);
    check("what a login file prints is not a file", std::to_string(whole) + " " + joined(files), "1 build/fw.elf");

    // Each program that writes the sums, alone on the PATH.
    const std::vector<std::string> ask = {"build/fw.elf", "build/it's $(a) name.elf", "build/latest.elf", "build/folder.elf", "build/gone.elf"};
    int tried = 0;
    for (const std::string tool : {"sha256sum", "shasum", "openssl", "none"}) {
        const std::string bin = dir + "-bin-" + tool;
        fs::create_directories(bin, ec);
        for (const std::string& p : {std::string("sh"), std::string("perl"), tool}) {
            std::string at;
            if (!fs_run(dir, "command -v " + p, &at) || !at.starts_with('/')) continue;
            // (A script, not a link: a Mac's shasum and perl find their version by the name they were started by.)
            std::string why;
            if (!fs_write(bin + "/" + p, "#!/bin/sh\nexec " + sh_quote(at.substr(0, at.find('\n'))) + " \"$@\"\n", &why)) check("a program's script written", why, "");
            fs::permissions(bin + "/" + p, fs::perms::owner_all, ec);
        }
        if (tool != "none" && !fs::exists(bin + "/" + tool)) continue;
        ++tried;
        std::map<std::string, std::string> sums;
        bool none = false;
        fs_run(dir, "PATH=" + sh_quote(bin) + " " + sync_sums_command(ask), &out);
        const bool read = sync_sums_read(out, &sums, &none);
        std::string got = std::string(read ? "" : "not read ") + (none ? "none " : "") + std::to_string(sums.size());
        if (sums["build/fw.elf"] == sha256_hex("elf") && sums["build/latest.elf"] == sha256_hex("elf") && sums["build/it's $(a) name.elf"] == sha256_hex("odd")) got += " right";
        check(tool.c_str(), got, tool == "none" ? "none 0" : "3 right");
        fs::remove_all(bin, ec);
    }
    check("two of them at least were there", std::to_string(tried >= 3), "1");
}

void plans() {
    SyncHad had;
    had.from = "ssh://box/p";
    had.files = {{"a.elf", {"1", false}}, {"b.bit", {"2", true}}, {"old.elf", {"3", false}}, {"mine.elf", {"4", false}}, {"gone.elf", {"5", false}}};
    check("changed, the same, no longer made; one changed here left alone",
          planned(sync_plan({{"a.elf", "9"}, {"b.bit", "2"}, {"new.bit", "7"}}, had, {{"a.elf", "1"}, {"b.bit", "2"}, {"old.elf", "3"}, {"mine.elf", "8"}})),
          "copy a.elf new.bit | same b.bit | remove old.elf");
    check("one edited here since is fetched again", planned(sync_plan({{"a.elf", "1"}}, had, {{"a.elf", "8"}})), "copy a.elf | same  | remove ");
    check("someone else's file is not written over", planned(sync_plan({{"new.bit", "7"}}, had, {{"new.bit", "8"}})), "copy  | same  | remove  | new.bit is there already, and is not one blit fetched");
    check("one that is the same is taken as fetched", planned(sync_plan({{"new.bit", "7"}}, had, {{"new.bit", "7"}})), "copy  | same new.bit | remove ");

    SyncHad again;
    const bool read = sync_had_read(sync_had_text(had), &again);
    check("what was fetched, written and read", std::to_string(read) + " " + again.from + " " + sync_had_text(again), "1 ssh://box/p " + sync_had_text(had));
    check("one cut short", std::to_string(sync_had_read("{\"from\": \"ssh", &again)), "0");

    SyncDone d;
    check("nothing named", sync_said(d, "box"), "No file on box is one that .blit/sync.toml names");
    d.same = 1;
    check("nothing changed", sync_said(d, "box"), "Nothing to fetch from box: 1 file unchanged");
    d.copied = {"a", "b"}, d.removed = {"c"};
    check("two", sync_said(d, "box"), "Fetched 2 files from box: a and b (1 unchanged); no longer made there, taken away here: c");
    d.copied = {"a", "b", "c", "d", "e"}, d.removed.clear(), d.same = 0;
    check("many", sync_said(d, "box"), "Fetched 5 files from box: a, b, c and 2 more");
    d.why = "there is no a on box";
    check("not", sync_said(d, "box"), "Not fetched: there is no a on box");
}

}  // namespace

int main() {
    ::setenv("SHELL", "/bin/sh", 1);  // (fs_run's: a CI runner's account may have /usr/bin/false)
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-sync-XXXXXX";
    if (!::mkdtemp(dir.data())) return std::perror("mkdtemp"), 1;
    commands(dir);
    std::error_code ec;
    fs::remove_all(dir, ec);
    rules();
    paths();
    plans();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::puts("artifact sync: ok");
    return 0;
}
