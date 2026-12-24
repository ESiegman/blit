// Boards simulated from their devicetree:
//
//   - "Run a board script…": one of the project's .simscript files on a
//     simulated board (blit --board-sim, boardsim.hpp), as a task: its
//     tab has the timeline, and a step that failed is a problem at its line;
//   - "Make a Renode board from the devicetree": the platform Renode runs
//     (simboard.hpp) written to .blit/sim and opened, for F5's renode
//     preset or to start one's own from.
//
// A script is read as it is saved, so that a line that says nothing is a
// problem before it is run.
#include <algorithm>
#include <memory>
#include <utility>

#include "appboardsim.hpp"
#include "boardsim.hpp"
#include "buildscan.hpp"
#include "build.hpp"
#include "dtfind.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kEnding = ".simscript";

// "Renode", "Renode and QEMU".
std::string titles(const std::vector<std::string>& names) {
    std::string s;
    for (const SimKind& k : sim_kinds())
        if (std::ranges::find(names, k.can.name) != names.end()) s += (s.empty() ? "" : " and ") + std::string(k.can.title);
    return s;
}

}  // namespace

bool BoardSimFeature::here(std::string* root) {
    *root = workspace_.build_root();
    if (root->empty() || is_remote(*root)) return status_.notify("A board is simulated on this machine: open its folder here", 1), false;
    return true;
}

void BoardSimFeature::run() {
    std::string root;
    if (!here(&root)) return;
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.run_config();
    std::string elf = c ? (!c->board.elf.empty() ? c->board.elf : c->program) : std::string();
    if (!elf.empty() && elf[0] != '/') elf = root + "/" + elf;
    tasks_.job([this, root, elf, front = docs_.front_file()](std::stop_token) -> std::function<void()> {
        std::vector<std::string> files = files_under(root, {kEnding}, 6, 500);
        // (The one in front first: Return runs it.)
        std::ranges::stable_partition(files, [&](const std::string& f) { return f == front; });
        auto asks = std::make_shared<std::vector<BoardSimAsk>>();
        std::vector<std::string> shown;
        for (const std::string& f : files) {
            std::string text;
            if (!fs_read(f, &text, 1u << 20)) continue;
            const SimScript s = sim_script_read(text);
            BoardSimAsk a;
            a.script = f.starts_with(root + "/") ? f.substr(root.size() + 1) : f;
            // (A script that names no program runs the one F5 debugs.)
            if (s.program.empty()) a.elf = elf;
            asks->push_back(a), shown.push_back(a.script + (s.run_on.empty() ? "" : ", in " + titles(s.run_on)));
            std::vector<std::string> all;
            for (const SimKind& k : sim_kinds()) {
                all.emplace_back(k.can.name);
                if (s.run_on.size() == 1 && s.run_on[0] == k.can.name) continue;
                a.with = {std::string(k.can.name)};
                asks->push_back(a), shown.push_back(a.script + ", in " + titles(a.with));
            }
            if (s.run_on.size() == all.size()) continue;
            a.with = all;
            asks->push_back(a), shown.push_back(a.script + ", in " + titles(all));
        }
        return [this, root, asks, shown = std::move(shown)] {
            if (asks->empty()) return status_.notify("No board script (.simscript) in the folder: a text file with a line to each thing that happens to the board, \"press sw0\", \"expect \\\"ready\\\"\" (docs/embedded.md, \"Simulated boards\")", 1);
            status_.choose("Run a board script", shown, [this, root, asks](int i) {
                if (i >= 0 && static_cast<size_t>(i) < asks->size()) start(root, (*asks)[static_cast<size_t>(i)]);
            });
        };
    });
}

void BoardSimFeature::start(const std::string& root, const BoardSimAsk& ask) {
    BuildTask t;
    t.name = "Board script: " + ask.script + (ask.with.empty() ? "" : " in " + titles(ask.with));
    t.cmd = sh_word(program_path()) + " " + sh_join(board_sim_argv(ask));
    build_.run_task(root, t.cmd, t);
}

void BoardSimFeature::make() {
    std::string root;
    if (!here(&root)) return;
    tasks_.job([this, root, front = docs_.front_file()](std::stop_token stop) -> std::function<void()> {
        std::string why;
        std::vector<DtSource> found = dt_sources({root, front}, stop, &why);
        std::erase_if(found, [](const DtSource& s) { return s.overlay; });  // (no board without its board)
        // (Those the file in front is a part of, where there are any.)
        const auto of_front = [&](const DtSource& s) { return std::ranges::find(s.files, front) != s.files.end(); };
        if (std::ranges::any_of(found, of_front)) std::erase_if(found, [&](const DtSource& s) { return !of_front(s); });
        return [this, root, why, found = std::move(found)] {
            if (found.empty()) return status_.notify(why.empty() ? "No board's devicetree in the folder" : why, 1);
            if (found.size() == 1) return write(root, found[0]);
            std::vector<std::string> names;
            for (const DtSource& s : found) names.push_back(s.name);
            status_.choose("Devicetree", names, [this, root, found](int i) {
                if (i >= 0 && static_cast<size_t>(i) < found.size()) write(root, found[static_cast<size_t>(i)]);
            });
        };
    });
}

void BoardSimFeature::write(const std::string& root, const DtSource& s) {
    tasks_.job([this, root, s](std::stop_token stop) -> std::function<void()> {
        const DtLoaded tree = dt_load(s, stop);
        SimModels own;
        std::vector<const SimModels*> rows;
        std::string why = tree.ok ? "" : s.name + ": " + tree.why;
        if (why.empty() && !sim_rows(root, &own, &rows, &why)) why = ".blit/simboard.json: " + why;
        SimBoard b;
        if (why.empty()) b = sim_board(tree.tree, rows, {}), why = b.why;
        std::string name(path_base(s.files.empty() ? s.made : s.files.front()));
        name = name.substr(0, name.find('.'));
        const std::string at = ".blit/sim/" + (name.empty() ? "board" : name) + ".repl", path = root + "/" + at;
        if (why.empty() && (!fs_mkdirs(parent_of(path), &why) || !fs_write(path, b.repl, &why))) why = at + ": " + why;
        std::string missing;
        for (size_t i = 0; i < b.missing.size() && i < 4; ++i) missing += (i ? ", " : "") + b.missing[i];
        if (b.missing.size() > 4) missing += " and " + std::to_string(b.missing.size() - 4) + " more";
        const std::string said = b.title + ": " + std::to_string(b.parts.size()) + " devices" + (missing.empty() ? "" : "; no model for " + missing) +
                                 ". F5 debugs on it with \"debug\": { \"preset\": \"renode\", \"machine\": \"" + at + "\" } in the run configuration's board";
        return [this, path, why, said] {
            if (!why.empty()) return status_.notify(why, 1);
            docs_.open_file(path);
            status_.notify(said);
        };
    });
}

void BoardSimFeature::saved(const std::string& path) {
    if (!path.ends_with(kEnding) || is_remote(path)) return;
    std::string text;
    if (!fs_read(path, &text, 1u << 20)) return;
    SimScript s = sim_script_read(text);
    sim_script_names(&s);
    std::vector<BuildProblem> out;
    for (const SimProblem& p : s.problems) {
        BuildProblem b;
        b.path = path, b.line = std::max(p.line, 1u), b.col = 1, b.message = p.message, b.code = "board script";
        out.push_back(std::move(b));
    }
    if (out.empty() && !problems_) return;
    panels_.problems(&problems_, "Board script", std::move(out));
}

}  // namespace blit
