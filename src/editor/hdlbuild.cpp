// The Build tab's tasks for Veryl, SpinalHDL and Amaranth (hdlbuild.hpp).
#include "hdlbuild.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <utility>

#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool has(const std::vector<FsEntry>& files, std::string_view name) {
    return std::ranges::any_of(files, [&](const FsEntry& e) { return e.name == name; });
}

BuildTask& add(std::vector<BuildTask>& out, const char* system, std::string name, std::string cmd) {
    BuildTask t;
    t.system = system, t.name = std::move(name), t.cmd = std::move(cmd);
    out.push_back(std::move(t));
    return out.back();
}

BuildTask& simulation(BuildTask& t) {
    t.kind = "simulation";
    return t;
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

std::string_view word_at(std::string_view s, size_t at) {
    while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
    size_t e = at;
    while (e < s.size() && word_char(s[e])) ++e;
    return s.substr(at, e - at);
}

// A project's sources with an ending, read (a large project's first few
// hundred; fewer on another machine, where each look is a round trip), the
// nearest its top first. Hidden folders and those of installed packages are
// left out.
template <typename F>
void each_source(const std::string& root, std::string_view ending, F&& each) {
    static constexpr std::string_view kSkip[] = {"node_modules", "site-packages", "dist-packages", "__pycache__", "venv", "target", "out"};
    const bool remote = is_remote(root);
    size_t files = 0;
    std::vector<std::pair<std::string, int>> todo = {{root, 0}};
    for (size_t i = 0; i < todo.size() && i < (remote ? 24u : 1000u); ++i) {
        const auto [dir, depth] = todo[i];
        std::vector<FsEntry> in = fs_list(dir);
        std::ranges::sort(in, {}, &FsEntry::name);
        for (const FsEntry& e : in) {
            if (e.name.starts_with('.') || std::ranges::find(kSkip, std::string_view(e.name)) != std::end(kSkip)) continue;
            const std::string path = dir + "/" + e.name;
            if (e.dir) {
                if (depth < 8) todo.emplace_back(path, depth + 1);
                continue;
            }
            if (!e.name.ends_with(ending)) continue;
            if (++files > (remote ? 24 : 400)) return;
            if (std::string text; fs_read(path, &text, 1u << 20)) each(path.substr(root.size() + 1), text);
        }
    }
}

// The names at a project's top, as the languages' own looks take them (on
// another machine few of Python's: each is read).
std::vector<std::string> top_names(const std::string& root, const std::vector<FsEntry>& files) {
    std::vector<std::string> names;
    size_t scripts = 0;
    for (const FsEntry& e : files)
        if (!e.dir && !(e.name.ends_with(".py") && ++scripts > 3 && is_remote(root))) names.push_back(e.name);
    return names;
}

}  // namespace

bool veryl_project(const std::vector<std::string>& names, const ReadNamed&) {
    return std::ranges::any_of(names, [](const std::string& n) { return n == "Veryl.toml"; });
}

bool spinal_project(const std::vector<std::string>& names, const ReadNamed& read) {
    return std::ranges::any_of(names, [&](const std::string& n) {
        return (n == "build.sbt" || n == "build.sc" || n == "build.mill") && str_lower(read(n)).find("spinalhdl") != std::string::npos;
    });
}

bool amaranth_text(std::string_view text) {
    static constexpr std::string_view kName = "amaranth";
    for (size_t p = text.find(kName); p != std::string_view::npos; p = text.find(kName, p + 1)) {
        const size_t start = p == 0 ? 0 : text.rfind('\n', p - 1) == std::string_view::npos ? 0 : text.rfind('\n', p - 1) + 1;
        const std::string_view before = str_trim(text.substr(start, p - start), " \t");
        if (before == "from" || before.starts_with("import")) return true;
    }
    return false;
}

bool amaranth_project(const std::vector<std::string>& names, const ReadNamed& read) {
    size_t looked = 0;
    for (const std::string& n : names) {
        const bool listed = n == "pyproject.toml" || n == "setup.py" || (n.starts_with("requirements") && n.ends_with(".txt"));
        if (listed ? read(n).find("amaranth") != std::string::npos : n.ends_with(".py") && ++looked <= 20 && amaranth_text(read(n))) return true;
    }
    return false;
}

std::vector<std::string> veryl_tests(std::string_view text) {
    std::vector<std::string> out;
    static constexpr std::string_view kTest = "#[test(";
    for (size_t p = text.find(kTest); p != std::string_view::npos; p = text.find(kTest, p + 1))
        if (const std::string_view name = word_at(text, p + kTest.size()); !name.empty()) out.emplace_back(name);
    return out;
}

bool find_veryl(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    if (!has(files, "Veryl.toml")) return false;
    static constexpr const char* kName = "Veryl";
    add(out, kName, "Build", "veryl build").def = true;
    add(out, kName, "Check", "veryl check");
    add(out, kName, "Test", "veryl test");
    size_t many = 0;
    each_source(root, ".veryl", [&](const std::string&, const std::string& text) {
        for (const std::string& t : veryl_tests(text))
            if (many++ < 32) simulation(add(out, kName, "Test " + t + ", with waves", "veryl test --wave --test " + sh_word(t)));
    });
    add(out, kName, "Format", "veryl fmt");
    add(out, kName, "Documentation", "veryl doc");
    add(out, kName, "Clean", "veryl clean");
    return true;
}

