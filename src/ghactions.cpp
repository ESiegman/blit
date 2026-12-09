// (ghactions.hpp)
#include "ghactions.hpp"

#include <algorithm>
#include <cctype>


namespace blit {

namespace {

size_t indent_of(std::string_view l) {
    size_t n = 0;
    while (n < l.size() && l[n] == ' ') ++n;
    return n;
}

std::string unquoted(std::string_view v) {
    while (!v.empty() && (v.back() == ' ' || v.back() == '\r')) v.remove_suffix(1);
    if (const size_t hash = v.find(" #"); hash != std::string_view::npos) {
        v = v.substr(0, hash);
        while (!v.empty() && v.back() == ' ') v.remove_suffix(1);
    }
    if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
    return std::string(v);
}

std::string quoted(std::string_view w) {
    std::string out = "'";
    for (const char c : w) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

}  // namespace

std::vector<WorkflowJob> workflow_jobs(std::string_view yaml) {
    std::vector<WorkflowJob> out;
    std::vector<std::string_view> lines;
    for (size_t at = 0; at <= yaml.size();) {
        size_t nl = yaml.find('\n', at);
        if (nl == std::string_view::npos) nl = yaml.size();
        lines.push_back(yaml.substr(at, nl - at));
        at = nl + 1;
    }
    auto blank = [](std::string_view l) {
        const size_t i = l.find_first_not_of(" \t\r");
        return i == std::string_view::npos || l[i] == '#';
    };
    size_t i = 0;
    while (i < lines.size() && !(lines[i].starts_with("jobs:") && (lines[i].size() == 5 || lines[i][5] == ' ' || lines[i][5] == '\r'))) ++i;
    if (i == lines.size()) return out;
    size_t level = 0;  // (the jobs' keys' indent: the first line under jobs: says it)
    for (++i; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        if (blank(l)) continue;
        const size_t in = indent_of(l);
        if (in == 0) break;  // (the next top-level key)
        if (!level) level = in;
        if (in < level) break;
        WorkflowJob* job = out.empty() ? nullptr : &out.back();
        if (in == level) {
            const size_t colon = l.find(':', in);
            if (colon == std::string_view::npos) continue;
            WorkflowJob j;
            j.id = unquoted(l.substr(in, colon - in));
            j.line = static_cast<u32>(i + 1);
            out.push_back(std::move(j));
        } else if (job && in > level && (l.substr(in).starts_with("name:") || l.substr(in).starts_with("runs-on:"))) {
            // (Only the job's own keys, one level in: not a step's name:.)
            size_t own = 0;
            for (size_t k = job->line; k < i; ++k)
                if (!blank(lines[k])) {
                    own = indent_of(lines[k]);
                    break;
                }
            if (in != (own ? own : in)) continue;
            const bool name = l.substr(in).starts_with("name:");
            std::string_view rest = l.substr(in + (name ? 5 : 8));
            while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
            const std::string v = unquoted(rest);
            if (name && job->name.empty()) job->name = v;
            if (!name && job->runs_on.empty()) job->runs_on = v;
        }
    }
    return out;
}

bool act_can_run(std::string_view r) {
    std::string s(r);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s.find("macos") == std::string::npos && s.find("windows") == std::string::npos;
}

std::string actionlint_command() {
    return "actionlint -no-color -format '{{range $err := .}}{{$err.Filepath}}:{{$err.Line}}:{{$err.Column}}: error: {{$err.Message}} [{{$err.Kind}}]\\n{{end}}'";
}

std::string act_command(const std::string& file, const std::string& job) {
    const std::string images = " -P ubuntu-latest=catthehacker/ubuntu:act-latest -P ubuntu-24.04=catthehacker/ubuntu:act-24.04 -P ubuntu-22.04=catthehacker/ubuntu:act-22.04";
    return "if [ -f \"$HOME/.actrc\" ] || [ -f .actrc ] || [ -f \"${XDG_CONFIG_HOME:-$HOME/.config}/act/actrc\" ]; then P=; else P='" + images + "'; fi; act -W " + quoted(file) + " -j " +
           quoted(job) + " $P";
}

}  // namespace blit
