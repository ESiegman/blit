// blit --matlab-dap: MATLAB's debugger as a debug adapter (the Debug
// Adapter Protocol, on its standard input and output), for the Debug tab.
// It starts a MATLAB of its own at its prompt, as blit's command window's
// is (matlabsession.hpp: blit_session frames what is asked of it), and
// turns what the tab asks into what MATLAB's debugger is told:
//
//   setBreakpoints            dbclear in FILE; dbstop in FILE at LINE [if COND]
//                             (a hit count and a logpoint as a condition
//                             of blit_session's: 'hit' counts, 'log' says
//                             the message and never stops); each verified
//                             once MATLAB took it, on the line dbstatus says
//   setExceptionBreakpoints   dbstop if error / caught error / warning / naninf
//   configurationDone         the statement run (eval'd where the prompt is)
//   continue, next, stepIn, stepOut    dbcont, dbstep, dbstep in, dbstep out
//   stackTrace                dbstack (blit_session's 'stack')
//   scopes, variables         the frame's workspace (who, and each value's
//                             class, size and a glance); a struct's fields
//                             and a cell's cells, as children
//   evaluate                  run in the frame chosen (dbup and dbdown to it)
//   disconnect, terminate     dbquit, then exit
//
// MATLAB stops at K>>: told as a stop (a breakpoint, a step, an error, a
// warning or NaN/Inf, by what it said); back at >> after the statement: the
// run has ended. Pause is not MATLAB's (Ctrl+C ends what runs).
//
// Given an Octave as its program, the same of Octave's debugger, whose
// commands are MATLAB's, but that a file is named by its function
// (blit_session's 'dbstop' and 'dbclear', octavesession.cpp), a stop is
// said on a line of its own, and there is no stop at NaN or Inf.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "fsio.hpp"
#include "json.hpp"
#include "matlabsession.hpp"
#include "octavesession.hpp"
#include "process.hpp"

extern char** environ;

namespace blit {

namespace {

std::string jq(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", c);
                    out += b;
                } else {
                    out += c;
                }
        }
    }
    return out + "\"";
}

void write_all(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t k = ::write(fd, s.data(), s.size());
        if (k > 0) s.remove_prefix(static_cast<size_t>(k));
        else if (k < 0 && errno == EINTR) continue;
        else return;
    }
}

// What MATLAB printed for an expression, as one value: its "x =" line and
// blank lines left out, its lines joined.
std::string value_of(const std::string& text) {
    std::string out;
    size_t at = 0;
    bool first = true;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string l = text.substr(at, nl - at);
        at = nl + 1;
        while (!l.empty() && (l.back() == ' ' || l.back() == '\r')) l.pop_back();
        const size_t a = l.find_first_not_of(' ');
        if (a == std::string::npos) continue;
        if (first && l.ends_with(" =")) {
            first = false;
            continue;
        }
        first = false;
        out += (out.empty() ? "" : "; ") + l.substr(a);
    }
    return out;
}

// What Octave says of each stop ("stopped in f at line 3 [/w/f.m]", then
// "3: the code"), which the Debug tab shows itself, left out. `code`: the
// second line is to come (it may be in the next text).
std::string without_stops(const std::string& text, bool& code) {
    std::string out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size() - 1);
        const std::string_view l = std::string_view(text).substr(at, nl + 1 - at);
        at = nl + 1;
        if (l.starts_with("stopped in ") && l.find(" at line ") != std::string_view::npos) {
            code = true;
            continue;
        }
        if (std::exchange(code, false)) {
            const size_t d = l.find_first_not_of("0123456789");
            if (d != std::string_view::npos && d > 0 && l[d] == ':') continue;
        }
        out += l;
    }
    return out;
}

class Adapter {
public:
    int run();

private:
    // What is written to MATLAB, one at a time, each done at its next prompt.
    struct Job {
        std::string line;
        std::string id;   // an eval's or a question's ("": a debugger's command)
        bool ours = false;  // (what it prints is blit's, not the program's output)
        std::function<void(bool stopped, const std::string& text, const std::string& error)> done;
        std::string text, error;
        bool over = false;  // (its end was said)
    };

