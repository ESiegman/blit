#include "matliverun.hpp"

#include <algorithm>
#include <chrono>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <span>

#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include "confine.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "matlive.hpp"
#include "paths.hpp"

extern char** environ;

namespace blit {

namespace {

// How long a run has from its start: blit_live's own limit is a little
// less, for the code it can stop itself, which says where it was.
constexpr int kRunMs = 950;
constexpr int kBeginMs = 10'000;  // to have begun (its variables read, first)

std::string mark(char what, const std::string& name) { return std::string("\x01") + what + " " + name + "\n"; }

}  // namespace

const std::vector<MatliveEngine>& matlive_engines() {
    static const std::vector<MatliveEngine> kEngines = {
        {.name = "MATLAB", .interrupts = true, .start_ms = 180'000, .grace_ms = 4'000, .args = {"-nodesktop", "-nosplash", "-r"},
         .own = {".MathWorks", "Library/Application Support/MathWorks", "Library/Logs/MathWorks"},
         // (What it draws figures with: kept from these, the first plot never ended.)
         .temporary = {".org.cef.MATLABWindow.helper."}},
        {.name = "Octave", .octave = true, .start_ms = 30'000, .args = {"-q"}, .own = {}, .temporary = {}},
    };
    return kEngines;
}

std::vector<MatliveProgram> matlive_programs() {
    std::vector<MatliveProgram> out;
    for (const MatliveEngine& e : matlive_engines()) {
        std::string program;
        if (!e.octave) program = matlab_program();
        else
            for (const char* const name : {"octave-cli", "octave"})
                if (program.empty()) program = Lsp::find_program(name);
        if (!program.empty()) out.push_back({&e, program});
    }
    return out;
}

const MatliveProgram* matlive_program(const std::vector<MatliveProgram>& all, std::string_view text) {
    if (all.empty()) return nullptr;
    if (all.size() > 1 && matlive_octave_only(text))
        for (const MatliveProgram& p : all)
            if (p.engine->octave) return &p;
    return &all.front();
}

MatliveRunner::MatliveRunner(MatliveProgram program, std::string folder, std::string cwd, std::string blit)
    : program_(std::move(program)), folder_(std::move(folder)), cwd_(std::move(cwd)), blit_(std::move(blit)) {}

MatliveRunner::~MatliveRunner() {
    std::lock_guard lock(mu_);
    end();
    std::error_code ec;
    std::filesystem::remove_all(folder_, ec);
}

void MatliveRunner::end() {
    if (p_.pid > 0) {
        process_kill(p_, SIGKILL);
        if (pid_ > 0 && pid_ != p_.pid) ::kill(static_cast<pid_t>(pid_), SIGKILL);
        process_wait(p_.pid, 5000);
    }
    if (p_.in >= 0) ::close(p_.in);
    if (p_.out >= 0) ::close(p_.out);
    p_ = {};
    pid_ = 0;
    owed_.clear();
}

bool MatliveRunner::send(const std::string& line) {
    for (size_t at = 0; at < line.size();) {
        const ssize_t k = ::write(p_.in, line.data() + at, line.size() - at);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        at += static_cast<size_t>(k);
    }
    return true;
}

bool MatliveRunner::wait_for(const std::string& what, i64 until_ms, std::stop_token stop) {
    for (;;) {
        if (const size_t at = out_.find(what); at != std::string::npos) {
            out_.erase(0, at + what.size());
            return true;
        }
        // (A script may print without end: what is no mark is let go, but for its last words.)
        if (out_.size() > 65536) out_.erase(0, out_.size() - 4096);
        const i64 left = until_ms - process_now_ms();
        if (left <= 0 || stop.stop_requested() || p_.out < 0) return false;
        pollfd f{p_.out, POLLIN, 0};
        const int r = ::poll(&f, 1, static_cast<int>(std::min<i64>(left, 100)));
        if (r <= 0) continue;
        char buf[16384];
        const ssize_t k = ::read(p_.out, buf, sizeof buf);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) {  // (it has ended)
            last_ = out_;
            end();
            return false;
        }
        out_.append(buf, static_cast<size_t>(k));
    }
}

bool MatliveRunner::start(std::stop_token stop, std::string* why) {
    std::error_code ec;
    std::filesystem::remove_all(folder_, ec);  // (what one before left)
    if (!fs_mkdirs(folder_ + "/tmp", why) || !fs_mkdirs(folder_ + "/prefs", why) || !fs_write(folder_ + "/blit_live.m", matlive_helper(), why)) return false;
    // (An hour old: Octave reads a file again that is as new as its reading
    // of it, and what blit_live keeps between its calls would be gone.)
    std::filesystem::last_write_time(folder_ + "/blit_live.m", std::filesystem::file_time_type::clock::now() - std::chrono::hours(1), ec);
    const MatliveEngine& e = *program_.engine;
    const std::string first = "addpath(" + matlab_quote(folder_) + "); blit_live('start', " + matlab_quote(folder_) + ");";
    // (Its temporary files and settings in its folder: nowhere else would take them.)
    const std::vector<std::pair<std::string, std::string>> own = {{"TMPDIR", folder_ + "/tmp"}, {"MATLAB_PREFDIR", folder_ + "/prefs"}, {"OCTAVE_HISTFILE", folder_ + "/history"}};
    std::vector<std::string> env;
    for (char** v = environ; v && *v; ++v)
        if (const std::string_view s = *v; std::ranges::none_of(own, [&](const auto& o) { return s.starts_with(o.first + "="); })) env.emplace_back(s);
    for (const auto& [name, value] : own) env.push_back(name + "=" + value);
    std::vector<std::string> folders{folder_};
    if (const std::string home = home_dir(); !home.empty())
        for (const std::string& o : e.own)
            if (const std::string f = home + "/" + o; fs_kind(f) == 2) folders.push_back(f);
    std::vector<std::string> argv{program_.program};
    argv.insert(argv.end(), e.args.begin(), e.args.end());
    if (!e.octave) argv.push_back(first);
    ProcessSpec spec;
    spec.argv = confined_argv(blit_, folders, argv, e.temporary);
    spec.cwd = cwd_;
    spec.env = &env;
    spec.in = spec.out = Stdio::kPipe;
    spec.err = Stdio::kOut;
    spec.session = true;  // (no terminal of blit's, and all it starts ended with it)
    out_.clear();
    last_.clear();
    if (!process_start(spec, &p_, why)) return false;
    if (e.octave) (void)send(first + "\n");  // (one that has ended already is told by its silence)
    if (wait_for("\x01R ", process_now_ms() + e.start_ms, stop) && wait_for("\n", process_now_ms() + 1000, stop)) {
        std::string pid;
        if (fs_read(folder_ + "/pid", &pid)) pid_ = std::atol(pid.c_str());
        return true;
    }
    if (stop.stop_requested()) *why = "stopped";
    else if (p_.pid > 0) *why = std::string(e.name) + " was not ready after " + std::to_string(e.start_ms / 1000) + " seconds";
    else {
        while (!last_.empty() && std::strchr("\r\n ", last_.back())) last_.pop_back();
        *why = std::string(e.name) + " ended as it started" + (last_.empty() ? "" : ": " + last_.substr(last_.find_last_of('\n') + 1));
    }
    end();
    return false;
}

bool MatliveRunner::ready(std::stop_token stop, std::string* why) {
    std::lock_guard lock(mu_);
    if (!owed_.empty()) {
        const std::string name = std::exchange(owed_, {});
        if (!wait_for(mark('E', name), process_now_ms() + program_.engine->grace_ms, stop)) end();
    }
    return p_.pid > 0 || start(stop, why);
}

MatliveSaid MatliveRunner::run(const MatliveRun& r, std::stop_token stop) {
    MatliveSaid out;
    if (!ready(stop, &out.why)) return out;
    std::lock_guard lock(mu_);
    if (p_.pid <= 0) return out.why = "stopped", out;
    const std::string dir = folder_ + "/" + r.name, record = dir + "/record";
    if (!fs_mkdirs(dir, &out.why) || !fs_write(dir + "/" + r.name + ".m", r.code, &out.why)) return out;
    // The file's own folder: what is beside it is found there, a package's
    // or a class's functions from the folder that holds it, and those of
    // its private folder through a link beside the copy.
    std::string cwd = r.path.substr(0, r.path.rfind('/')), above;
    if (cwd.empty()) cwd = "/";
    std::error_code ec;
    if (fs_kind(cwd + "/private") == 2) std::filesystem::create_directory_symlink(cwd + "/private", dir + "/private", ec);  // (without it, they are not found, which is said)
    for (std::string leaf = cwd.substr(cwd.rfind('/') + 1); leaf.starts_with('+') || leaf.starts_with('@'); leaf = cwd.substr(cwd.rfind('/') + 1)) above = cwd = cwd.substr(0, cwd.rfind('/'));
    std::string line = "clear all; blit_live('run'";
    for (const std::string& a : {r.name, dir, record, cwd, above, r.variables, r.paths}) line += ", " + matlab_quote(a);
    if (send(line + ");\n") && wait_for(mark('B', r.name), process_now_ms() + kBeginMs, stop)) {
        const bool ended = wait_for(mark('E', r.name), process_now_ms() + kRunMs, stop);
        (void)fs_read(record, &out.record, 16u << 20);  // (nothing written: nothing was said)
        if (!ended && p_.pid <= 0) out.gone = true;
        else if (!ended && program_.engine->interrupts && pid_ > 0) {
            ::kill(static_cast<pid_t>(pid_), SIGINT);
            if (send("blit_live('stopped', " + matlab_quote(r.name) + ");\n")) owed_ = r.name;
            else end();
        } else if (!ended) {
            end();
        }
    } else {
        if (p_.pid <= 0 && !last_.empty()) out.why = last_.substr(0, 400);
        if (out.why.empty()) out.why = std::string(program_.engine->name) + " did not answer";
        end();
    }
    if (owed_.empty()) std::filesystem::remove_all(dir, ec);
    return out;
}

}  // namespace blit
