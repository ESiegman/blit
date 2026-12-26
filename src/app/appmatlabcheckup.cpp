// What blit finds out about a MATLAB program and the MATLAB (or Octave) it
// runs in (matlabreport.hpp makes the pages): the script run in both, each in
// a program of its own so that neither has what the other left behind; a
// start timed from inside it; and the products all of the project's code
// needs. Nothing runs that the user did not ask for: each is a command.

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "amount.hpp"
#include "appmatlabcheckup.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "matlab.hpp"
#include "matlabneeds.hpp"
#include "matlabreport.hpp"
#include "mlx.hpp"
#include "octavesession.hpp"
#include "process.hpp"
#include "remote.hpp"

extern char** environ;

namespace blit {

namespace {

constexpr int kRunLimit = 10 * 60 * 1000;   // a script's, in each of the two
constexpr int kStartLimit = 5 * 60 * 1000;  // a start's (a licence server that is not there takes its time)
constexpr size_t kMostFiles = 5000;

std::string stem_of(const std::string& path) {
    const std::string name = path.substr(path.rfind('/') + 1);
    return name.substr(0, name.rfind('.'));
}

// blit's environment, with these NAME=value in place of its own.
std::vector<std::string> environment(const std::vector<std::string>& with) {
    std::vector<std::string> out;
    for (char** e = environ; e && *e; ++e) {
        const std::string_view had = *e;
        const std::string_view name = had.substr(0, had.find('='));
        if (std::ranges::none_of(with, [&](const std::string& w) { return std::string_view(w).substr(0, w.find('=')) == name; })) out.emplace_back(had);
    }
    out.insert(out.end(), with.begin(), with.end());
    return out;
}

MatlabRan run_one(std::string name, std::vector<std::string> argv, const std::string& cwd, const std::vector<std::string>& with, std::stop_token stop) {
    MatlabRan r;
    r.name = std::move(name);
    r.ran = true;
    const std::vector<std::string> env = environment(with);
    ProcessSpec spec;
    spec.argv = std::move(argv);
    spec.cwd = cwd;
    spec.env = &env;
    spec.err = Stdio::kOut;
    spec.group = true;  // (`matlab` is a script: what it starts ends with it)
    const auto from = std::chrono::steady_clock::now();
    r.status = process_run(spec, &r.out, kRunLimit, stop);
    r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    if (r.status == kProcessFailed) r.ran = false, r.why = "it could not be started";
    return r;
}

bool is_link(const std::string& path) {
    struct stat st;
    return ::lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode);
}

// The MATLAB code under a folder, but what is hidden or made (codegen/).
void matlab_files(const std::string& dir, std::vector<std::string>* out, int deep = 0) {
    if (deep > 24) return;
    for (const FsEntry& e : fs_list(dir)) {
        if (out->size() >= kMostFiles) return;
        if (e.name.starts_with('.')) continue;
        const std::string path = dir + "/" + e.name;
        if (!e.dir && (e.name.ends_with(".m") || is_mlx_path(e.name))) out->push_back(path);
        else if (e.dir && e.name != "codegen" && e.name != "node_modules" && !is_link(path)) matlab_files(path, out, deep + 1);
    }
}

// A file's program as text (a live script's code), "" if it is not one.
std::string program_text(const std::string& file) {
    std::string bytes, script, why;
    if (!fs_read(file, &bytes, 64u << 20)) return {};
    if (is_mlx_path(file)) return mlx_script(std::move(bytes), &script, &why) ? script : std::string();
    // (An Objective-C file is a .m too.)
    return m_file_is_matlab(std::string_view(bytes).substr(0, bytes.find('\n'))) ? bytes : std::string();
}

// The names a program finds beside it: its files, its classes' and packages' folders.
std::set<std::string, std::less<>> names_beside(const std::string& dir) {
    std::set<std::string, std::less<>> out;
    for (const FsEntry& e : fs_list(dir)) {
        if (e.name.starts_with('@') || e.name.starts_with('+')) out.insert(e.name.substr(1));
        else if (!e.dir) out.insert(e.name.substr(0, e.name.rfind('.')));
    }
    return out;
}

// Octave asked which of these names it lacks; false where it did not answer.
bool ask_octave(const std::string& octave, const std::vector<std::string>& names, std::map<std::string, std::string, std::less<>>* missing, std::stop_token stop) {
    if (octave.empty()) return false;
    std::string said;
    ProcessSpec spec;
    spec.argv = {octave, "--no-gui", "--quiet", "--norc", "--eval", octave_ask(names)};
    spec.group = true;
    process_run(spec, &said, 60000, stop);  // (what it said tells whether it answered)
    return octave_answer(said, missing);
}

}  // namespace

