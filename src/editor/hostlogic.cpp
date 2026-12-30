#include "hostlogic.hpp"

#include <fcntl.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>

#include "elf.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "process.hpp"
#include "shell.hpp"
#include "simrun.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

void set_changed_at(const std::string& path, i64 ns) {
    timespec t[2] = {};
    t[0].tv_nsec = UTIME_OMIT;  // (read: as it was)
    t[1].tv_sec = static_cast<time_t>(ns / 1'000'000'000), t[1].tv_nsec = static_cast<long>(ns % 1'000'000'000);
    (void)::utimensat(AT_FDCWD, path.c_str(), t, 0);  // (else: made when it was done)
}

namespace fs = std::filesystem;

#if BLIT_HAS_EMBED
constexpr char kWire[] = {
#embed "hostlogic/blit_wire.h" suffix(, )
    0};
constexpr char kHostHeader[] = {
#embed "hostlogic/blit_host.h" suffix(, )
    0};
constexpr char kHost[] = {
#embed "hostlogic/blit_host.c" suffix(, )
    0};
constexpr char kBoardHeader[] = {
#embed "hostlogic/blit_board.h" suffix(, )
    0};
constexpr char kBoard[] = {
#embed "hostlogic/blit_board.c" suffix(, )
    0};
#else
constexpr char kWire[] = {
#include "embed/blit_wire.h.inc"
    0};
constexpr char kHostHeader[] = {
#include "embed/blit_host.h.inc"
    0};
constexpr char kHost[] = {
#include "embed/blit_host.c.inc"
    0};
constexpr char kBoardHeader[] = {
#include "embed/blit_board.h.inc"
    0};
constexpr char kBoard[] = {
#include "embed/blit_board.c.inc"
    0};
#endif

constexpr int kCompileMs = 10 * 60 * 1000;

bool is_cxx(const std::string& path) {
    const std::string e = fs::path(path).extension().string();
    return e == ".cpp" || e == ".cc" || e == ".cxx" || e == ".C" || e == ".hpp" || e == ".hh" || e == ".hxx";
}

std::string whole_path(const std::string& root, const std::string& p) {
    const fs::path path(p);
    return (path.is_absolute() ? path : fs::path(root) / path).lexically_normal().string();
}

// Written if it is not what is there; false with why if it could not be.
bool put_file(const std::string& path, const std::string& text, bool* changed, std::string* why) {
    std::string was;
    if (fs_kind(path) == 1 && fs_read(path, &was) && was == text) return true;
    *changed = true;
    return fs_write(path, text, why);
}

std::string joined(const std::vector<std::string>& argv) {
    std::string s;
    for (const std::string& a : argv) s += a + "\n";
    return s;
}

