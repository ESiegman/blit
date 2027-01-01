// The wave tab's scripted rows answered. A translator in Python runs once
// for all the values asked, on a worker (the runner is wavescript.cpp's
// kWavePython, its values on standard input); one in Lua
// (blit.waves.translator) on the main thread, a few milliseconds at each
// look, so that a long one holds nothing up. A model is run the same way in
// Python, or by MATLAB (else Octave) with its samples in a file; a file of
// numbers and a simulator's log are read, and a run is compared with the one
// kept (wavecompare.hpp), on a worker. On a project on another machine
// the scripts run there, with its Python and its MATLAB.
//
// A script inside a project that is not trusted is not run as a dump is
// opened; asked for by hand, the folder's trust is asked first.
#include "appwavescript.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

#include "build.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "luavalues.hpp"
#include "matlab.hpp"
#include "paths.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "toolchains.hpp"
#include "trust.hpp"
#include "vfs.hpp"
#include "wake.hpp"
#include "wavecompare.hpp"
#include "waveline.hpp"
#include "waveview.hpp"

namespace blit {

namespace {

constexpr int kRunMs = 600'000;         // a script's, at most
constexpr u64 kMostLog = 256ull << 20;  // a log's bytes read
constexpr float kLuaMs = 8;             // Lua's at each look

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

// "timing run": the output kept of the run that wrote the dump, beside the
// dump's view; another machine's dump's here, with blit's own state (its
// terminal is here).
std::string run_log_of(const WaveLinePlace& at) {
    if (is_remote(at.root)) {
        const u64 h = fnv1a(at.dump);  // (of the whole path)
        return blit_state_dir() + "/waves/" + leaf(at.dump) + "-" + std::to_string(h) + ".timing.log";
    }
    const std::string view = wave_view_path(at.root, at.dump);
    return view.substr(0, view.size() - 5) + ".timing.log";  // (.json)
}

std::string user_translators(ScriptAccess& scripts) { return parent_of(scripts.init_path()) + "/translators"; }

// A bare name ("riscv"): one of Lua's, else a file of the folders of translators.
bool bare(const std::string& file) { return file.find('/') == std::string::npos && file.find('.') == std::string::npos; }

// The file a line names.
std::string file_of(const WaveLine& l, const WaveLinePlace& at, ScriptAccess& scripts) {
    const std::string file = l.kind == WaveLine::kTiming ? l.what : l.file();
    if (l.kind == WaveLine::kTiming && file == "run") return run_log_of(at);
    if (l.kind == WaveLine::kTranslate && bare(file)) {
        const std::string own = at.root + "/.blit/translators/" + file + ".py", users = user_translators(scripts) + "/" + file + ".py";
        return is_remote(at.root) || fs_kind(own) == 1 || fs_kind(users) != 1 ? own : users;
    }
    if (file.starts_with('/')) {
        std::string host, there;
        return split_remote(at.root, &host, &there) ? at.root.substr(0, at.root.size() - there.size()) + file : file;
    }
    if (file.starts_with("~/") && !is_remote(at.root)) return from_tilde(file);
    return at.root + "/" + file;
}

const ScriptUi::WaveTranslator* lua_one(ScriptAccess& scripts, const WaveLine& l) {
    const ScriptUi* s = scripts.script_ui();
    if (!s || !s->L || l.kind != WaveLine::kTranslate) return nullptr;
    const auto it = std::ranges::find(s->wave_translators, l.what, &ScriptUi::WaveTranslator::name);
    return it == s->wave_translators.end() ? nullptr : &*it;
}

void answered(const std::shared_ptr<WaveLineJob>& job) {
    job->done = true;
    post_wake(Wake::kWave);
}
void failed(const std::shared_ptr<WaveLineJob>& job, std::string why) {
    job->answer.why = std::move(why);
    answered(job);
}

// The last line a program said that is not blank, which is where Python, MATLAB and Octave say what went wrong.
std::string last_line(std::string_view said) {
    said = str_trim(said, kIsSpace);
    return std::string(str_trim(said.substr(said.rfind('\n') == std::string_view::npos ? 0 : said.rfind('\n') + 1), kIsSpace));
}

// A name no other of its questions has, for its files.
std::string own_name(const char* what) {
    static std::atomic<u64> n{0};
    return std::string(what) + std::to_string(::getpid()) + "-" + std::to_string(++n);
}

// A program run where the project is, `input` given it: false, and why.
bool run(const std::string& root, const std::vector<std::string>& argv, const std::string& input, std::string* out, std::string* why, std::stop_token stop) {
    std::string err;
    int rc = 0;
    if (std::string host, there; split_remote(root, &host, &there)) {
        // (Its input and what it says as errors in files there: fs_run gives a program none.)
        const std::string prefix = root.substr(0, root.size() - there.size()), dir = project_state(root, "waves"), at = dir + "/" + own_name("ask-");
        if (!fs_mkdirs(dir, why) || !fs_write(at, input, why)) return false;
        std::string cmd;
        for (const std::string& a : argv) cmd += sh_quote(a) + " ";
        const std::string file = sh_quote(at.substr(prefix.size())), errs = sh_quote(at.substr(prefix.size()) + ".err");
        rc = fs_run(root, cmd + "<" + file + " 2>" + errs, out, kRunMs, stop) ? 0 : 1;
        fs_read(at + ".err", &err);
        std::string none;
        (void)fs_run(root, "rm -f " + file + " " + errs, &none);
    } else {
        ProcessSpec spec;
        spec.argv = argv;
        spec.cwd = root;
        spec.in = spec.err = Stdio::kPipe;
        rc = process_run(spec, out, kRunMs, stop, input, &err);
    }
    if (rc == 0) return true;
    if (stop.stop_requested()) return *why = "stopped", false;
    const std::string said = last_line(err.empty() ? *out : err);
    if (rc == kProcessFailed) *why = argv[0] + " could not be started: " + std::strerror(errno);
    else if (rc == kProcessKilled) *why = "it took more than " + std::to_string(kRunMs / 60'000) + " minutes, and was stopped";
    else *why = !said.empty() ? said : rc > 0 ? "it ended with status " + std::to_string(rc) : std::string("it ended");
    return false;
}

// A MATLAB model: its samples in a file, its function called on them, what it gives read back.
void run_matlab(const WaveLineJob& job, const std::string& root, const std::string& file, WaveScriptAnswer* a, std::stop_token stop) {
    std::string text;
    if (!fs_read(file, &text)) return void(a->why = file + " could not be read");
    if (!wave_m_function(text)) return void(a->why = leaf(file) + " is a script, not a function: the model has to be a function of its inputs");
    std::string host, there, program;
    const bool remote = split_remote(root, &host, &there);
    const std::string prefix = remote ? root.substr(0, root.size() - there.size()) : std::string();
    if (remote) {
        fs_run(root, "command -v matlab || command -v octave-cli || command -v octave", &program);
        program = last_line(program);
    } else {
        program = matlab_program();
        if (program.empty()) program = octave_program();
    }
    if (program.empty()) return void(a->why = leaf(file) + " needs MATLAB or Octave, and neither is installed " + (remote ? "there" : "here"));
    const std::string dir = (remote ? project_state(root, "waves") : cache_dir()) + "/" + own_name("model-");
    const std::string in = dir + "/in.txt", out = dir + "/out.txt";
    std::string why, said;
    if (!fs_mkdirs(dir, &why) || !fs_write(in, wave_model_columns(job.ask.inputs), &why)) return void(a->why = why);
    const std::string stmt = wave_model_statement(file.substr(prefix.size()), job.ask.inputs.size(), in.substr(prefix.size()), out.substr(prefix.size()));
    const bool octave = leaf(program).starts_with("octave");
    if (!run(root, {program, octave ? "--eval" : "-batch", stmt}, {}, &said, &why, stop)) a->why = why;
    else if (!fs_read(out, &text, 256u << 20) || !wave_model_numbers(text, "out.txt", {}, 64, &a->samples, &why)) a->why = leaf(file) + " gave no samples";
    if (remote) (void)fs_run(root, "rm -rf " + sh_quote(dir.substr(prefix.size())), &said);
    else ::unlink(in.c_str()), ::unlink(out.c_str()), ::rmdir(dir.c_str());
}

}  // namespace

u64 WaveScriptFeature::stamp(const WaveLine& l, const WaveLinePlace& at) {
    if (const ScriptUi::WaveTranslator* t = lua_one(scripts_, l)) return t->id << 1 | 1;
    const std::string file = file_of(l, at, scripts_);
    if (is_remote(file)) return 1;  // (another machine's is not asked at every look: "run the tab's scripts and models again")
    struct stat st{};
    if (::stat(file.c_str(), &st) != 0) return 0;
    const u64 when = static_cast<u64>(mtime_ns(st));
    const bool held = l.kind != WaveLine::kTiming && file.starts_with(at.root + "/") && folder_held_back(at.root);  // (trusted since: asked again)
    return (fnv1a_step(fnv1a_step(fnv1a_step(kFnvStart, when), static_cast<u64>(st.st_size)), static_cast<u64>(st.st_ino)) << 2) | (held ? 2 : 0) | 1;
}

std::vector<WaveLineChoice> WaveScriptFeature::choices(const WaveLine& like, const WaveLinePlace& at) {
    std::vector<WaveLineChoice> out;
    const bool here = !is_remote(at.root);
    const auto rel = [&](const std::string& path) { return path.starts_with(at.root + "/") ? path.substr(at.root.size() + 1) : path; };
    if (like.kind == WaveLine::kTranslate) {
        if (const ScriptUi* s = scripts_.script_ui())
            for (const ScriptUi::WaveTranslator& t : s->wave_translators) out.push_back({t.name + "  Lua" + (t.owner.empty() ? "" : ", " + t.owner), t.name});
        for (const auto& [dir, said] : {std::pair{at.root + "/.blit/translators", "this project's"}, {user_translators(scripts_), "yours"}}) {
            if (is_remote(dir)) continue;
            for (const FsEntry& e : fs_list(dir)) {
                if (e.dir || !e.name.ends_with(".py")) continue;
                const std::string name = e.name.substr(0, e.name.size() - 3);
                if (std::ranges::find(out, name, &WaveLineChoice::what) == out.end()) out.push_back({name + "  Python, " + said, name});
            }
        }
        if (here) out.push_back({"A new translator in Python\xE2\x80\xA6", {}});
        return out;
    }
    if (like.kind == WaveLine::kTiming) {
        if (fs_kind(run_log_of(at)) == 1) out.push_back({"The last run's output", "run"});
        if (here)
            for (const std::string& f : files_under(at.root, {".log", ".plg", "transcript"}, 4, 1000)) out.push_back({rel(f), rel(f)});
        return out;
    }
    if (!here) return out;
    // (Models: those a name says it of first.)
    std::vector<std::string> named, rest;
    for (const std::string& f : files_under(at.root, {".py", ".m", ".txt", ".csv", ".dat", ".hex"}, 4, 4000)) {
        const std::string r = rel(f);
        if (r.find("site-packages/") != std::string::npos) continue;
        const bool said = std::ranges::any_of(std::initializer_list<std::string_view>{"model", "golden", "expected", "reference"}, [&](std::string_view w) { return r.find(w) != std::string::npos; });
        if (said) named.push_back(r);
        else if (wave_model_kind(r) != WaveModelKind::kNumbers) rest.push_back(r);
    }
    for (const std::vector<std::string>* l : {&named, &rest})
        for (const std::string& f : *l) out.push_back({f, f});
    return out;
}

bool WaveScriptFeature::make(const std::string& name, const WaveLinePlace& at, std::string* what, std::string* why) {
    if (name.empty() || !std::ranges::all_of(name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }) || std::isdigit(static_cast<unsigned char>(name[0])))
        return *why = "a translator's name is letters, digits and _", false;
    // (In the project, if the dump is in one; else with the user's own.)
    const std::string* folder = workspace_.open_folder();
    const bool project = folder && *folder == at.root;
    const std::string dir = project ? at.root + "/.blit/translators" : user_translators(scripts_), path = dir + "/" + name + ".py";
    if (fs_kind(path) != 0) return *why = path + " is there already", false;
    if (!fs_mkdirs(dir, why) || !fs_write(path, wave_translator_example(), why)) return false;
    *what = name;
    status_.notify("Made " + (project ? ".blit/translators/" + name + ".py" : path) + ": what it says is run again each time it is saved");
    return true;
}

bool WaveScriptFeature::keep_log(const WaveLinePlace& at, const std::string& text, bool anyway, bool* any) {
    *any = !timing_violations(text).empty();
    if (!*any && !anyway) return false;
    const std::string path = run_log_of(at);
    std::string why;
    if (fs_mkdirs(parent_of(path), &why) && fs_write(path, text, &why)) return true;
    status_.notify("The run's timing violations were not kept: " + why, 1);
    return false;
}

void WaveScriptFeature::ask(std::shared_ptr<WaveLineJob> job) {
    waiting_.push_back({std::move(job)});
    post_wake(Wake::kWave);
}

void WaveScriptFeature::tick() {
    while (!waiting_.empty()) {
        const Asked a = std::move(waiting_.front());  // (out of the queue first: a question asked turns the main loop)
        waiting_.pop_front();
        if (!a.job->stop.stop_requested()) begin(a.job, a.python);
    }
    lua_step();
}

void WaveScriptFeature::begin(const std::shared_ptr<WaveLineJob>& job, bool python_sought) {
    const WaveLine& l = job->ask.line;
    if (lua_one(scripts_, l)) return void(lua_.push_back({job}));
    if (l.kind == WaveLine::kRun) {
        tasks_.job([job](std::stop_token closing) -> std::function<void()> {
            const std::stop_callback with(closing, [job] { job->stop.request_stop(); });
            auto c = std::make_shared<WaveRunCompared>();
            if (wave_run_compare(*job->wave, *job->kept, job->kept_name, job->ask.line, c.get(), &job->answer.why, job->stop.get_token())) job->answer.compared = std::move(c);
            answered(job);
            return {};
        });
        return;
    }
    const std::string root = job->place.root, file = file_of(l, job->place, scripts_);
    const WaveModelKind kind = l.kind == WaveLine::kModel ? wave_model_kind(file) : WaveModelKind::kNone;
    if (l.kind == WaveLine::kModel && kind == WaveModelKind::kNone) return failed(job, leaf(file) + " is no model: a .py or .m function, or a .txt, .csv or .hex of numbers");
    const bool runs = l.kind == WaveLine::kTranslate || kind == WaveModelKind::kPython || kind == WaveModelKind::kMatlab;
    if (!is_remote(file) && fs_kind(file) != 1) {
        const bool name = l.kind == WaveLine::kTranslate && bare(l.file());
        return failed(job, name ? "no translator " + l.what + " (.blit/translators/" + l.file() + ".py, or blit.waves.translator in Lua)" : l.file() + " is not there");
    }
    // (What is inside the project is the project's; a script of the user's own is run.)
    if (runs && file.starts_with(root + "/") && folder_held_back(root)) {
        BuildTask t;
        t.name = leaf(file);
        t.cmd = file.substr(root.size() + 1) + ", for the wave tab";
        t.kind = "script";
        t.foreign = true;
        if (!job->by_hand || !build_.trusted_for(root, t)) return failed(job, "not run: this folder is not trusted (\"Trust this folder\")");
    }
    std::string python;
    if (runs && kind != WaveModelKind::kMatlab) {
        python = python_.python_for(root);
        if (python.empty() && !python_sought) return python_.python_when(root, [this, job] {
            waiting_.push_back({job, true});
            post_wake(Wake::kWave);
        });
        if (python.empty()) return failed(job, "no Python was found for this project (\"Choose the project's Python\")");
    }
    auto work = [job, root, file, kind, python, l](std::stop_token closing) -> std::function<void()> {
        const std::stop_callback with(closing, [job] { job->stop.request_stop(); });
        const std::stop_token stop = job->stop.get_token();
        WaveScriptAnswer a;
        std::string out;
        if (l.kind == WaveLine::kTiming) {
            if (!fs_read(file, &out, kMostLog)) a.why = l.what + " could not be read (or is larger than " + std::to_string(kMostLog >> 20) + " MB)";
            else a.violations = std::make_shared<const std::vector<TimingViolation>>(timing_violations(out));
        } else if (kind == WaveModelKind::kNumbers) {
            if (!fs_read(file, &out, kMostLog)) a.why = l.what + " could not be read (or is larger than " + std::to_string(kMostLog >> 20) + " MB)";
            else wave_model_numbers(out, file, job->ask.format, job->ask.width, &a.samples, &a.why);
        } else if (kind == WaveModelKind::kMatlab) {
            run_matlab(*job, root, file, &a, stop);
        } else {
            std::string host, there;
            const std::string path = split_remote(file, &host, &there) ? there : file;
            // (What went wrong in the script it says itself, and ends well.)
            if (run(root, {python, "-c", std::string(kWavePython), path, l.function()}, wave_python_input(job->ask), &out, &a.why, stop)) wave_python_output(out, job->ask, &a);
        }
        job->answer = std::move(a);
        answered(job);
        return {};
    };
    if (is_remote(file)) {
        if (!tasks_.remote_errand(std::move(work))) failed(job, "this blit reaches no other machine");
    } else {
        tasks_.job(std::move(work));
    }
}

// The first of Lua's, a few milliseconds of it: values given to blit.waves._run
// some at a time, which gives back what the function said of each.
void WaveScriptFeature::lua_step() {
    while (!lua_.empty() && lua_.front().job->stop.stop_requested()) lua_.pop_front();
    if (lua_.empty() || scripts_.script_ui()->held) return;  // (a script stopped by the debugger: once it goes on)
    InLua& q = lua_.front();
    const std::shared_ptr<WaveLineJob> job = q.job;
    WaveScriptAnswer& a = job->answer;
    const WaveScriptAsk& ask = job->ask;
    const auto over = [&](const std::string& why) {
        const size_t n = q.failed;
        lua_.pop_front();
        if (n > 1) a.warning += " (and " + std::to_string(n - 1) + (n == 2 ? " other value)" : " other values)");
        a.why = why;
        answered(job);
        if (!lua_.empty()) post_wake(Wake::kWave);
    };
    const ScriptUi::WaveTranslator* t = lua_one(scripts_, ask.line);
    if (!t) return over("no translator " + ask.line.what);
    lua_State* L = scripts_.script_ui()->L;
    const u64 began = now_ns();
    while (a.said.size() < ask.keys.size()) {
        const size_t from = a.said.size(), n = std::min<size_t>(256, ask.keys.size() - from);
        if (!lua_checkstack(L, 16) || !scripts_.script_lib("waves", "_run")) return over("Lua is not running");
        lua_rawgeti(L, LUA_REGISTRYINDEX, t->fn);
        lua_createtable(L, static_cast<int>(n), 0);
        for (size_t i = 0; i < n; ++i) {
            script::push_wave_key(L, ask.keys[from + i], t->takes_x);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i) + 1);
        }
        lua_pushinteger(L, static_cast<lua_Integer>(n));
        lua_createtable(L, static_cast<int>(ask.signals.size()), 0);
        for (size_t i = 0; i < ask.signals.size(); ++i) {
            lua_createtable(L, 0, 2);
            lua_pushlstring(L, ask.signals[i].name.data(), ask.signals[i].name.size());
            lua_setfield(L, -2, "name");
            lua_pushinteger(L, ask.signals[i].width);
            lua_setfield(L, -2, "width");
            lua_rawseti(L, -2, static_cast<lua_Integer>(i) + 1);
        }
        const std::string what = "the wave translator " + ask.line.what;
        if (!scripts_.script_call(4, 1, what.c_str())) return over("it failed: blit's messages say why");
        // (Text, a number, nothing, or a table: the error.)
        for (size_t i = 0; i < n; ++i) {
            WaveSaid s;
            lua_rawgeti(L, -1, static_cast<lua_Integer>(i) + 1);
            if (wave_key_unknown(ask.keys[from + i]) && !t->takes_x) {
                s.kind = WaveSaid::kText, s.text = "x";
            } else if (lua_type(L, -1) == LUA_TNUMBER) {
                s.kind = WaveSaid::kNumber, s.number = lua_tonumber(L, -1);
            } else if (lua_type(L, -1) == LUA_TSTRING) {
                s.kind = WaveSaid::kText, s.text = std::string(script::str_at(L, -1));
            } else if (lua_istable(L, -1)) {
                s.kind = WaveSaid::kText, s.text = "!error";
                lua_rawgeti(L, -1, 1);
                if (q.failed++ == 0) a.warning = std::string(script::str_at(L, -1));
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
            a.said.push_back(std::move(s));
        }
        lua_pop(L, 1);
        if (static_cast<float>(now_ns() - began) * 1e-6f > kLuaMs) break;
        t = lua_one(scripts_, ask.line);  // (what it ran may have taken it away)
        if (!t) return over("no translator " + ask.line.what);
    }
    if (a.said.size() == ask.keys.size()) return over({});
    post_wake(Wake::kWave);  // (the rest at the next look)
}

}  // namespace blit
