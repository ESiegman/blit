// The files blit reads from a project's .blit folder (src/editor/projectfiles.hpp):
// each listed as present, absent or broken, why and on which line; every
// template read back by the file's own reader without a fault; nothing of
// the project's Lua run to look at it; the folders' files; a project on
// another machine not offered what runs here alone.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stop_token>
#include <string>
#include <vector>

#include "projectfiles.hpp"
#include "scratch.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

void write(const std::string& path, const std::string& text) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::vector<ProjectFileRow> look(const std::string& root) {
    std::vector<ProjectFileRow> rows;
    std::string why;
    check("looked at", project_files(root, {}, &rows, &why) ? std::string() : "no: " + why, "");
    return rows;
}
std::string said(const std::vector<ProjectFileRow>& rows, const std::string& path) {
    for (const ProjectFileRow& r : rows)
        if (r.path == path) return r.state == FileIs::kAbsent ? "absent" : r.state == FileIs::kRead ? "present" : "broken, line " + std::to_string(r.line) + ": " + r.why;
    return "not listed";
}

void test_templates(const std::string& dir) {
    // (A project with none of them: each that can be made is listed, and absent.)
    const std::string root = dir + "/made";
    std::filesystem::create_directories(root);
    size_t makes = 0;
    for (const ProjectFileKind& k : project_file_kinds()) makes += k.first != nullptr;
    std::vector<ProjectFileRow> rows = look(root);
    check("one a file", std::to_string(rows.size()), std::to_string(makes));
    check("all absent", std::ranges::all_of(rows, [](const ProjectFileRow& r) { return r.state == FileIs::kAbsent; }));
    for (const ProjectFileKind& k : project_file_kinds())
        if (k.first) write(root + "/" + k.path, k.first());
    rows = look(root);
    for (const ProjectFileRow& r : rows) check(r.path + "'s template is read by its reader", said(rows, r.path), "present");
    check("and none is empty", std::ranges::all_of(project_file_kinds(), [](const ProjectFileKind& k) { return !k.first || !k.first().empty(); }));
}

void test_broken(const std::string& dir) {
    const std::string root = dir + "/broken", b = root + "/.blit/";
    const std::pair<const char*, const char*> bad[] = {
        {"run.json", "{\n  \"configurations\": [\n    { \"name\" \"app\" }\n  ]\n}\n"},
        {"tasks.json", "{ \"tasks\": [\n  { \"command\": }\n] }\n"},
        {"sim.json", "{\n  \"configs\": [\n    { \"name\": \"a\", \"simulator\": \"none\" }\n  ]\n}\n"},
        {"cosim.json", "{}\n"},
        {"hostlogic.json", "{ \"configs\": [ {} ] }\n"},
        {"init.lua", "local a = 1\nlocal = 2\n"},
        {"sync.toml", "to = \n"},
        {"defines.json", "[]\n"},
        {"accepted.txt", "# blit accepted findings, version 1\nnonsense\n"},
        {"layers.toml", "name = 1\n"},
        {"registers.json", "{ \"maps\": \n"},
        {"instructions.json", "{\n  \"instructions\": [ { } ]\n"},
        {"interrupts.json", "{ \n"},
        {"pipeline.txt", "clock tb.clk\nstages F tb.f_valid\n"},
        {"chip.json", "{ \"resets\": [ { } ] }\n"},
        {"power.json", "{ \n"},
        {"rails.csv", "a,b\n1,2\n"},
        {"serial.json", "{ \"decoders\": { \"t\": { \"fields\": [ { \"name\": \"x\", \"type\": \"u7\" } ] } } }\n"},
        {"packets.json", "{ \n"},
        {"pins.json", "{ \n"},
        {"pinouts.json", "{ \n"},
        {"clocks.json", "{ \n"},
        {"bus-timing.json", "{ \n"},
        {"simboard.json", "{ \n"},
        {"simcompare.json", "{ \n"},
        {"examples.json", "{ \n"},
        {"rule-waivers.txt", "nonsense\n"},
    };
    for (const auto& [name, text] : bad) write(b + name, text);
    std::filesystem::create_directories(b + "env");  // (a folder where a file is to be)
    const std::vector<ProjectFileRow> rows = look(root);
    for (const auto& [name, text] : bad) check(std::string(name) + " is broken", said(rows, std::string(".blit/") + name).starts_with("broken, "));
    check("not JSON, and where", said(rows, ".blit/interrupts.json").find("line ") != std::string::npos);
    check("Lua's line", said(rows, ".blit/init.lua").starts_with("broken, line 2: line 2: "));
    check("a pipeline's line", said(rows, ".blit/pipeline.txt"), "broken, line 2: line 2: a line is \"stage NAME VALID ID\" or \"clock PATH\"");
    check("a folder in a file's place", said(rows, ".blit/env"), "broken, line 0: a folder, not a file");
    check("an older file that is there", said(rows, ".blit/rule-waivers.txt").starts_with("broken"));
    check("one that is not", said(rows, ".blit/cdc-waivers.txt"), "not listed");
    check("the broken ones first", rows.front().state == FileIs::kBroken && rows.back().state == FileIs::kAbsent);
}

void test_some(const std::string& dir) {
    const std::string root = dir + "/some", b = root + "/.blit/";
    // (Were it run, it would leave a file.)
    write(b + "init.lua", "io.open('" + root + "/ran', 'w'):close()\nos.exit(3)\n");
    write(b + "env", "export A=1\n");
    write(b + "sim.json", "{\n  // the team's\n  \"configs\": [ { \"name\": \"a\", \"simulator\": \"icarus\" }, ],\n}\n");
    write(b + "translators/state.py", "print()\n");
    write(b + "instruments/mine.json", "{ not one\n");
    write(b + "notes.txt", "mine\n");
    write(root + "/layers.toml", "[[layer]]\nname = \"a\"\nfiles = [\"a/**\"]\n");
    const std::vector<ProjectFileRow> rows = look(root);
    check("Lua that is there", said(rows, ".blit/init.lua"), "present");
    check("and was not run", !std::filesystem::exists(root + "/ran"));
    check("shell lines", said(rows, ".blit/env"), "present");
    check("comments in a file of configurations", said(rows, ".blit/sim.json"), "present");
    check("a folder's file", said(rows, ".blit/translators/state.py"), "present");
    check("a folder's broken file", said(rows, ".blit/instruments/mine.json").starts_with("broken, "));
    check("one blit does not read", said(rows, ".blit/notes.txt"), "not listed");
    check("the project's own layers.toml is the one", said(rows, ".blit/layers.toml"), "not listed");
    check("one that is not there", said(rows, ".blit/run.json"), "absent");
}

void test_lines() {
    check("a line said", line_said("not JSON (at line 21, column 3)") == 21);
    check("at the start", line_said("line 4: no") == 4);
    check("another word", line_said("the pipeline 3 is") == 0);
    check("none", line_said("a line is") == 0);
}

}  // namespace

int main() {
    std::string dir = scratch_name("blit-projfiles-XXXXXX");
    if (!mkdtemp(dir.data())) return std::perror("mkdtemp"), 1;
    test_templates(dir);
    test_broken(dir);
    test_some(dir);
    test_lines();
    std::error_code gone;
    std::filesystem::remove_all(dir, gone);
    if (failed) std::fprintf(stderr, "%d failed\n", failed);
    else std::puts("projectfiles: ok");
    return failed ? 1 : 0;
}