std::vector<ScalaProgram> scala_programs(std::string_view text) {
    std::vector<ScalaProgram> out;
    std::string package;
    struct Object {
        std::string name;
        size_t at = 0;
        bool main = false;
    };
    std::vector<Object> objects;
    size_t at = 0;
    while (at < text.size()) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, nl - at);
        const std::string_view t = str_trim(line, " \t\r");
        if (t.starts_with("package ") && objects.empty()) {
            std::string_view name = str_trim(t.substr(8), " \t;{");
            if (!name.empty() && std::ranges::all_of(name, [](char c) { return word_char(c) || c == '.'; })) package += std::string(name) + ".";
        }
        if (line.starts_with("object ") || line.starts_with("case object ")) {
            Object o;
            o.name = std::string(word_at(line, line.find("object ") + 7));
            o.at = at;
            const size_t ext = line.find(" extends ");
            o.main = ext != std::string_view::npos && word_at(line, ext + 9) == "App";
            if (!o.name.empty()) objects.push_back(std::move(o));
        } else if (!objects.empty() && t.find("def main(") != std::string_view::npos) {
            objects.back().main = true;
        }
        at = nl + 1;
    }
    for (size_t i = 0; i < objects.size(); ++i) {
        if (!objects[i].main) continue;
        const std::string_view body = text.substr(objects[i].at, i + 1 < objects.size() ? objects[i + 1].at - objects[i].at : std::string_view::npos);
        ScalaProgram p;
        p.name = package + objects[i].name;
        auto says = [&](std::initializer_list<std::string_view> words) { return std::ranges::any_of(words, [&](std::string_view w) { return body.find(w) != std::string_view::npos; }); };
        if (says({"SimConfig", ".doSim", ".sim."})) p.does = ScalaProgram::kSimulates;
        else if (says({"generateVerilog", "generateSystemVerilog", "generateVhdl", "SpinalVerilog", "SpinalSystemVerilog", "SpinalVhdl", ".generate("})) p.does = ScalaProgram::kGenerates;
        out.push_back(std::move(p));
    }
    return out;
}

bool find_spinal(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    const std::vector<std::string> names = top_names(root, files);
    auto read = [&](const std::string& n) {
        std::string text;
        fs_read(root + "/" + n, &text, 1u << 20);
        return text;
    };
    if (!spinal_project(names, read)) return false;
    static constexpr const char* kName = "SpinalHDL";
    // sbt where there is an sbt build, else (or where only mill's own script is beside it) mill.
    const std::string mill_file = has(files, "build.mill") ? "build.mill" : has(files, "build.sc") ? "build.sc" : "";
    const bool mill = !mill_file.empty() && (!has(files, "build.sbt") || (has(files, "mill") && !has(files, "sbt")));
    std::string module;  // (mill's: the first of its modules)
    if (mill) {
        const std::string build = read(mill_file);
        for (size_t at = 0; at < build.size() && module.empty();) {
            const size_t nl = std::min(build.find('\n', at), build.size());
            const std::string_view line = std::string_view(build).substr(at, nl - at);
            if (line.starts_with("object ") && line.find("Module") != std::string_view::npos) module = std::string(word_at(line, 7));
            at = nl + 1;
        }
    }
    const std::string tool = mill ? (has(files, "mill") ? "./mill" : "mill") : has(files, "sbt") ? "./sbt" : "sbt";
    const std::string of = module.empty() ? "" : module + ".";
    auto run = [&](const std::string& program) { return mill ? tool + " " + sh_word(of + "runMain") + " " + sh_word(program) : tool + " " + sh_word("runMain " + program); };
    std::vector<ScalaProgram> programs;
    each_source(root, ".scala", [&](const std::string&, const std::string& text) {
        for (ScalaProgram& p : scala_programs(text))
            if (programs.size() < 64) programs.push_back(std::move(p));
    });
    std::ranges::stable_sort(programs, [](const ScalaProgram& a, const ScalaProgram& b) {
        auto rank = [](const ScalaProgram& p) { return p.does == ScalaProgram::kGenerates ? 0 : p.does == ScalaProgram::kSimulates ? 1 : 2; };
        return rank(a) < rank(b);
    });
    bool def = false;
    for (const ScalaProgram& p : programs) {
        const std::string shown = p.name.substr(p.name.rfind('.') + 1);
        if (p.does == ScalaProgram::kSimulates) {
            simulation(add(out, kName, "Simulate " + shown, run(p.name)));
        } else if (p.does == ScalaProgram::kGenerates) {
            add(out, kName, "Write the Verilog: " + shown, run(p.name)).def = !std::exchange(def, true);
        } else {
            add(out, kName, "Run " + shown, run(p.name));
        }
    }
    add(out, kName, "Compile", tool + " " + (mill ? of : std::string()) + "compile").def = !def;
    add(out, kName, "Test", tool + " " + (mill ? sh_word(of.empty() ? "__.test" : of + "test") : std::string("test")));
    add(out, kName, "Clean", tool + " clean");
    return true;
}