bool MatlabCheckupFeature::begin(const std::string& what) {
    if (busy_) {
        status_.notify("Still at it: " + said_, 1);
        return false;
    }
    busy_ = true;
    said_ = what;
    status_.notify(what);
    return true;
}

void MatlabCheckupFeature::end() {
    busy_ = false;
    status_.unnotify(said_);
}

// A page, drawn as a report is, kept in blit's cache till the next of its title.
void MatlabCheckupFeature::show(const std::string& title, const std::string& page) {
    const std::string dir = cache_dir() + "/matlab/reports", path = dir + "/" + title + ".md";
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(path, page, &err)) return status_.notify("The page could not be written: " + err, 1);
    panels_.open_report(path, &page);
}

// "Run the MATLAB file in Octave too (what it lacks)": the saved file, in
// MATLAB as `matlab -batch` runs it, then in Octave (one after the other:
// both may write the same files), each in a new program.
void MatlabCheckupFeature::both() {
    const std::string file = docs_.front_path();
    const bool live = is_mlx_path(file);
    if (file.empty() || (!live && !file.ends_with(".m"))) return status_.notify("Run in both: a MATLAB script (.m, .mlx) in front", 1);
    if (is_remote(file)) return status_.notify("Run in both: the MATLAB and the Octave here, on this machine's files", 1);
    if (docs_.front_modified() && !docs_.front_save()) return;
    const std::string matlab = matlab_program(), octave = octave_program();
    if (matlab.empty() && octave.empty()) return status_.notify("Neither MATLAB nor Octave on this machine", 1);
    const std::string name = file.substr(file.rfind('/') + 1);
    if (!begin("Running " + name + (matlab.empty() ? " in Octave" : octave.empty() ? " in MATLAB" : " in MATLAB, then in Octave") + "\xE2\x80\xA6")) return;
    tasks_.job([this, file, live, matlab, octave, name](std::stop_token stop) -> std::function<void()> {
        const std::string dir = file.substr(0, file.rfind('/')), stem = stem_of(file);
        const std::string text = program_text(file);
        const MatlabCode code = matlab_code(text);
        const auto beside = names_beside(dir);
        auto ours = [&](const std::string& n) { return beside.contains(n); };
        std::map<std::string, std::string, std::less<>> missing;
        const bool asked = ask_octave(octave, octave_names(code, ours), &missing, stop);
        const std::vector<OctaveLack> lacks = octave_lacks(code, name, ours, asked ? &missing : nullptr);

        MatlabRan in_matlab, in_octave;
        in_matlab.name = "MATLAB", in_octave.name = "Octave";
        in_matlab.why = in_octave.why = "it is not on this machine";
        if (!matlab.empty()) in_matlab = run_one("MATLAB", {matlab, "-batch", stem}, dir, {}, stop);
        if (!octave.empty()) {
            const std::string helpers = cache_dir() + "/matlab/octave";
            std::string path = helpers, err;
            bool ready = octave_helpers_write(helpers, &err);
            // (Octave reads no .mlx: its code as a .m, in a folder of its own.)
            if (ready && live) {
                const std::string at = cache_dir() + "/matlab/octave-live";
                ready = fs_mkdirs(at, &err) && fs_write(at + "/" + stem + ".m", text, &err);
                path += ":" + at;
            }
            if (ready) in_octave = run_one("Octave", {octave, "--no-gui", "--quiet", "-p", path, "--eval", "blit_run"}, dir, {"BLIT_STATEMENT=" + stem}, stop);
            else in_octave.why = err;
        }
        const std::string page = matlab_both_page(file, in_matlab, in_octave, lacks, !asked);
        const std::string line = octave_lacks_line(lacks);
        const bool good = (!in_matlab.ran || in_matlab.status == 0) && in_octave.ran && in_octave.status == 0;
        return [this, page, name, line, good, ran_both = in_matlab.ran && in_octave.ran, octave_ran = in_octave.ran, status = in_octave.status] {
            end();
            show("Both - " + name, page);
            const std::string said = good ? name + (ran_both ? " ran in both" : " ran in Octave") : !octave_ran ? name + ": there is no Octave here to run it in" : status != 0 ? name + " did not run to its end in Octave" : name + " did not run to its end in MATLAB";
            status_.notify(said + (line.empty() ? std::string() : ". " + line), good ? 0 : 1);
        };
    });
}

