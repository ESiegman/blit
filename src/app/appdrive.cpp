// The tests' driver (Debug builds only): `blit --offscreen WxH --drive
// [files]` takes commands as JSON lines on stdin and answers each with a
// JSON line on stdout, in order:
//
//   {"do": "VERB", "arg": "ARG"}   one of run_script's verbs (appbench.cpp)
//   {"script": "V1:A1;V2:A2"}       several, as --script takes them
//   {"state": true}                 the state: panes and their tabs, busy
//   {"quit": true}                  blit ends, as it does when told to quit (but
//                                   writes no session: as a --shot run ended)
//
// Each answer is {"n": N, "out": [...], "log": [...], "busy": [...]}: the
// lines blit printed while the command ran (a verb's dump, a "blit: ..."
// notification, a warning), the lines it printed between the last
// command and this one, and what is still working off the main thread;
// "state" answers {"n": N, "state": {...}}. A command runs between turns
// of the main loop, never inside one, so a verb that waits (settles) runs
// the loop as it waits and no command can start inside another.
//
// What blit prints goes into a pipe a thread keeps empty, so that nothing
// it prints can block it; the answers go to the stdout blit was started
// with. A command's output is cut from the rest by a marker written after
// it, once all of it has been flushed.

#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appterm.hpp"
#include "asmtab.hpp"
#include "process.hpp"
#include "json.hpp"
#include "render.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

namespace {

// What blit printed, gathered by a thread from the pipe stdout and stderr
// go into.
struct DrivePrinted {
    std::mutex mu;
    std::string text;  // not yet handed out
    int fd = -1;       // the pipe's read end

    void start(int read_fd) {
        fd = read_fd;
        thread_start([this] {
            char buf[16384];
            for (;;) {
                const ssize_t k = ::read(fd, buf, sizeof buf);
                if (k > 0) {
                    std::lock_guard lock(mu);
                    text.append(buf, static_cast<size_t>(k));
                } else if (k == 0 || (errno != EINTR && errno != EAGAIN)) {
                    return;
                }
            }
        }).detach();  // (it ends with blit: never joined, as it may be in read)
    }
    // Everything up to the marker (and the marker) taken; false if it has
    // not come within the time given.
    bool take_to(const std::string& marker, std::string* out, int ms) {
        for (int waited = 0; waited <= ms; waited += 1) {
            {
                std::lock_guard lock(mu);
                if (const size_t at = text.find(marker); at != std::string::npos) {
                    *out = text.substr(0, at);
                    text.erase(0, at + marker.size());
                    return true;
                }
            }
            SDL_Delay(1);
        }
        return false;
    }
};

// The commands read from stdin by a thread, a line each.
struct DriveCommands {
    std::mutex mu;
    std::deque<std::string> lines;
    std::atomic<bool> ended{false};  // stdin has closed

    void start() {
        thread_start([this] {
            std::string line;
            char buf[4096];
            for (;;) {
                const ssize_t k = ::read(0, buf, sizeof buf);
                if (k <= 0) break;
                for (ssize_t i = 0; i < k; ++i) {
                    if (buf[i] != '\n') {
                        line += buf[i];
                        continue;
                    }
                    {
                        std::lock_guard lock(mu);
                        lines.push_back(std::move(line));
                    }
                    line.clear();
                    post_wake(Wake::kDrive);
                }
            }
            ended = true;
            post_wake(Wake::kDrive);
        }).detach();  // (it ends with blit: never joined, as it may be in read)
    }
    bool next(std::string* out) {
        std::lock_guard lock(mu);
        if (lines.empty()) return false;
        *out = std::move(lines.front());
        lines.pop_front();
        return true;
    }
};

void add_lines(std::string& json, std::string_view key, std::string_view text) {
    json += ",\"";
    json += key;
    json += "\":[";
    bool first = true;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        if (!first) json += ',';
        first = false;
        json::quote(json, line);
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
    }
    json += ']';
}

void write_all(int fd, const std::string& s) {
    for (size_t at = 0; at < s.size();) {
        const ssize_t k = ::write(fd, s.data() + at, s.size() - at);
        if (k <= 0) {
            if (errno == EINTR) continue;
            return;
        }
        at += static_cast<size_t>(k);
    }
}

}  // namespace

std::string App::state_json() {
    std::string out = "{\"panes\":[";
    std::vector<const Pane*> all;
    for (const std::unique_ptr<Pane>& p : panes_) all.push_back(p.get());
    for (size_t k = 0; k < all.size(); ++k) {
        const Pane& p = *all[k];
        if (k) out += ',';
        out += "{\"focused\":";
        out += &p == pane_ ? "true" : "false";
        out += ",\"tabs\":[";
        const std::vector<std::string> labels = tab_labels(p);
        for (size_t i = 0; i < p.docs.size(); ++i) {
            const Doc& d = *p.docs[i];
            if (i) out += ',';
            out += "{\"label\":";
            json::quote(out, i < labels.size() ? labels[i] : std::string());
            out += ",\"path\":";
            json::quote(out, d.ed.path);
            out += ",\"kind\":\"";
            out += d.term ? "terminal" : d.wave ? "wave" : d.md ? "markdown" : d.pdf ? "pdf" : d.table ? "table" : d.pcap ? "capture" : d.image ? "image" : d.nb ? "notebook" : d.prof ? "profile" : d.trace ? "trace" : d.asmv ? (d.asmv->ir ? "ir" : "assembly") : d.settings ? "settings" : "text";
            out += "\",\"front\":";
            out += p.doc == &d ? "true" : "false";
            out += ",\"modified\":";
            out += d.ed.modified() ? "true" : "false";
            out += ",\"loading\":";
            out += d.loading ? "true" : "false";
            if (d.term) out += terms().state_json(d);  // (its size and rows)
            out += '}';
        }
        out += "]}";
    }
    out += "],\"busy\":[";
    bool first = true;
    for (const std::string& b : busy_now()) {
        if (!first) out += ',';
        first = false;
        json::quote(out, b);
    }
    out += "],\"keyboard\":\"";
    out += panel_has_keyboard() ? "panel" : find_open_ ? "find" : "text";
    out += "\",\"running\":";
    out += running_ ? "true" : "false";
    out += '}';
    return out;
}

