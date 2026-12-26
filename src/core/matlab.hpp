#pragma once
// MATLAB (milestone 25), what more than one part of blit needs of it: which
// .m files are MATLAB's (the ending is Objective-C's too), the MATLAB
// installed on this machine (for its language server and its runs), and
// the files a name in its messages ("Error in pkg.fn (line 3)") may be.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// Whether a .m file is MATLAB's rather than Objective-C's, by its first
// line: Objective-C's starts with what MATLAB never does (// or /*, a #
// directive, an @ keyword) or ends in a brace ("int main() {"); anything
// else, an empty file too, is MATLAB's ("% comment", "function y = f(x)",
// "x = 1;", "classdef Shape").
inline bool m_file_is_matlab(std::string_view first_line) {
    std::string_view t = first_line;
    while (!t.empty() && (t.front() == ' ' || t.front() == '\t' || t.front() == '\xEF' || t.front() == '\xBB' || t.front() == '\xBF')) t.remove_prefix(1);  // (and a UTF-8 BOM)
    while (!t.empty() && (t.back() == ' ' || t.back() == '\t' || t.back() == '\r')) t.remove_suffix(1);
    if (t.starts_with("//") || t.starts_with("/*") || t.starts_with('#') || t.starts_with('@')) return false;
    if (t.starts_with('%')) return true;
    return !(t.ends_with('{') || (t.ends_with('}') && t.find('(') != std::string_view::npos && t.find('=') == std::string_view::npos));
}

// The MATLAB on this machine: its folder (what matlabroot says in it), or
// "" when none is found. The one `matlab` on the PATH is (a link followed
// to its bin folder; a script, the MATLAB it names), else the first of
// matlab_installs: the newest release in the usual places. Looked for once
// (a few folders read), kept.
std::string matlab_root();
// The same, looked for again (the tests, and after an install).
std::string matlab_root_fresh(const std::string& path_env);
// Its matlab program ("" with none).
std::string matlab_program();
// The same looked for on another machine: the command its shell is given,
// and the program in what that printed ("" none there; false: it did not get
// to its end, so nothing is known). `pinned`: blit.opt.matlab.release.
std::string matlab_find_command(const std::string& pinned);
// The matlab program in each of the usual places (below), as patterns for sh
// (no ' in them: they can go in sh -c '...').
std::string matlab_patterns();
bool matlab_found(std::string_view out, std::string* program);

// Every MATLAB installed here: the PATH's, then each release in the usual
// places (/Applications/MATLAB_R*.app and ~/Applications on a Mac;
// /usr/local/MATLAB/R*, /opt/MATLAB/R*, ~/MATLAB/R* and ~/.local/MATLAB/R*
// elsewhere), newest first, each once.
struct MatlabInstall {
    std::string release;  // "R2025b" (the folder's name says), else "MATLAB"
    std::string root;     // its folder (matlabroot)
    bool on_path = false; // the `matlab` on the PATH is this one
};
std::vector<MatlabInstall> matlab_installs(const std::string& path_env, const std::string& home);
// The MATLAB pinned (a project's blit.opt.matlab.release: a release's name,
// "R2024b", or a MATLAB's folder): matlab_root() is that one from now on,
// when it is installed; "" unpins. False: it is not installed here.
bool matlab_pin(const std::string& pin);
std::string matlab_pinned();

// GNU Octave on this machine, which runs MATLAB's language too: its program
// (`octave`, else `octave-cli`), on the PATH, else where Homebrew, its own
// Mac app, snap and Linux packages put it; "" with none. Looked
// for once, kept.
std::string octave_program();
std::string octave_program_fresh(const std::string& path_env);

// What runs a .m file here: the MATLAB pinned, or Octave where the pin says
// "octave" (or names its program); with no pin, MATLAB where one is
// installed, else Octave. An empty program: neither is here.
struct MatlabRunner {
    std::string program;
    bool octave = false;
    const char* name() const { return octave ? "Octave" : "MATLAB"; }
};
MatlabRunner matlab_runner();

// A shell command that runs `matlab -batch STATEMENT` (at its start or after
// a `cd DIR &&`; `matlab`, or the path `program` that names one), with
// Octave running the statement in its place: `octave` its program, `helpers`
// the folder of blit's functions for it (octavesession.hpp: blit_run runs
// the statement as -batch does, from BLIT_STATEMENT). With no helpers (on
// another machine), the statement itself. As it was, if it runs no MATLAB.
std::string octave_command(const std::string& cmd, const std::string& program, const std::string& octave, const std::string& helpers);
// The same for a machine where which of the two is installed is not known
// until it runs there: MATLAB where its PATH has one, else Octave.
std::string matlab_or_octave_command(const std::string& cmd);

// What a run of blit's gives `matlab -batch`: the statement, and with
// `figures` blit_figures after it (a function blit writes and puts on
// MATLABPATH for what it starts: the figures the run left open into the
// Plots tab, appplots.cpp; nothing where there is no Plots tab), where
// there is one: not on another machine, where blit writes none.
inline std::string matlab_statement(std::string_view statement, bool figures) {
    std::string s(statement);
    while (!s.empty() && (s.back() == ' ' || s.back() == ';' || s.back() == ',')) s.pop_back();
    if (figures) s += "; if exist(\"blit_figures\", \"file\"), blit_figures, end";
    return s;
}

// A C or C++ file that is a MEX function's source: it has a mexFunction
// (the C API's), or a MexFunction class with mex.hpp (the C++ API's).
inline bool mex_source(std::string_view text) {
    return text.find("mexFunction") != std::string_view::npos || (text.find("mex.hpp") != std::string_view::npos && text.find("MexFunction") != std::string_view::npos);
}
// What MATLAB is given to build one with its debug information (-g), the
// MEX file beside its source unless `outdir` says: mex -g -outdir 'DIR' 'FILE'.
std::string mex_statement(std::string_view source, std::string_view outdir);

// The files, relative to a folder on MATLAB's path, that a name MATLAB
// prints for where code is may be in, most likely first: "solve" solve.m;
// "solve>helper" (a local function) solve.m; "pkg.sub.fn" +pkg/+sub/fn.m;
// "Shape.area" and "Shape/area" (a class's method) Shape.m,
// @Shape/area.m, @Shape/Shape.m; "pkg.Shape.area" +pkg/Shape.m and so on.
std::vector<std::string> matlab_name_files(std::string_view name);

// A name as MATLAB prints it in a place, read from `text` at its start:
// letters, digits, _, and . / > between them. Its length, 0 if none.
size_t matlab_name_length(std::string_view text);

}  // namespace blit
