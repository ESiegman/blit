// A project's named configurations (src/core/namedconfigs.hpp), on .blit/sim.json:
// the one in use (the user's choice, the file's default, the first), chosen
// with the file left byte for byte as it was and kept in the project's
// state; a configuration put in, changed and taken out with the file's
// comments and unknown keys kept; a file that is broken, or a folder, never
// written over; the state of an older blit given the table.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "blitstate.hpp"
#include "fsio.hpp"
#include "namedconfigs.hpp"
#include "scratch.hpp"
#include "statedb.hpp"
#include "svconfig.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

std::string read(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
void write(const std::string& path, const std::string& text) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
std::string state(FileIs s) { return s == FileIs::kAbsent ? "absent" : s == FileIs::kBroken ? "broken" : "read"; }

// A file as somebody writes one: comments, a key of their own, an older name for a list, a last comma.
const std::string kTheirs = R"({
  // What the team runs unless told otherwise.
  "active": "quick",
  "owner": "the verification group",
  "configs": [
    { "name": "quick", "simulator": "icarus", "filelists": ["rtl.f"], "top": "tb" }, // on every push
    {
      "name": "full",
      "simulator": "questa",
      "filelist": "rtl.f",  /* the old word for it */
      "top": "tb",
      "note": "needs a licence",
    },
  ]
}
)";

void test_choice(const std::string& dir) {
    const std::string root = dir + "/choice", file = root + "/.blit/sim.json";
    NamedConfigs<SimConfigs> c = named_load(kSimConfigs, root);
    check("none", state(c.state) + ", " + c.why, "absent, no .blit/sim.json");
    write(file, kTheirs);
    c = named_load(kSimConfigs, root);
    check("read, comments and all", state(c.state) + ", " + c.why, "read, ");
    check("the file's default", c.all.active + "/" + c.by_default + "/" + c.chosen, "quick/quick/");
    const auto stamp = std::filesystem::last_write_time(file);

    std::string why;
    const u64 before = chosen_changes();
    check("chosen", named_edit(kSimConfigs, root, [](SimConfigs& all) { all.active = "full"; }, &why));
    check("nothing to say", why, "");
    check("the file is as it was", read(file), kTheirs);
    check("not written at all", std::filesystem::last_write_time(file) == stamp);
    check("a change is told", chosen_changes() != before);
    c = named_load(kSimConfigs, root);
    check("the choice before the default", c.all.active + "/" + c.by_default + "/" + c.chosen, "full/quick/full");
    check("found as the one in use", sim_config_find(c.all)->name, "full");
    const std::shared_ptr<StateDb> db = project_state_db(root);
    check("kept in the project's state", db && db->one("SELECT file || ' ' || name FROM chosen").value_or(StateValue("(none)")).text() == ".blit/sim.json full");

    // (Somebody takes it out of the file: the default, and it is said; back again, it is the one.)
    std::string less = kTheirs;
    less.replace(less.find("\"full\""), 6, "\"slow\"");
    write(file, less);
    c = named_load(kSimConfigs, root);
    check("one that is gone", c.all.active + "/" + c.chosen + (c.gone ? " gone" : ""), "quick/full gone");
    write(file, kTheirs);
    check("and is back", named_load(kSimConfigs, root).all.active, "full");
    check("no longer chosen", choose_config(root, kSimConfigs.file.path, "", &why));
    check("the default again", named_load(kSimConfigs, root).all.active, "quick");

    std::string none = kTheirs;
    none.replace(none.find("\"quick\""), 7, "\"nobody\"");
    write(file, none);
    c = named_load(kSimConfigs, root);
    check("a default there is none of: the first", c.all.active + "/" + c.by_default, "quick/quick");
}