    void send(const std::string& json);
    void respond(const json::Value& req, bool ok, const std::string& body = {}, const std::string& message = {});
    void event(const std::string& name, const std::string& body = "{}");
    void output(const std::string& text, const char* category);
    void request(const json::Value& req);
    bool start(const json::Value& args, std::string* why);
    void push(Job j);
    void pump();
    void heard(std::string_view bytes);
    void eval(const std::string& code, bool ours, std::function<void(bool, const std::string&, const std::string&)> done);
    void ask(const std::string& what, const std::vector<std::string>& args, std::function<void(const json::Doc&, const std::string& why)> done);
    void go_frame(i64 f);
    void go(const std::string& line, const char* reason);
    void stopped_or_ended(bool stopped);
    void quit();

    int seq_ = 1;
    std::string in_;  // (DAP's bytes not read yet)
    pid_t pid_ = 0;
    int to_ = -1, from_ = -1;
    std::string dir_;
    bool octave_ = false;
    bool stop_code_ = false;  // (without_stops')
    const char* name() const { return octave_ ? "Octave" : "MATLAB"; }
    MatlabStream stream_;
    bool at_prompt_ = false, debugging_ = false, ran_ = false, ended_ = false, quitting_ = false;
    std::chrono::steady_clock::time_point ready_at_{};  // (when its ready file was first seen)
    std::deque<Job> waiting_;
    std::optional<Job> current_;
    int next_ = 0;
    i64 frame_ = 1;  // (the frame commands run in: 1 the innermost)
    std::map<i64, std::string> refs_;  // a variable's that has children: how MATLAB names it
    i64 next_ref_ = 100000;
    i64 break_gen_ = 0;  // (each setBreakpoints's: its hit counts start again, as a debugger's new breakpoints' do)
    std::string statement_, reason_ = "breakpoint", since_;  // (what MATLAB said since it was last told to go on)
};

void Adapter::send(const std::string& json) { write_all(1, "Content-Length: " + std::to_string(json.size()) + "\r\n\r\n" + json); }