// "Show what slows MATLAB's startup": a start of its own, whose one
// statement is blit_start's report, with blit's startup.m before the user's.
void MatlabCheckupFeature::startup() {
    const MatlabRunner run = matlab_runner();
    if (run.program.empty()) return status_.notify("No MATLAB on this machine, and no Octave", 1);
    const std::string root = workspace_.build_root();
    const std::string project = root.empty() || is_remote(root) ? std::string() : root;
    if (!begin(std::string("Timing a start of ") + run.name() + "\xE2\x80\xA6")) return;
    tasks_.job([this, run, project](std::stop_token stop) -> std::function<void()> {
        const std::string dir = cache_dir() + "/matlab/start", answer = dir + "/answer.json";
        std::string err;
        auto failed = [this](const std::string& why) {
            return [this, why] {
                end();
                status_.notify("The start could not be timed: " + why, 1);
            };
        };
        if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/blit_start.m", matlab_start_helper(), &err) || !fs_write(dir + "/startup.m", matlab_start_startup(), &err)) return failed(err);
        std::string said;
        // (Started, and what it wrote read: its time is from here to its first statement.)
        auto start = [&](std::vector<std::string> argv, const std::string& cwd, std::vector<std::string> with, MatlabStart* out) {
            ::unlink(answer.c_str());
            with.push_back("BLIT_START_OUT=" + answer);
            with.push_back("BLIT_START_DIR=" + project);
            with.push_back("BLIT_START_AT=" + std::to_string(std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count()));
            const std::vector<std::string> env = environment(with);
            ProcessSpec spec;
            spec.argv = std::move(argv);
            spec.cwd = cwd;
            spec.env = &env;
            spec.err = Stdio::kOut;
            spec.group = true;
            const int status = process_run(spec, &said, kStartLimit, stop);
            std::string text;
            if (fs_read(answer, &text) && matlab_start_read(text, out)) return true;
            while (!said.empty() && (said.back() == '\n' || said.back() == ' ')) said.pop_back();
            err = status == kProcessKilled ? "it took more than five minutes" : said.empty() ? "it said nothing" : said.substr(said.rfind('\n') + 1);
            return false;
        };
        MatlabStart s;
        if (run.octave) {
            const std::vector<std::string> argv = {run.program, "--no-gui", "--quiet", "-p", dir, "--eval", "blit_start('report')"};
            std::vector<std::string> bare = argv;
            bare.insert(bare.begin() + 3, "--norc");
            // (Once first, for the files both read to be in memory.)
            MatlabStart first;
            if (!start(bare, project, {"BLIT_START_BARE=1"}, &first) || !start(argv, project, {}, &s)) return failed(err);
            if (start(bare, project, {"BLIT_START_BARE=1"}, &first)) s.bare = first.total;
        } else {
            const char* had = std::getenv("MATLABPATH");
            // (In blit's folder: MATLAB looks for a startup.m there first.)
            if (!start({run.program, "-timing", "-batch", "blit_start('report')"}, dir, {"MATLABPATH=" + dir + (had && *had ? ":" + std::string(had) : "")}, &s)) return failed(err);
            if (const std::string log = matlab_timing_log(said); !log.empty()) {
                (void)fs_read(log, &said, 1 << 20);
                ::unlink(log.c_str());
            }
            s.steps = matlab_timing(said);
        }
        return [this, s] {
            end();
            show(s.engine + "'s startup", matlab_start_page(s));
            const std::vector<std::string> advice = matlab_start_advice(s);
            status_.notify(s.engine + " starts in " + time_text(s.total * 1e9) + (advice.empty() ? std::string(": nothing to shorten") : ": " + std::to_string(advice.size()) + (advice.size() == 1 ? " thing" : " things") + " to look at"));
        };
    });
}