AmaranthSource amaranth_source(std::string_view text) {
    AmaranthSource s;
    if (!amaranth_text(text)) return s;
    s.simulates = text.find("Simulator(") != std::string_view::npos && text.find("def test_") == std::string_view::npos;
    s.writes = text.find("verilog.convert(") != std::string_view::npos;
    std::string name;  // (the class whose lines these are, "" none)
    bool made = false, plain = true;
    auto end = [&] {
        if (made && plain && !name.empty()) s.components.push_back(name);
        name.clear(), made = false, plain = true;
    };
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        const std::string_view t = str_trim(line, " \t\r");
        if (t.empty() || t.starts_with('#')) continue;
        if (line[0] != ' ' && line[0] != '\t' && line[0] != ')' && line[0] != '}' && line[0] != ']') {
            end();
            if (!t.starts_with("class ")) continue;
            name = std::string(word_at(t, 6));
            // (a design's part by what it is made from: wiring.Component, Elaboratable)
            for (size_t p = t.find('('); p != std::string_view::npos && p < t.size(); p = t.find(',', p + 1)) {
                std::string_view base = str_trim(t.substr(p + 1, t.find_first_of(",)", p + 1) - p - 1), " ");
                base = base.substr(base.rfind('.') + 1);
                if (base == "Component" || base == "Elaboratable") made = true;
            }
            continue;
        }
        if (name.empty()) continue;
        if (t.starts_with("def __init__(")) plain = str_trim(t.substr(13), " ").starts_with("self)");
        for (size_t p = t.find('('); p != std::string_view::npos; p = t.find('(', p + 1)) {
            size_t b = p;
            while (b > 0 && word_char(t[b - 1])) --b;
            if (b < p && std::isupper(static_cast<unsigned char>(t[b]))) s.uses.emplace_back(t.substr(b, p - b));
        }
    }
    end();
    return s;
}

std::string amaranth_verilog_script() {
    // (Its folder first on the path, as when it is run itself; a component
    // of before Amaranth's interfaces has its signals for ports.)
    return "import os, runpy, sys\n"
           "from amaranth.hdl import Value, ValueCastable\n"
           "from amaranth.back import verilog\n"
           "file, name, to = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3]\n"
           "sys.path.insert(0, os.path.dirname(file))\n"
           "top = runpy.run_path(file)[name]()\n"
           "ports = {} if hasattr(top, \"signature\") else {\"ports\": [v for v in vars(top).values() if isinstance(v, (Value, ValueCastable))]}\n"
           "text = verilog.convert(top, **ports)\n"
           "os.makedirs(os.path.dirname(to), exist_ok=True)\n"
           "open(to, \"w\").write(text)\n"
           "print(\"Wrote\", to)";
}

bool find_amaranth(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    const std::vector<std::string> names = top_names(root, files);
    auto read = [&](const std::string& n) {
        std::string text;
        fs_read(root + "/" + n, &text, 1u << 20);
        return text;
    };
    if (!amaranth_project(names, read)) return false;
    static constexpr const char* kName = "Amaranth";
    const std::string py = has(files, "uv.lock") ? "uv run python" : has(files, ".venv") ? ".venv/bin/python" : has(files, "venv") ? "venv/bin/python" : "python3";
    std::vector<std::pair<std::string, AmaranthSource>> sources;
    std::set<std::string> used;
    each_source(root, ".py", [&](const std::string& path, const std::string& text) {
        AmaranthSource s = amaranth_source(text);
        used.insert(s.uses.begin(), s.uses.end());
        if (s.simulates || s.writes || !s.components.empty()) sources.emplace_back(path, std::move(s));
    });
    bool def = false;
    for (const auto& [path, s] : sources)
        if (s.writes && !s.simulates) add(out, kName, "Write the Verilog: " + path, py + " " + sh_word(path)).def = !std::exchange(def, true);
    size_t many = 0;
    for (const auto& [path, s] : sources)
        for (const std::string& c : s.components) {  // (those nothing else has an instance of: a design's tops)
            if (used.contains(c) || ++many > 32) continue;
            const std::string to = "build/" + c + ".v";
            BuildTask& t = add(out, kName, "Write " + c + " as Verilog", py + " -c " + sh_word(amaranth_verilog_script()) + " " + sh_word(path) + " " + sh_word(c) + " " + sh_word(to));
            t.shown = py + " (verilog.convert): " + c + " of " + path + " to " + to;
            t.def = !std::exchange(def, true);
        }
    for (const auto& [path, s] : sources)
        if (s.simulates) simulation(add(out, kName, "Simulate " + path, py + " " + sh_word(path)));
    return true;
}

}  // namespace blit