void Adapter::respond(const json::Value& req, bool ok, const std::string& body, const std::string& message) {
    std::string j = "{\"seq\":" + std::to_string(seq_++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(req["seq"].integer()) + ",\"success\":" + (ok ? "true" : "false") +
                    ",\"command\":" + jq(req["command"].str());
    if (!message.empty()) j += ",\"message\":" + jq(message);
    if (!body.empty()) j += ",\"body\":" + body;
    send(j + "}");
}

void Adapter::event(const std::string& name, const std::string& body) {
    send("{\"seq\":" + std::to_string(seq_++) + ",\"type\":\"event\",\"event\":" + jq(name) + ",\"body\":" + body + "}");
}

void Adapter::output(const std::string& text, const char* category) {
    if (!text.empty()) event("output", "{\"category\":\"" + std::string(category) + "\",\"output\":" + jq(text) + "}");
}

void Adapter::push(Job j) {
    waiting_.push_back(std::move(j));
    pump();
}

void Adapter::pump() {
    if (!at_prompt_ || current_ || waiting_.empty() || to_ < 0) return;
    current_ = std::move(waiting_.front());
    waiting_.pop_front();
    at_prompt_ = false;
    write_all(to_, current_->line);
}

void Adapter::eval(const std::string& code, bool ours, std::function<void(bool, const std::string&, const std::string&)> done) {
    const std::string id = "d" + std::to_string(++next_);
    std::string err;
    (void)fs_write(dir_ + "/" + id + ".m", code, &err);  // (not written: MATLAB says it cannot find it, as the answer)
    push({matlab_eval_line(id, !ours), id, ours, std::move(done), {}, {}});
}

void Adapter::ask(const std::string& what, const std::vector<std::string>& args, std::function<void(const json::Doc&, const std::string& why)> done) {
    const std::string id = "d" + std::to_string(++next_);
    const std::string file = dir_ + "/" + id + ".json";
    push({matlab_ask_line(id, what, args), id, true, [file, done = std::move(done)](bool, const std::string&, const std::string& error) {
              json::Doc doc;
              std::string text;
              if (!fs_read(file, &text, 64u << 20) || !doc.parse(std::move(text))) {
                  std::remove(file.c_str());
                  return done(doc, error.empty() ? std::string("MATLAB did not answer") : error);
              }
              std::remove(file.c_str());
              done(doc, {});
          },
          {}, {}});
}

// Commands run in frame f from here on (MATLAB's dbup and dbdown, one at a time).
void Adapter::go_frame(i64 f) {
    if (!debugging_ || f < 1) return;
    for (; frame_ < f; ++frame_) push({"dbup\n", {}, true, {}, {}, {}});
    for (; frame_ > f; --frame_) push({"dbdown\n", {}, true, {}, {}, {}});
}

void Adapter::go(const std::string& line, const char* reason) {
    reason_ = reason;
    since_.clear();
    refs_.clear();
    frame_ = 1;
    push({line + "\n", {}, false, [this](bool stopped, const std::string&, const std::string&) { stopped_or_ended(stopped); }, {}, {}});
}

// MATLAB back at its prompt after the program was told to go on: stopped
// in its debugger (why, by what it said), or the run over.
// Whether a line MATLAB printed since starts so (its own reports: "Error
// using f (line 3)", "Warning: ...", not a line of code it shows).
bool said_line(const std::string& text, std::string_view start) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        if (std::string_view(text).substr(at, nl - at).starts_with(start)) return true;
        at = nl + 1;
    }
    return false;
}

void Adapter::stopped_or_ended(bool stopped) {
    if (stopped) {
        // (Stepped out of the program into what runs it: that is no place of the user's.)
        if (const size_t at = since_.rfind("stopped in "); octave_ && at != std::string::npos && since_.compare(at + 11, 5, "blit_") == 0) return go("dbcont", reason_.c_str());
        std::string reason = reason_, text;
        if (said_line(since_, "NaN/Inf breakpoint")) reason = "exception", text = "NaN or Inf";
        else if (said_line(since_, octave_ ? "error: " : "Error")) reason = "exception", text = "an error";
        else if (said_line(since_, octave_ ? "warning: " : "Warning:")) reason = "exception", text = "a warning";
        std::string body = "{\"reason\":" + jq(reason) + ",\"threadId\":1,\"allThreadsStopped\":true";
        if (!text.empty()) {
            std::string said = since_;
            while (!said.empty() && (said.back() == '\n' || said.back() == ' ')) said.pop_back();
            body += ",\"description\":" + jq(std::string(name()) + " stopped at " + text) + ",\"text\":" + jq(said.substr(said.size() > 400 ? said.size() - 400 : 0));
        }
        event("stopped", body + "}");
        return;
    }
    if (ended_) return;
    ended_ = true;
    const bool failed = said_line(since_, "Error") || (octave_ && said_line(since_, "error: "));
    event("exited", std::string("{\"exitCode\":") + (failed ? "1" : "0") + "}");
    event("terminated");
}