// "Show the toolboxes and licences the project needs": what its files call,
// read here, and MATLAB's own word on it where there is one.
void MatlabCheckupFeature::needs() {
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("What the project needs: a project folder on this machine", 1);
    if (!begin("Reading what the project needs\xE2\x80\xA6")) return;
    const std::string octave = octave_program();
    tasks_.job([this, root, octave](std::stop_token stop) -> std::function<void()> {
        std::vector<std::string> files;
        matlab_files(root, &files);
        std::set<std::string, std::less<>> own;  // (the project's functions, wherever they are)
        for (const std::string& f : files) {
            own.insert(stem_of(f));
            for (size_t at = f.find("/+"); at != std::string::npos; at = f.find("/+", at + 1)) own.insert(f.substr(at + 2, f.find('/', at + 1) - at - 2));
            if (const size_t at = f.find("/@"); at != std::string::npos) own.insert(f.substr(at + 2, f.find('/', at + 1) - at - 2));
        }
        auto ours = [&](const std::string& n) { return own.contains(n); };
        std::vector<std::pair<std::string, MatlabCode>> codes;
        std::vector<MatlabUse> uses;
        std::set<std::string> names;
        for (const std::string& f : files) {
            if (stop.stop_requested()) return [] {};
            const std::string text = program_text(f);
            if (text.empty()) continue;
            codes.emplace_back(f.substr(root.size() + 1), matlab_code(text));
            const MatlabCode& code = codes.back().second;
            MatlabKnown known;
            for (const auto& [name, lines] : code.uses)
                if (!code.makes.contains(name) && !ours(name) && matlab_known(name, &known)) uses.push_back({name, codes.back().first, lines});
            for (std::string& n : octave_names(code, ours)) names.insert(std::move(n));
        }
        if (codes.empty())
            return [this] {
                end();
                status_.notify("What the project needs: no MATLAB file in it", 1);
            };
        std::map<std::string, std::string, std::less<>> missing;
        const bool asked = ask_octave(octave, {names.begin(), names.end()}, &missing, stop);
        std::vector<OctaveLack> lacks;
        for (const auto& [file, code] : codes)
            for (OctaveLack& l : octave_lacks(code, file, ours, asked ? &missing : nullptr)) lacks.push_back(std::move(l));
        std::vector<OctavePackage> packages;
        if (!octave.empty()) {
            std::string said;
            ProcessSpec spec;
            spec.argv = {octave, "--no-gui", "--quiet", "--norc", "--eval", "pkg list"};
            spec.group = true;
            if (process_run(spec, &said, 60000, stop) == 0) packages = octave_packages(said);
        }
        const std::string by = asked ? "Octave" : "";
        return [this, root, by, uses, lacks, packages, count = codes.size()] {
            auto told = [this, root, by, uses, lacks, packages, count](const std::string& json, const std::string& matlab, std::string why) {
                end();
                const std::vector<MatlabProduct> products = matlab_products(json, uses, &why);
                const std::string name = root.substr(root.rfind('/') + 1);
                show("Toolboxes - " + name, matlab_needs_page(name, count, products, matlab, by, packages, lacks));
                size_t others = 0, not_here = 0;
                for (const MatlabProduct& p : products) {
                    if (p.name == "MATLAB") continue;
                    ++others;
                    not_here += !json.empty() && (p.version.empty() || p.licensed == 0);
                }
                std::string said = name + " needs " + (others == 0 ? std::string("no toolbox") : std::to_string(others) + (others == 1 ? " toolbox" : " toolboxes"));
                if (not_here) said += ", " + std::to_string(not_here) + " of them not installed or not licensed here";
                if (!why.empty()) said += " (by blit's list: MATLAB said " + why.substr(0, why.find('\n')) + ")";
                status_.notify(said, not_here || !why.empty() ? 1 : 0);
            };
            if (matlab_program().empty() || matlab_runner().octave) return told("", "", "");
            matlab_.matlab_question("needs", {root, matlab_license_names()}, [told](const std::string& json, const std::string& why) { told(why.empty() ? json : std::string(), why.empty() ? "MATLAB" : "", why); });
        };
    });
}

}  // namespace blit