void test_changes(const std::string& dir) {
    const std::string root = dir + "/changes", file = root + "/.blit/sim.json";
    std::string why;
    write(file, kTheirs);
    SimConfig mine;
    mine.name = "mine", mine.tool = "verilator", mine.top = "tb", mine.filelists = {"rtl.f"}, mine.options = {"--timing"};
    check("one put in", named_edit(kSimConfigs, root, [&](SimConfigs& all) { all.active = named_put(all, mine); }, &why));
    std::string want = kTheirs;
    want.insert(want.find("\n  ]\n"), "\n    { \"name\": \"mine\", \"simulator\": \"verilator\", \"top\": \"tb\",\n      \"filelists\": [\"rtl.f\"],\n      \"options\": [\"--timing\"] }");
    check("the rest as it was, the default too", read(file), want);
    check("and it is chosen", named_load(kSimConfigs, root).all.active, "mine");

    check("one changed", named_edit(kSimConfigs, root, [](SimConfigs& all) { all.configs[0].top = "tb2", all.submit = "srun"; }, &why));
    want.replace(want.find("\"top\": \"tb\" }, // on"), 11, "\"top\": \"tb2\"");
    want.replace(want.find("\n  ]\n}"), 6, "\n  ],\n  \"submit\": \"srun\"\n}");
    check("where it differs", read(file), want);

    // (A list under its older name: the change cannot be told apart from it, so this one is written anew.)
    check("under another name", named_edit(kSimConfigs, root, [](SimConfigs& all) { all.configs[1].filelists = {"all.f"}; }, &why));
    NamedConfigs<SimConfigs> c = named_load(kSimConfigs, root);
    check("read back", c.all.configs[1].filelists.size() == 1 && c.all.configs[1].filelists[0] == "all.f");
    check("the others' comments stay", read(file).find("// on every push") != std::string::npos && read(file).find("// What the team runs") != std::string::npos);

    check("one taken out", named_edit(kSimConfigs, root, [](SimConfigs& all) { std::erase_if(all.configs, [](const SimConfig& x) { return x.name == "full"; }); }, &why));
    c = named_load(kSimConfigs, root);
    check("two left", c.all.configs.size() == 2 && c.all.configs[1].name == "mine");
    const std::string now = read(file);
    check("nothing changed", named_edit(kSimConfigs, root, [](SimConfigs&) {}, &why));
    check("nothing written", read(file), now);
    check("a free name", named_free(c.all, "mine") + " " + named_free(c.all, "new"), "mine-2 new");
}

void test_new_and_broken(const std::string& dir) {
    const std::string root = dir + "/new", file = root + "/.blit/sim.json";
    std::string why;
    SimConfig one;
    one.name = "one", one.tool = "icarus";
    check("made", named_edit(kSimConfigs, root, [&](SimConfigs& all) { all.active = named_put(all, one); }, &why));
    SimConfigs all;
    all.configs = {one}, all.active = "one";
    check("a new file has its default", read(file), sim_configs_text(all));

    const std::string bad = "{ \"configs\": [ { \"name\": \"one\" \"simulator\": \"icarus\" } ] }\n";
    write(file, bad);
    const NamedConfigs<SimConfigs> c = named_load(kSimConfigs, root);
    check("broken", state(c.state) + ", " + c.why, "broken, .blit/sim.json: not JSON (at line 1, column 32)");
    check("not changed", !named_edit(kSimConfigs, root, [&](SimConfigs& x) { x.active = named_put(x, one); }, &why));
    check("why not", why, c.why);
    check("left as it was", read(file), bad);

    const std::string folder = dir + "/folder";
    std::filesystem::create_directories(folder + "/.blit/sim.json");
    check("a folder", state(named_load(kSimConfigs, folder).state), "broken");
    check("no change to it", !named_edit(kSimConfigs, folder, [&](SimConfigs& x) { x.active = named_put(x, one); }, &why));

    // (Nowhere to keep a choice: it holds until blit ends, and that is said.)
    const std::string held = dir + "/held";
    write(held + "/.blit/sim.json", kTheirs);
    const std::string db = project_state(held, "state.db");
    std::filesystem::create_directories(db + "/in/the/way");
    check("chosen all the same", named_edit(kSimConfigs, held, [](SimConfigs& x) { x.active = "full"; }, &why));
    if (!project_state_db(held)) check("it is said", why.starts_with("chosen until blit ends, as it could not be kept: "));
    check("and in use", named_load(kSimConfigs, held).all.active, "full");
}

// A project's state from before there were choices: given their table, what it held kept.
void test_older_state(const std::string& dir) {
    const std::string root = dir + "/older", file = project_state(root, "state.db");
    std::filesystem::create_directories(root);
    std::filesystem::create_directories(std::filesystem::path(file).parent_path());
    StateSchema older = project_state_schema({});
    older.migrations.resize(5);
    older.caps.clear();
    std::string why;
    {
        const std::shared_ptr<StateDb> db = StateDb::open(file, older, &why);
        check("the older one", db && db->exec("INSERT INTO runs(line) VALUES ('{}')", {}, &why));
        check("without them", db && !db->one("SELECT count(*) FROM chosen"));
    }
    check("a choice kept", choose_config(root, ".blit/sim.json", "b", &why));
    check("read", chosen_config(root, ".blit/sim.json"), "b");
    const std::shared_ptr<StateDb> db = project_state_db(root);
    check("the runs are there still", db && db->one("SELECT count(*) FROM runs").value_or(StateValue(0)).integer() == 1);
}

}  // namespace

int main() {
    std::string dir = scratch_name("blit-named-XXXXXX");
    if (!mkdtemp(dir.data())) return std::perror("mkdtemp"), 1;
    test_choice(dir);
    test_changes(dir);
    test_new_and_broken(dir);
    test_older_state(dir);
    std::error_code gone;
    std::filesystem::remove_all(dir, gone);
    if (failed) std::fprintf(stderr, "%d failed\n", failed);
    else std::puts("namedconfigs: ok");
    return failed ? 1 : 0;
}