void Adapter::heard(std::string_view bytes) {
    std::vector<MatlabSaid> said;
    stream_.feed(bytes, &said);
    for (const MatlabSaid& e : said) {
        switch (e.kind) {
            case MatlabSaid::kPrompt: {
                at_prompt_ = true;
                debugging_ = e.stopped;
                if (std::optional<Job> j = std::move(current_)) {
                    current_.reset();
                    // (Something evaluated that has not ended: a breakpoint in
                    // what it calls. The program is somewhere else now.)
                    const bool inside = e.stopped && !j->id.empty() && !j->over;
                    if (inside && j->error.empty()) j->error = "stopped in it: it ends once the program goes on";
                    if (j->done) j->done(e.stopped, j->text, j->error);
                    if (inside && !ended_) {
                        output(octave_ ? without_stops(j->text, stop_code_) : j->text, "stdout");
                        reason_ = "breakpoint";
                        since_ = j->text;
                        refs_.clear();
                        frame_ = 1;
                        stopped_or_ended(true);
                    }
                }
                pump();
                break;
            }
            case MatlabSaid::kText:
                if (current_ && current_->ours) current_->text += e.text;
                else {
                    since_ += e.text;
                    if (since_.size() > 16384) since_.erase(0, since_.size() - 16384);
                    output(octave_ ? without_stops(e.text, stop_code_) : e.text, ran_ ? "stdout" : "console");
                }
                break;
            case MatlabSaid::kError:
                if (current_ && current_->ours) current_->error += e.text;
                else {
                    since_ += "Error " + e.text;
                    output(e.text + "\n", "stderr");
                }
                break;
            case MatlabSaid::kEnd:
                if (current_ && current_->id == e.id) current_->over = true;
                break;
            case MatlabSaid::kFigure:
                if (!(current_ && current_->ours)) output("(a figure: " + e.text + ")\n", "console");
                break;
            default: break;
        }
    }
}

bool Adapter::start(const json::Value& args, std::string* why) {
    std::string program(args["program"].str());
    if (program.empty()) program = "matlab";
    octave_ = std::string_view(program).substr(program.rfind('/') + 1).starts_with("octave");
    stream_ = MatlabStream(octave_);
    statement_ = std::string(args["statement"].str());
    std::string cwd(args["cwd"].str());
    if (cwd.empty()) {
        char b[4096];
        if (::getcwd(b, sizeof b)) cwd = b;
    }
    dir_ = cache_dir() + "/matlab/dap-" + std::to_string(::getpid());
    std::string err;
    if (!fs_mkdirs(dir_, &err)) return *why = "cannot make " + dir_ + ": " + err, false;
    if (!fs_write(dir_ + "/blit_session.m", matlab_session_helper(), &err)) return *why = "cannot write " + dir_ + "/blit_session.m: " + err, false;
    // (The program's environment: the run configuration's, and blit_session on MATLAB's path.)
    if (const json::Value env = args["env"]; env.is_object()) {
        for (const json::Value m : env)
            if (const auto w = json::word_of(m)) ::setenv(std::string(m.key()).c_str(), w->c_str(), 1);
    } else if (env.is_array()) {
        for (size_t i = 0; i < env.size(); ++i) {
            const std::string e(env.at(i).str());
            if (const size_t eq = e.find('='); eq != std::string::npos) ::setenv(e.substr(0, eq).c_str(), e.substr(eq + 1).c_str(), 1);
        }
    }
    const char* had = std::getenv("MATLABPATH");
    ::setenv("MATLABPATH", (dir_ + (had && *had ? ":" + std::string(had) : std::string())).c_str(), 1);
    const std::string session = "blit_session('start', " + matlab_quote(dir_) + ", " + std::to_string(::getpid()) + ")";
    ProcessSpec spec;
    spec.argv = {"/bin/sh", "-c", "cd \"$2\" && exec \"$0\" -nodesktop -nosplash -r \"$1\"", program, session, cwd};
    if (octave_) {
        const std::string helpers = cache_dir() + "/matlab/octave";
        if (!octave_helpers_write(helpers, &err)) return *why = "cannot write Octave's helpers: " + err, false;
        spec.argv = octave_session_argv(program, helpers, dir_, ::getpid());
        spec.cwd = cwd;
    }
    spec.in = spec.out = Stdio::kPipe, spec.err = Stdio::kOut;
    Process p;
    if (std::string e; !process_start(spec, &p, &e)) return *why = std::string("cannot start ") + name() + ": " + e, false;
    pid_ = p.pid;
    to_ = p.in;
    from_ = p.out;
    return true;
}

