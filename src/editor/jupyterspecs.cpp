#include "jupyterspecs.hpp"

#include <algorithm>
#include <utility>

#include "json.hpp"
#include "noteoutput.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

std::string jupyter_specs_command(const std::string& python) {
    const std::string ask = " -c " + sh_quote("import json, sys\n"
                                              "try:\n"
                                              "    from jupyter_client.kernelspec import KernelSpecManager\n"
                                              "    s = {k: [v['spec'].get('display_name', k), v['spec'].get('language', '')] for k, v in KernelSpecManager().get_all_specs().items()}\n"
                                              "except Exception:\n"
                                              "    s = None\n"
                                              "print(json.dumps({'python': sys.executable, 'specs': s}))") + " 2>/dev/null";
    // (The Python `jupyter` runs in: its first line's, or, for a path too
    // long for one, its second's: '''exec' "/path/python" "$0" "$@".)
    return "echo project; " + python + ask + "; j=$(command -v jupyter) && "
           "p=$(sed -n -e '1s/^#! *\\(.*python[^ ]*\\).*/\\1/p' -e \"2s/^'''exec' \\\"*\\([^ \\\"]*python[^ \\\"]*\\).*/\\1/p\" \"$j\" | head -n 1) && [ -n \"$p\" ] && echo jupyter && \"$p\"" + ask + "; true";
}

JupyterSpecs jupyter_specs_read(std::string_view out, const std::string& python) {
    JupyterSpecs specs;
    bool project = true;
    for (const std::string_view line : str_split(out, '\n')) {
        if (line == "project") project = true;
        if (line == "jupyter") project = false;
        json::Doc doc;
        if (!line.starts_with('{') || !doc.parse(std::string(line))) continue;
        const json::Value v = doc.root();
        if (!v["specs"].is_object()) continue;
        specs.client = true;
        for (const json::Value s : v["specs"]) {
            if (std::ranges::any_of(specs.all, [&](const JupyterSpec& had) { return had.name == s.key(); })) continue;
            specs.all.push_back({std::string(s.key()), std::string(s.at(0).str()), std::string(s.at(1).str()), project ? python : sh_word(v["python"].str())});
        }
    }
    return specs;
}

namespace {

// Names in order, their numbers as numbers: julia-1.9 before julia-1.11.
bool before(std::string_view a, std::string_view b) {
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    while (!a.empty() && !b.empty()) {
        if (digit(a[0]) && digit(b[0])) {
            const auto number = [&](std::string_view* s) {
                size_t n = 0;
                while (n < s->size() && digit((*s)[n])) ++n;
                std::string_view out = s->substr(0, n);
                s->remove_prefix(n);
                while (out.size() > 1 && out[0] == '0') out.remove_prefix(1);
                return out;
            };
            const std::string_view x = number(&a), y = number(&b);
            if (x != y) return x.size() != y.size() ? x.size() < y.size() : x < y;
        } else if (a[0] != b[0]) {
            return a[0] < b[0];
        } else {
            a.remove_prefix(1), b.remove_prefix(1);
        }
    }
    return a.size() < b.size();
}

}  // namespace

const JupyterSpec* jupyter_spec_for(const JupyterSpecs& specs, std::string_view kernel) {
    const JupyterSpec* best = nullptr;
    for (const JupyterSpec& s : specs.all) {
        std::string l = note_kernel(s.language);
        if (l.starts_with("c++")) l = "cpp";  // ("C++17")
        if (l != kernel && note_kernel(s.name) != kernel) continue;
        if (!best || before(best->name, s.name)) best = &s;
    }
    return best;
}

std::string jupyter_spec_missing(const JupyterSpecs& specs, std::string_view kernel) {
    if (!specs.client) return "no kernel for " + std::string(kernel) + ": it takes a Jupyter one, and neither the project's Python nor a jupyter on the PATH has jupyter_client";
    static constexpr std::pair<std::string_view, std::string_view> kHave[] = {{"julia", "IJulia"}, {"r", "IRkernel"}, {"javascript", "tslab or Deno"}, {"typescript", "tslab or Deno"},
                                                                              {"rust", "evcxr_jupyter"}, {"cpp", "xeus-cling"}, {"c", "xeus-cling"}, {"haskell", "IHaskell"}, {"go", "GoNB"},
                                                                              {"ruby", "IRuby"}, {"octave", "octave_kernel"}, {"sql", "xeus-sql"}, {"lua", "xeus-lua"}, {"perl", "IPerl"},
                                                                              {"ocaml", "ocaml-jupyter"}, {"kotlin", "kotlin-jupyter-kernel"}, {"scala", "Almond"}, {"fish", "a fish kernel"}};
    const auto* const had = std::ranges::find(kHave, kernel, &std::pair<std::string_view, std::string_view>::first);
    return "no kernel for " + std::string(kernel) + ": Jupyter has none installed" + (had == std::end(kHave) ? "" : " (" + std::string(had->second) + " is one)");
}

}  // namespace blit