// The headers as they are to be included, by both sides: from the logic's
// include folder that has them, else by their names, their own folders added.
std::vector<std::string> includes_of(const std::string& root, const HostLogic& c, std::vector<std::string>* dirs) {
    std::vector<std::string> out;
    for (const std::string& h : c.headers) {
        const fs::path p = whole_path(root, h);
        std::string best;
        for (const std::string& d : *dirs) {
            const std::string rel = p.lexically_relative(d).string();
            if (!rel.empty() && !rel.starts_with("..") && (best.empty() || rel.size() < best.size())) best = rel;
        }
        if (best.empty()) best = p.filename().string(), dirs->push_back(p.parent_path().string());
        out.push_back(best);
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- .blit/hostlogic.json

bool host_link_read(std::string_view text, HostLink* out) {
    *out = {};
    if (text == "serial") return true;
    if (text == "probe") return out->kind = HostLink::kProbe, true;
    if (text.starts_with("serial:")) {
        text.remove_prefix(7);
        const size_t sp = text.find(' ');
        out->port = std::string(text.substr(0, sp));
        if (sp != std::string_view::npos) out->speed = std::string(text.substr(sp + 1));
        return !out->port.empty();
    }
    out->kind = HostLink::kProbe;
    return probe_server_named(text, &out->server, &out->end);
}

bool hostlogics_read(std::string_view text, HostLogics* out, std::string* why) {
    *out = {};
    json::Doc doc;
    if (!doc.parse(std::string(text))) return *why = "not JSON (at " + doc.error_where() + ")", false;
    const json::Value r = doc.root();
    out->active = std::string(r["active"].str());
    if (!r["configs"].is_array()) return *why = "no \"configs\" list", false;
    const auto list = [](json::Value v) {
        std::vector<std::string> o;
        if (v.is_string()) o.emplace_back(v.str());
        else if (v.is_array())
            for (const json::Value x : v)
                if (x.is_string()) o.emplace_back(x.str());
        return o;
    };
    const auto word = [](json::Value v, std::string* s) {
        if (!v.str().empty()) *s = std::string(v.str());
    };
    for (const json::Value j : r["configs"]) {
        HostLogic c;
        c.name = std::string(j["name"].str());
        if (c.name.empty()) return *why = "a configuration without its \"name\"", false;
        if (c.name.find('/') != std::string::npos || c.name.starts_with('.')) return *why = c.name + ": its name is a folder's: no / in it, no . before it", false;
        const json::Value l = j["logic"], h = j["hardware"];
        c.sources = list(l["sources"]), c.incdirs = list(l["incdirs"]), c.defines = list(l["defines"]);
        c.cflags = list(l["cflags"]), c.ldflags = list(l["ldflags"]), c.args = list(l["args"]);
        word(l["compiler"], &c.compiler), word(l["cxx"], &c.cxx), word(l["build"], &c.build), word(l["program"], &c.program);
        if (c.build.empty() == c.sources.empty()) return *why = c.name + ": the logic is its \"sources\", or a \"build\" command and the \"program\" it makes", false;
        if (!c.build.empty() && c.program.empty()) return *why = c.name + ": which \"program\" the logic's \"build\" makes is not said", false;
        c.headers = list(h["headers"]);
        if (c.headers.empty()) return *why = c.name + ": the \"hardware\" has no \"headers\" (those that declare the functions to call on the board)", false;
        word(h["board_files"], &c.board_files);
        const auto ms = [&](json::Value v, double* us, const std::string& of) {
            if (!v.exists()) return true;
            if (!v.is_number() || !(v.number() > 0)) return *why = c.name + ": " + of + "\"slow_ms\" is a number of milliseconds", false;
            return *us = v.number() * 1000, true;
        };
        if (!ms(h["slow_ms"], &c.limits.all_us, "")) return false;
        if (const json::Value v = h["answer_ms"]; v.exists()) {
            if (!v.is_number() || v.number() < 1 || v.number() > 3'600'000) return *why = c.name + ": \"answer_ms\" is a number of milliseconds", false;
            c.answer_ms = static_cast<int>(v.number());
        }
        for (const json::Value f : h["calls"]) {
            const std::string fn(f.key());
            if (f.is_string()) {
                if (f.str() != "here") return *why = c.name + ": " + fn + " is \"here\" (the logic has its own), or {\"PARAMETER\": \"out[6]\"}", false;
                c.said[fn].here = true;
                continue;
            }
            for (const json::Value p : f) {
                if (p.key() == "slow_ms") {
                    double us = 0;
                    if (!ms(p, &us, fn + "'s ")) return false;
                    c.limits.own_us[fn] = us;
                } else if (p.is_string()) {
                    c.said[fn].params[std::string(p.key())] = std::string(p.str());
                }
            }
        }
        word(j["link"], &c.link), word(j["board"], &c.board), word(j["elf"], &c.elf);
        if (HostLink k; !host_link_read(c.link, &k))
            return *why = c.name + ": its \"link\" is \"serial\", \"serial:/dev/ttyACM0 115200\", \"probe\", \"gdb:127.0.0.1:3333\" or \"openocd:127.0.0.1:6666\"", false;
        out->configs.push_back(std::move(c));
    }
    return true;
}

std::string hostlogics_text(const HostLogics& all) {
    std::string s = "{\n  \"active\": " + json::quoted(all.active) + ",\n  \"configs\": [";
    const auto list = [](const std::vector<std::string>& v) {
        std::string o = "[";
        for (const std::string& x : v) o += (o.size() > 1 ? ", " : "") + json::quoted(x);
        return o + "]";
    };
    const auto ms = [](double us) {
        json::Writer w;
        w.value(us / 1000);
        return w.out;
    };
    const HostLogic plain;
    bool first = true;
    for (const HostLogic& c : all.configs) {
        std::string l, h, more;
        const auto to = [](std::string* o, const char* key, const std::string& v) { *o += (o->empty() ? "" : ", ") + json::quoted(key) + ": " + v; };
        const auto lists = [&](const char* key, const std::vector<std::string>& v) {
            if (!v.empty()) to(&l, key, list(v));
        };
        const auto text = [&](std::string* o, const char* key, const std::string& v, const std::string& usual) {
            if (v != usual) to(o, key, json::quoted(v));
        };
        lists("sources", c.sources), lists("incdirs", c.incdirs), lists("defines", c.defines), lists("cflags", c.cflags), lists("ldflags", c.ldflags), lists("args", c.args);
        text(&l, "compiler", c.compiler, plain.compiler), text(&l, "cxx", c.cxx, plain.cxx), text(&l, "build", c.build, ""), text(&l, "program", c.program, "");
        to(&h, "headers", list(c.headers)), to(&h, "board_files", json::quoted(c.board_files)), to(&h, "slow_ms", ms(c.limits.all_us));
        if (c.answer_ms != plain.answer_ms) to(&h, "answer_ms", std::to_string(c.answer_ms));
        std::map<std::string, std::string> calls;
        for (const auto& [fn, said] : c.said) {
            if (said.here) calls[fn] = "\"here\"";
            else
                for (const auto& [p, way] : said.params) to(&calls[fn], p.c_str(), json::quoted(way));
        }
        for (const auto& [fn, us] : c.limits.own_us)
            if (std::string& o = calls[fn]; o != "\"here\"") to(&o, "slow_ms", ms(us));
        std::string said;
        for (const auto& [fn, o] : calls) said += (said.empty() ? "" : ",\n                  ") + json::quoted(fn) + ": " + (o == "\"here\"" ? o : "{ " + o + " }");
        text(&more, "board", c.board, ""), text(&more, "elf", c.elf, "");
        s += std::string(first ? "" : ",") + "\n    { \"name\": " + json::quoted(c.name) + ",\n      \"logic\": { " + l + " },\n      \"hardware\": { " + h +
             (said.empty() ? "" : ",\n        \"calls\": { " + said + " }") + " },\n      \"link\": " + json::quoted(c.link) + (more.empty() ? "" : ", " + more) + " }";
        first = false;
    }
    return s + (first ? "]\n}\n" : "\n  ]\n}\n");
}

std::string hostlogic_runs(const HostLogic& c) {
    const auto words = [](const std::vector<std::string>& v) {
        std::string out;
        for (const std::string& w : v) out += " " + sh_word(w);
        return out;
    };
    std::string out = !c.build.empty() ? c.build : c.compiler + (c.cxx == "c++" ? std::string() : ", " + c.cxx) + words(c.cflags) + words(c.ldflags) + ", on" + words(c.sources);
    if (!c.program.empty()) out += "\n" + c.program + words(c.args);
    return out;
}

const HostLogic* hostlogic_find(const HostLogics& all, std::string_view name) {
    const std::string_view want = name.empty() ? std::string_view(all.active) : name;
    for (const HostLogic& c : all.configs)
        if (c.name == want) return &c;
    return name.empty() && !all.configs.empty() ? &all.configs.front() : nullptr;
}

// ---------------------------------------------------------------- a build

std::string hostlogic_folder(const std::string& root, const HostLogic& c) { return root + "/.blit/hostlogic/" + c.name; }

std::vector<std::string> deps_read(std::string_view text) {
    std::vector<std::string> out;
    // (The target ends at the first colon with a space after it: a path may have one of its own.)
    size_t at = 0;
    while (at < text.size() && !(text[at] == ':' && (at + 1 == text.size() || std::isspace(static_cast<unsigned char>(text[at + 1]))))) ++at;
    std::string word;
    const auto end = [&] {
        if (!word.empty()) out.push_back(std::exchange(word, {}));
    };
    for (++at; at < text.size(); ++at) {
        const char c = text[at], next = at + 1 < text.size() ? text[at + 1] : '\0';
        if (c == '\\' && (next == '\n' || next == '\r')) {
            at += next == '\r' && at + 2 < text.size() && text[at + 2] == '\n' ? 2 : 1;
            end();
        } else if (c == '\\' && (next == ' ' || next == '#')) word += next, ++at;
        else if (c == '$' && next == '$') word += '$', ++at;
        else if (c == '\n') {
            end();
            break;  // (the first rule alone: -MP's others name no more)
        } else if (std::isspace(static_cast<unsigned char>(c))) end();
        else word += c;
    }
    end();
    return out;
}

std::string hostlogic_link_words(std::string_view output, const HwLayer& layer) {
    std::string s;
    const auto named = [&](const std::string& name, std::initializer_list<std::string_view> says) {
        for (size_t at = 0; at < output.size();) {
            const size_t end = std::min(output.find('\n', at), output.size());
            const std::string_view line = output.substr(at, end - at);
            at = end + 1;
            if (std::ranges::none_of(says, [&](std::string_view w) { return line.find(w) != std::string_view::npos; })) continue;
            for (size_t i = line.find(name); i != std::string_view::npos; i = line.find(name, i + 1)) {
                const auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
                const size_t after = i + name.size();
                // (A Mac's symbols have an underscore before them. With a dot after it, it is a file's.)
                if ((i == 0 || !part(line[i - 1]) || (line[i - 1] == '_' && (i == 1 || !part(line[i - 2])))) && (after >= line.size() || (!part(line[after]) && line[after] != '.'))) return true;
            }
        }
        return false;
    };
    const auto say = [&](const std::string& t) { s += (s.empty() ? "" : "; ") + t; };
    for (const HwFunction& f : layer.left_out)
        if (named(f.name, {"undefined", "unresolved", "referenced from", "\", referenced"})) say(f.name + " cannot be called on the board: " + f.why);
    for (const HwFunction& f : layer.calls)
        if (named(f.name, {"multiple definition", "duplicate symbol", "already defined"})) say("the logic has a " + f.name + " of its own: say \"" + f.name + "\": \"here\" under \"calls\"");
    if (named("main", {"undefined", "unresolved", "referenced from"}) && output.find("multiple") == std::string_view::npos)
        say("none of the logic's sources has a main(): add one that sets it up and runs it");
    return s;
}

std::vector<std::pair<std::string, std::string>> hostlogic_board_files(const HwLayer& layer, const std::vector<std::string>& include) {
    const bool cxx = std::ranges::any_of(include, is_cxx);
    return {{"blit_wire.h", kWire}, {"blit_board.h", kBoardHeader}, {"blit_board.c", kBoard}, {cxx ? "blit_board_calls.cpp" : "blit_board_calls.c", hw_board_source(layer, include)}};
}

namespace {

// What the parts of a build share.
struct Build {
    const std::string& root;
    const HostLogic& c;
    std::stop_token stop;
    std::string dir{};
    std::vector<std::string> include{}, flags{}, cc{}, cpp{};
    bool cxx = false;  // the headers are C++'s
    std::string why{};

    int run(const std::vector<std::string>& argv, std::string* out, std::string* err) {
        ProcessSpec p;
        p.argv = argv, p.cwd = root, p.group = true, p.err = err ? Stdio::kPipe : Stdio::kOut;
        const int st = process_run(std::move(p), out, kCompileMs, stop, {}, err);
        if (st == kProcessFailed) why = argv[0] + " could not be started";
        else if (st == kProcessKilled) why = stop.stop_requested() ? "stopped" : argv[0] + " took too long";
        else why.clear();
        return st;
    }

    // The hardware layer, as the logic's compiler reads its headers.
    bool layer(HostLogicBuild* b) {
        const auto fail = [&](const std::string& no) { return b->why = no, false; };
        dir = hostlogic_folder(root, c);
        if (!fs_mkdirs(dir + "/obj", &why)) return fail("cannot make " + dir + ": " + why);
        if (const std::string ignore = root + "/.blit/hostlogic/.gitignore"; fs_kind(ignore) == 0 && !fs_write(ignore, "*\n", &why)) return fail("cannot write " + ignore + ": " + why);
        std::vector<std::string> dirs, whole;
        for (const std::string& d : c.incdirs) dirs.push_back(whole_path(root, d));
        include = includes_of(root, c, &dirs);
        for (const std::string& h : c.headers) {
            whole.push_back(whole_path(root, h));
            b->reads.insert(whole.back());
            if (fs_kind(whole.back()) != 1) return fail("there is no " + h);
        }
        cxx = std::ranges::any_of(include, is_cxx);
        for (const std::string& d : dirs) flags.push_back("-I" + d);
        for (const std::string& d : c.defines) flags.push_back("-D" + d);
        flags.insert(flags.end(), c.cflags.begin(), c.cflags.end());
        cc = command_words(c.compiler), cpp = command_words(c.cxx);
        if (cc.empty() || cpp.empty()) return fail("no compiler is said");
        std::string text = "#include <stddef.h>\n#include <stdint.h>\n", out, err;
        for (const std::string& h : include) text += "#include \"" + h + "\"\n";
        const std::string file = dir + (cxx ? "/layer.cpp" : "/layer.c");
        bool changed = false;
        if (!put_file(file, text, &changed, &why)) return fail("cannot write " + file + ": " + why);
        std::vector<std::string> argv = cxx ? cpp : cc;
        argv.push_back("-E");
        argv.insert(argv.end(), flags.begin(), flags.end());
        argv.push_back(file);
        if (run(argv, &out, &err)) {
            b->output = err;
            return fail(why.empty() ? "the hardware headers cannot be read by " + argv[0] : why);
        }
        b->layer = hw_layer(out, whole, c.said);
        if (!b->layer.calls.empty()) return true;
        return fail("no function in " + c.headers.front() + " can be called on the board" + (b->layer.left_out.empty() ? "" : ": " + b->layer.left_out.front().name + ", " + b->layer.left_out.front().why));
    }
};

}  // namespace

HostLogicBuild hostlogic_layer(const std::string& root, const HostLogic& c, std::stop_token stop) {
    HostLogicBuild b;
    Build with{.root = root, .c = c, .stop = std::move(stop)};
    b.ok = with.layer(&b);
    return b;
}

bool hostlogic_defines(std::string_view source, std::string_view function) {
    const auto part = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; };
    for (size_t at = source.find(function); at != std::string_view::npos; at = source.find(function, at + 1)) {
        size_t i = at + function.size();
        if ((at && part(source[at - 1])) || (i < source.size() && part(source[i]))) continue;
        const auto space = [&] {
            while (i < source.size() && std::isspace(static_cast<unsigned char>(source[i]))) ++i;
        };
        space();
        if (i >= source.size() || source[i] != '(') continue;
        for (int deep = 0; i < source.size(); ++i)
            if (source[i] == '(') ++deep;
            else if (source[i] == ')' && !--deep) break;
        if (i < source.size()) ++i;
        space();
        if (i < source.size() && source[i] == '{') return true;
    }
    return false;
}

HostLogicBuild hostlogic_build(const std::string& root, const HostLogic& c, std::stop_token stop) {
    HostLogicBuild b;
    Build with{.root = root, .c = c, .stop = stop};
    if (!with.layer(&b)) return b;
    const auto fail = [&](const std::string& no) {
        b.why = no;
        return b;
    };
    const auto run = [&](const std::vector<std::string>& argv, std::string* out) { return with.run(argv, out, nullptr); };
    const std::string& dir = with.dir;
    const std::vector<std::string>&include = with.include, &flags = with.flags, &cc = with.cc, &cpp = with.cpp;
    const bool cxx = with.cxx;
    std::string& why = with.why;
    bool changed = false;

    // What carries its calls, for both sides.
    const std::string calls = dir + (cxx ? "/blit_calls.cpp" : "/blit_calls.c"), host = dir + "/blit_host.c";
    for (const auto& [name, text] : {std::pair<std::string, std::string>{dir + "/blit_wire.h", kWire}, {dir + "/blit_host.h", kHostHeader}, {host, kHost}, {calls, hw_host_source(b.layer, include, dir)}})
        if (!put_file(name, text, &changed, &why)) return fail("cannot write " + name + ": " + why);
    const std::string board = whole_path(root, c.board_files);
    if (!fs_mkdirs(board, &why)) return fail("cannot make " + board + ": " + why);
    for (const auto& [name, text] : hostlogic_board_files(b.layer, include))
        if (!put_file(board + "/" + name, text, &b.board_new, &why)) return fail("cannot write " + board + "/" + name + ": " + why);

    b.program = c.program.empty() ? dir + "/logic" : whole_path(root, c.program);
    const auto explained = [&](const std::string& what) {
        const std::string more = hostlogic_link_words(b.output, b.layer);
        return fail(more.empty() ? what : more);
    };
    std::error_code ec;
    if (!c.build.empty()) {
        const i64 was = file_stamp(b.program);
        std::string cmd = c.build;
        if (const size_t at = cmd.find("{files}"); at != std::string::npos) cmd.replace(at, 7, sh_word(host) + " " + sh_word(calls));
        const int st = run({"sh", "-c", cmd}, &b.output);
        if (st) return explained(why.empty() ? "the logic did not build" : why);
        const i64 now = file_stamp(b.program);
        if (!now) return fail("the build made no " + c.program);
        b.program_new = now != was;
        b.ok = true;
        return b;
    }

    // Each source whose object is older than what it was made from, or was made otherwise.
    struct Step {
        std::string source, object;
        std::vector<std::string> argv;
        bool stale = false;
    };
    std::vector<Step> steps;
    std::vector<std::string> sources = c.sources;
    sources.push_back(host), sources.push_back(calls);
    bool any_cxx = false;
    for (size_t i = 0; i < sources.size(); ++i) {
        Step s;
        s.source = whole_path(root, sources[i]);
        if (fs_kind(s.source) != 1) return fail("there is no " + sources[i]);
        s.object = dir + "/obj/" + std::to_string(i) + "-" + fs::path(s.source).filename().string() + ".o";
        const bool plus = is_cxx(s.source);
        any_cxx |= plus;
        s.argv = plus ? cpp : cc;
        s.argv.insert(s.argv.end(), {"-g", "-O0", "-pthread"});
        s.argv.insert(s.argv.end(), flags.begin(), flags.end());
        // (Named from the project's folder, as its other builds say it.)
        s.argv.insert(s.argv.end(), {"-MMD", "-MF", s.object + ".d", "-c", i < c.sources.size() ? sources[i] : s.source, "-o", s.object});
        std::string how, deps;
        s.stale = !fs_read(s.object + ".how", &how) || how != joined(s.argv) || !fs_read(s.object + ".d", &deps);
        const i64 made = file_stamp(s.object);
        if (!made) s.stale = true;
        if (!s.stale)
            for (const std::string& d : deps_read(deps)) {
                const i64 at = file_stamp(whole_path(root, d));
                if (!at || at > made) s.stale = true;
            }
        steps.push_back(std::move(s));
    }
    // (An object's time is that of the start, by the file system's own clock: a source saved as it was compiled is newer.)
    const std::string stamp = dir + "/obj/began";
    if (!fs_write(stamp, "", &why)) return fail("cannot write " + stamp + ": " + why);
    const i64 began = file_stamp(stamp);
    std::mutex mu;
    std::atomic<size_t> next{0};
    bool failed = false;
    std::vector<std::string> said(steps.size());
    {
        std::vector<std::jthread> pool;
        const auto work = [&] {
            for (size_t i; (i = next++) < steps.size();) {
                const Step& s = steps[i];
                if (!s.stale || stop.stop_requested()) continue;
                std::string out, no;
                ProcessSpec p;
                p.argv = s.argv, p.cwd = root, p.group = true, p.err = Stdio::kOut;
                const int st = process_run(std::move(p), &out, kCompileMs, stop);
                std::error_code e;
                const std::lock_guard l(mu);
                ++b.compiled;
                said[i] = out;
                if (st) {
                    failed = true;
                    if (st == kProcessFailed) b.why = s.argv[0] + " could not be started";
                    fs::remove(s.object, e);
                } else {
                    set_changed_at(s.object, began);
                    if (!fs_write(s.object + ".how", joined(s.argv), &no)) failed = true, b.why = "cannot write " + s.object + ".how: " + no;
                }
            }
        };
        const size_t many = std::clamp<size_t>(std::thread::hardware_concurrency(), 1, 8);
        for (size_t i = 0; i < std::min(many, steps.size()); ++i) pool.push_back(jthread_start(work));
    }
    for (const std::string& t : said) b.output += t;
    for (const Step& s : steps) {
        std::string deps;
        b.reads.insert(s.source);
        if (fs_read(s.object + ".d", &deps))
            for (const std::string& d : deps_read(deps)) b.reads.insert(whole_path(root, d));
    }
    if (stop.stop_requested()) return fail("stopped");
    if (failed) return fail(b.why.empty() ? "the logic does not compile" : b.why);

    std::vector<std::string> argv = any_cxx ? cpp : cc;
    argv.push_back("-pthread");
    for (const Step& s : steps) argv.push_back(s.object);
    const std::string made = b.program + ".new";
    argv.insert(argv.end(), {"-o", made});
    argv.insert(argv.end(), c.ldflags.begin(), c.ldflags.end());
    argv.push_back("-lm");
    std::string how;
    const std::string linked = dir + "/obj/linked.how";
    if (b.compiled || fs_kind(b.program) != 1 || !fs_read(linked, &how) || how != joined(argv)) {
        // (Put in its place once it is whole: the one that runs is left as it is.)
        fs::remove(linked, ec);
        std::string out;
        const int st = run(argv, &out);
        b.output += out;
        if (st) return explained(why.empty() ? "the logic does not link" : why);
        fs::rename(made, b.program, ec);
        if (ec) return fail("cannot write " + b.program + ": " + ec.message());
        if (!fs_write(linked, joined(argv), &why)) return fail("cannot write " + linked + ": " + why);
        b.program_new = true;
    }
    b.ok = true;
    return b;
}

bool hostlogic_box(const std::string& elf, u64* at, bool* big, std::string* why) {
    if (elf.empty()) return *why = "which program the board has is not known: say its \"elf\", or choose its run configuration", false;
    std::error_code gone;
    const std::shared_ptr<const Elf> e = Elf::read_file(elf, why);
    if (!e && !fs::exists(elf, gone)) return *why = fs::path(elf).filename().string() + " is not there: build the board's program and flash it", false;
    if (!e) return *why = why->starts_with(elf) ? *why : elf + ": " + *why, false;
    for (const ElfSymbol& s : e->symbols())
        if (s.name == "blit_board_box") return *at = s.value, *big = !e->little(), true;
    return *why = fs::path(elf).filename().string() + " has no blit_board_box: build blit's files into the board's program", false;
}

}  // namespace blit