void Adapter::quit() {
    quitting_ = true;
    if (to_ >= 0) {
        if (debugging_) write_all(to_, "dbquit\n");
        else if (current_ && pid_ > 0) ::kill(pid_, SIGINT);
        write_all(to_, "exit\n");
        ::close(to_);
        to_ = -1;
    }
    if (pid_ > 0) {
        for (int i = 0; i < 40; ++i) {
            if (::waitpid(pid_, nullptr, WNOHANG) == pid_) {
                pid_ = 0;
                break;
            }
            ::usleep(50'000);
        }
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            ::waitpid(pid_, nullptr, 0);
            pid_ = 0;
        }
    }
    for (const FsEntry& e : fs_list(dir_)) std::remove((dir_ + "/" + e.name).c_str());
    ::rmdir(dir_.c_str());
}

void Adapter::request(const json::Value& req) {
    const std::string cmd(req["command"].str());
    const json::Value args = req["arguments"];
    if (cmd == "initialize") {
        respond(req, true,
                "{\"supportsConfigurationDoneRequest\":true,\"supportsConditionalBreakpoints\":true,\"supportsHitConditionalBreakpoints\":true,\"supportsLogPoints\":true,"
                "\"supportsEvaluateForHovers\":true,\"supportsTerminateRequest\":true,"
                "\"exceptionBreakpointFilters\":[{\"filter\":\"error\",\"label\":\"Errors\",\"default\":true},{\"filter\":\"caught\",\"label\":\"Caught errors\"},"
                "{\"filter\":\"warning\",\"label\":\"Warnings\"},{\"filter\":\"naninf\",\"label\":\"NaN or Inf\"}]}");
        event("initialized");
    } else if (cmd == "launch") {
        std::string why;
        if (!start(args, &why)) return respond(req, false, {}, why);
        respond(req, true);
    } else if (cmd == "setBreakpoints") {
        const std::string path(args["source"]["path"].str());
        std::string body = "{\"breakpoints\":[";
        if (!path.ends_with(".m")) {  // (another language's: not MATLAB's)
            const json::Value bps = args["breakpoints"];
            for (size_t i = 0; i < bps.size(); ++i) body += std::string(i ? "," : "") + "{\"verified\":false,\"message\":\"not a MATLAB file\"}";
            return respond(req, true, body + "]}");
        }
        push({(octave_ ? "blit_session('dbclear', " : "dbclear('in', ") + matlab_quote(path) + ");\n", {}, true, {}, {}, {}});
        // Each one's dbstop, what MATLAB said against it (why it is not
        // set), then the lines dbstatus says it has: the answer once all
        // are in, each on the line MATLAB put it (a line with no code: the
        // next that has some).
        struct Set {
            std::vector<i64> lines;
            std::vector<std::string> why;
        };
        auto set = std::make_shared<Set>();
        const json::Value bps = args["breakpoints"];
        const i64 gen = ++break_gen_;
        for (size_t i = 0; i < bps.size(); ++i) {
            const json::Value b = bps.at(i);
            const i64 line = b["line"].integer();
            set->lines.push_back(line);
            set->why.emplace_back();
            std::string test(b["condition"].str());
            auto also = [&](const std::string& more) { test = test.empty() ? more : "(" + test + ") && " + more; };
            if (const std::string hits(b["hitCondition"].str()); !hits.empty()) {
                if (!std::ranges::all_of(hits, [](char c) { return c >= '0' && c <= '9'; }) || hits.size() > 9 || std::atoll(hits.c_str()) < 1) {
                    set->why.back() = "MATLAB's hit count is a number: it stops from that hit on";
                    continue;
                }
                also("blit_session('hit', '" + std::to_string(gen) + ":" + std::to_string(line) + "', " + hits + ")");
            }
            if (std::string log(b["logMessage"].str()); !log.empty()) {
                while (!log.empty() && (log.back() == '\n' || log.back() == '\r')) log.pop_back();
                std::ranges::replace(log, '\n', ' ');
                also("blit_session('log', " + matlab_quote(log) + ")");
            }
            push({octave_ ? "blit_session('dbstop', " + matlab_quote(path) + ", '" + std::to_string(line) + "', " + matlab_quote(test) + ");\n"
                          : "dbstop('in', " + matlab_quote(path) + ", 'at', '" + std::to_string(line) + "'" + (test.empty() ? std::string() : ", 'if', " + matlab_quote(test)) + ");\n", {}, true,
                  [set, i](bool, const std::string&, const std::string& error) {
                      std::string why = error;
                      while (!why.empty() && (why.back() == '\n' || why.back() == ' ')) why.pop_back();
                      if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);  // ("Error using dbstop", then why)
                      if (!error.empty()) set->why[i] = why.empty() ? std::string("MATLAB would not set it") : why;
                  },
                  {}, {}});
        }
        ask("breaks", {path}, [this, set, req_seq = req["seq"].integer()](const json::Doc& doc, const std::string& why) {
            std::vector<i64> have;
            for (const json::Value l : doc.root()["lines"]) have.push_back(l.integer());
            std::ranges::sort(have);
            std::string answer = "{\"breakpoints\":[";
            for (size_t i = 0; i < set->lines.size(); ++i) {
                answer += i ? "," : "";
                if (!set->why[i].empty()) {
                    answer += "{\"verified\":false,\"message\":" + jq(set->why[i]) + "}";
                    continue;
                }
                const auto at = std::ranges::lower_bound(have, set->lines[i]);
                if (!why.empty()) answer += "{\"verified\":true,\"line\":" + std::to_string(set->lines[i]) + "}";  // (dbstatus not answered: as asked)
                else if (at == have.end()) answer += "{\"verified\":false,\"message\":\"no code to stop at on this line or after it\"}";
                else answer += "{\"verified\":true,\"line\":" + std::to_string(*at) + "}";
            }
            json::Doc fake;
            fake.parse("{\"seq\":" + std::to_string(req_seq) + ",\"command\":\"setBreakpoints\"}");
            respond(fake.root(), true, answer + "]}");
        });
    } else if (cmd == "setExceptionBreakpoints") {
        std::vector<std::string> on;
        const json::Value f = args["filters"];
        for (size_t i = 0; i < f.size(); ++i) on.emplace_back(f.at(i).str());
        for (const char* id : {"error", "caught", "warning", "naninf"}) {
            const bool set = std::ranges::find(on, std::string(id)) != on.end();
            const std::string what = std::string(id) == "caught" ? "caught error" : id;
            if (octave_ && what == "naninf") {
                if (set) output("Octave has no stop at NaN or Inf\n", "console");
                continue;
            }
            push({std::string(set ? "dbstop" : "dbclear") + " if " + what + "\n", {}, true, {}, {}, {}});
        }
        respond(req, true);
    } else if (cmd == "configurationDone") {
        respond(req, true);
        ran_ = true;
        std::string err;
        (void)fs_write(dir_ + "/run.m", statement_, &err);  // (not written: MATLAB says it cannot find it, in the console)
        std::string line = matlab_eval_line("run", true);
        line.pop_back();  // (its newline: go's)
        go(line, "breakpoint");
    } else if (cmd == "threads") {
        respond(req, true, "{\"threads\":[{\"id\":1,\"name\":\"" + std::string(name()) + "\"}]}");
    } else if (cmd == "stackTrace") {
        if (!debugging_) return respond(req, true, "{\"stackFrames\":[],\"totalFrames\":0}");
        ask("stack", {}, [this, req_seq = req["seq"].integer()](const json::Doc& doc, const std::string& why) {
            json::Doc fake;
            fake.parse("{\"seq\":" + std::to_string(req_seq) + ",\"command\":\"stackTrace\"}");
            if (!why.empty()) return respond(fake.root(), false, {}, why);
            const json::Value frames = doc.root()["frames"];
            std::string body = "{\"stackFrames\":[";
            for (size_t i = 0; i < frames.size(); ++i) {
                const json::Value f = frames.at(i);
                const std::string file(f["file"].str());
                body += std::string(i ? "," : "") + "{\"id\":" + std::to_string(i + 1) + ",\"name\":" + jq(f["name"].str()) + ",\"line\":" + std::to_string(f["line"].integer()) +
                        ",\"column\":1" + (file.empty() ? std::string() : ",\"source\":{\"name\":" + jq(file.substr(file.find_last_of('/') + 1)) + ",\"path\":" + jq(file) + "}") + "}";
            }
            respond(fake.root(), true, body + "],\"totalFrames\":" + std::to_string(frames.size()) + "}");
        });
    } else if (cmd == "scopes") {
        const i64 f = args["frameId"].integer(1);
        respond(req, true, "{\"scopes\":[{\"name\":\"Workspace\",\"presentationHint\":\"locals\",\"variablesReference\":" + std::to_string(1000 + f) + ",\"expensive\":false}]}");
    } else if (cmd == "variables") {
        const i64 ref = args["variablesReference"].integer();
        const i64 seq = req["seq"].integer();
        auto answer = [this, seq](const std::string& body, const std::string& why) {
            json::Doc r;
            r.parse("{\"seq\":" + std::to_string(seq) + ",\"command\":\"variables\"}");
            respond(r.root(), why.empty(), why.empty() ? body : std::string(), why);
        };
        auto kid = [this](const std::string& expr, const std::string& cls) {
            if (cls != "struct" && cls != "cell" && !cls.ends_with("table")) return i64{0};
            refs_[next_ref_] = expr;
            return next_ref_++;
        };
        if (ref > 1000 && ref < 100000) {
            go_frame(ref - 1000);
            ask("vars", {}, [answer, kid](const json::Doc& doc, const std::string& why) {
                if (!why.empty()) return answer({}, why);
                std::string body = "{\"variables\":[";
                bool first = true;
                auto one = [&](json::Value v) {
                    const std::string name(v["name"].str()), cls(v["class"].str()), size(v["size"].str()), glance(v["value"].str());
                    body += std::string(first ? "" : ",") + "{\"name\":" + jq(name) + ",\"value\":" + jq(glance.empty() ? "[" + size + " " + cls + "]" : glance) + ",\"type\":" + jq(cls) +
                            ",\"variablesReference\":" + std::to_string(kid(name, cls)) + "}";
                    first = false;
                };
                if (doc.root().is_object()) one(doc.root());
                else
                    for (size_t i = 0; i < doc.root().size(); ++i) one(doc.root().at(i));
                answer(body + "]}", {});
            });
        } else if (const auto it = refs_.find(ref); it != refs_.end()) {
            ask("children", {it->second}, [answer, kid](const json::Doc& doc, const std::string& why) {
                if (!why.empty()) return answer({}, why);
                std::string body = "{\"variables\":[";
                bool first = true;
                auto one = [&](json::Value v) {
                    const std::string name(v["name"].str()), cls(v["class"].str()), size(v["size"].str()), glance(v["value"].str()), expr(v["expr"].str());
                    body += std::string(first ? "" : ",") + "{\"name\":" + jq(name) + ",\"value\":" + jq(glance.empty() ? "[" + size + " " + cls + "]" : glance) + ",\"type\":" + jq(cls) +
                            ",\"variablesReference\":" + std::to_string(kid(expr, cls)) + "}";
                    first = false;
                };
                if (doc.root().is_object()) one(doc.root());
                else
                    for (size_t i = 0; i < doc.root().size(); ++i) one(doc.root().at(i));
                answer(body + "]}", {});
            });
        } else {
            respond(req, true, "{\"variables\":[]}");
        }
    } else if (cmd == "evaluate") {
        const std::string expr(args["expression"].str());
        if (args["frameId"].integer() > 0) go_frame(args["frameId"].integer());
        const i64 seq = req["seq"].integer();
        eval(expr, true, [this, seq](bool, const std::string& text, const std::string& error) {
            json::Doc r;
            r.parse("{\"seq\":" + std::to_string(seq) + ",\"command\":\"evaluate\"}");
            if (!error.empty()) return respond(r.root(), false, {}, value_of(error));
            respond(r.root(), true, "{\"result\":" + jq(value_of(text)) + ",\"variablesReference\":0}");
        });
    } else if (cmd == "continue" || cmd == "next" || cmd == "stepIn" || cmd == "stepOut") {
        if (!debugging_) return respond(req, false, {}, std::string(name()) + " is not stopped");
        respond(req, true, cmd == "continue" ? "{\"allThreadsContinued\":true}" : std::string());
        go(cmd == "continue" ? "dbcont" : cmd == "next" ? "dbstep" : cmd == "stepIn" ? "dbstep in" : "dbstep out", cmd == "continue" ? "breakpoint" : "step");
    } else if (cmd == "pause") {
        respond(req, false, {}, "MATLAB cannot pause what runs (Ctrl+C would end it): set a breakpoint instead");
    } else if (cmd == "disconnect" || cmd == "terminate") {
        quit();
        respond(req, true);
        if (!ended_) {
            ended_ = true;
            event("terminated");
        }
        if (cmd == "disconnect") std::exit(0);
    } else {
        respond(req, false, {}, "not supported by MATLAB's adapter: " + cmd);
    }
}