// What blit prints, taken into the pipe from the start of App::run, before
// init.lua runs (what it prints there is the first answer's). The answers
// go where stdout went. (Kept to the end of the process: the reader's
// thread is never joined.)
namespace {
DrivePrinted* g_printed = nullptr;
int g_answers = -1;
}  // namespace

bool App::drive_begin() {
    if (g_printed) return true;
    std::fflush(stdout);
    std::fflush(stderr);
    const int answers = ::dup(1);
    int fds[2];
    if (answers < 0 || !pipe_cloexec(fds)) return false;
    ::fcntl(answers, F_SETFD, FD_CLOEXEC);
#if defined(__GLIBC__) && (defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__))
    // (A sanitizer writes its report to fd 2 as it ends blit, UBSan
    // whatever its log_path says: in the pipe nobody would read it. So fd 2
    // stays the driver's, and blit's lines get a file of their own.)
    if (const int own = ::dup(STDERR_FILENO); own >= 0) {
        if (FILE* const mine = ::fdopen(own, "w")) {
            ::fcntl(own, F_SETFD, FD_CLOEXEC);
            std::setvbuf(mine, nullptr, _IONBF, 0);
            stderr = mine;
        } else {
            ::close(own);
        }
    }
#endif
    // (blit's stderr, which on a Mac's offscreen run is not fd 2: main.cpp
    // keeps the system frameworks' own lines out of it, in /dev/null.)
    const int err = ::fileno(stderr);
    ::dup2(fds[1], 1);
    ::dup2(fds[1], err);
    ::close(fds[1]);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    g_printed = new DrivePrinted;
    g_printed->start(fds[0]);
    g_answers = answers;
    return true;
}

int App::drive_failed(const std::string& why) {
    std::string answer = "{\"ready\":false,\"error\":";
    json::quote(answer, why);
    write_all(g_answers, answer + "}\n");
    return 1;
}

int App::run_drive() {
    if (opt_.off_w == 0 && !gpu_->set_offscreen(px_w_, px_h_)) return drive_failed("no picture to draw in");
    if (!drive_begin()) return 1;
    DrivePrinted& printed = *g_printed;
    const int answers = g_answers, err = ::fileno(stderr);
    DriveCommands& commands = *new DriveCommands;
    commands.start();
    u64 n = 0;
    bool told_quit = false;  // (ended by the driver, not by a script's quit)
    std::string marker_base = "\x01" "blit-drive-end-";
    auto cut = [&](u64 k, std::string* out) {  // what was printed up to now (k: the marker's own number, each once)
        std::fflush(stdout);
        std::fflush(stderr);
        const std::string marker = marker_base + std::to_string(k) + "\n";
        write_all(err, marker);
        printed.take_to(marker, out, 5000);
    };
    frame();
    std::string started;  // (what blit printed as it started: init.lua's lines, its warnings)
    cut(0, &started);
    std::string ready = "{\"ready\":true";
    add_lines(ready, "log", started);
    write_all(answers, ready + "}\n");
    std::string line;
    while (running_) {
        if (!commands.next(&line)) {
            if (commands.ended) break;
            loop_once(-1);
            continue;
        }
        ++n;
        std::string before, during;
        cut(n * 2, &before);
        json::Doc doc;
        std::string answer = "{\"n\":" + std::to_string(n);
        if (!doc.parse(line) || !doc.root().is_object()) {
            answer += ",\"error\":\"not a JSON object\"}\n";
            write_all(answers, answer);
            continue;
        }
        const json::Value c = doc.root();
        if (c["quit"].boolean()) {
            running_ = false;
            told_quit = true;
            answer += "}\n";
            write_all(answers, answer);
            break;
        }
        if (c["state"].boolean()) {
            answer += ",\"state\":" + state_json() + "}\n";
            write_all(answers, answer);
            continue;
        }
        std::string script;
        if (c["script"].is_string()) {
            script = std::string(c["script"].str());
        } else if (c["do"].is_string()) {
            script = std::string(c["do"].str());
            if (c["arg"].is_string()) script += ":" + std::string(c["arg"].str());
        } else {
            answer += ",\"error\":\"no do, script, state or quit\"}\n";
            write_all(answers, answer);
            continue;
        }
        run_script(script.c_str());
        cut(n * 2 + 1, &during);
        add_lines(answer, "out", during);
        add_lines(answer, "log", before);
        answer += ",\"busy\":[";
        bool first = true;
        for (const std::string& b : busy_now()) {
            if (!first) answer += ',';
            first = false;
            json::quote(answer, b);
        }
        answer += "]}\n";
        write_all(answers, answer);
    }
    std::fflush(stdout);
    std::fflush(stderr);
    // A script that quit writes the session, as loop() ending does; ended
    // by the driver, nothing is written, as a --script --shot run ended
    // (App::run_shot): the next blit of the test does not take this one's tabs.
    if (!running_ && !told_quit) session_save(kSaveQuit);
    ::close(answers);
    return 0;
}

}  // namespace blit