int Adapter::run() {
    ::signal(SIGPIPE, SIG_IGN);
    for (;;) {
        pollfd p[2] = {{0, POLLIN, 0}, {from_, POLLIN, 0}};
        const int n = ::poll(p, from_ >= 0 ? 2 : 1, 200);
        if (n < 0 && errno != EINTR) return 1;
        if (p[0].revents & (POLLIN | POLLHUP)) {
            char b[65536];
            const ssize_t k = ::read(0, b, sizeof b);
            if (k <= 0) {
                quit();
                return 0;
            }
            in_.append(b, static_cast<size_t>(k));
            for (;;) {
                const size_t head = in_.find("\r\n\r\n");
                if (head == std::string::npos) break;
                const size_t cl = in_.find("Content-Length:");
                if (cl == std::string::npos || cl > head) {
                    in_.erase(0, head + 4);
                    continue;
                }
                const size_t len = std::strtoull(in_.c_str() + cl + 15, nullptr, 10);
                if (in_.size() < head + 4 + len) break;
                json::Doc doc;
                const bool ok = doc.parse(in_.substr(head + 4, len));
                in_.erase(0, head + 4 + len);
                if (ok) request(doc.root());
            }
        }
        if (from_ >= 0 && (p[1].revents & (POLLIN | POLLHUP))) {
            char b[65536];
            const ssize_t k = ::read(from_, b, sizeof b);
            if (k <= 0) {
                ::close(from_);
                from_ = -1;
                if (!quitting_) {
                    output(std::string(name()) + " has ended\n", "console");
                    if (!ended_) {
                        ended_ = true;
                        event("exited", "{\"exitCode\":1}");
                        event("terminated");
                    }
                }
            } else {
                heard(std::string_view(b, static_cast<size_t>(k)));
            }
        }
        // (Its first prompt not seen, but ready: at it all the same.)
        if (!at_prompt_ && !current_ && !ran_ && from_ >= 0 && !dir_.empty() && fs_kind(dir_ + "/ready") == 1) {
            const auto now = std::chrono::steady_clock::now();
            if (ready_at_ == std::chrono::steady_clock::time_point{}) ready_at_ = now;
            else if (now - ready_at_ > std::chrono::seconds(3)) {
                at_prompt_ = true;
                pump();
            }
        }
    }
}

}  // namespace

int matlab_dap_main() {
    Adapter a;
    return a.run();
}

}  // namespace blit
