#include "matlabsession.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <ranges>
#include <set>
#include <utility>

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// A prompt, as MATLAB writes it before it reads a line: ">> " or "K>> "
// (Octave's debugger's: "debug> "; with
// no newline: what is left of the last line when the bytes stop).
bool prompt_of(std::string_view s, bool octave, bool* stopped) {
    if (octave && (s == "debug> " || s == "debug>")) return *stopped = true, true;
    if (s == ">> " || s == ">>") return *stopped = false, true;
    if (s == "K>> " || s == "K>>") return *stopped = true, true;
    return false;
}

// The functions a cell makes, each from its line to that of its `end`
// (none, as neither MATLAB nor Octave has it in a script: to the cell's end).
struct CellFunction {
    std::string name;
    size_t from = 0, to = 0;  // bytes
};

std::vector<CellFunction> functions_in(std::string_view s) {
    std::vector<CellFunction> out;
    const auto name_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    size_t open = 0, comment = 0;  // the blocks and the block comments that are open
    int inside = 0;                // brackets: an `end` in them is a place in an array
    bool in = false;
    for (size_t at = 0; at < s.size();) {
        const size_t nl = std::min(s.find('\n', at), s.size()), next = std::min(nl + 1, s.size());
        const std::string_view line = s.substr(at, nl - at), words = trim(line);
        if (words == "%{" || words == "#{") ++comment;
        else if (comment && (words == "%}" || words == "#}")) --comment;
        else if (!comment) {
            bool first = true;  // (nothing of a statement before it on the line)
            for (size_t k = 0; k < line.size();) {
                const char c = line[k];
                if (c == '%' || c == '#' || line.substr(k).starts_with("...")) break;
                if (c == '"' || (c == '\'' && (k == 0 || !(name_char(line[k - 1]) || std::string_view(")]}.'").contains(line[k - 1]))))) {
                    for (++k; k < line.size() && line[k] != c;) k += c == '"' && line[k] == '\\' ? 2 : 1;
                    ++k, first = false;
                    continue;
                }
                if (!name_char(c)) {
                    if (c == '(' || c == '[' || c == '{') ++inside;
                    else if ((c == ')' || c == ']' || c == '}') && inside > 0) --inside;
                    if (c == ';' || c == ',') first = true;
                    else if (c != ' ' && c != '\t') first = false;
                    ++k;
                    continue;
                }
                size_t to = k;
                while (to < line.size() && name_char(line[to])) ++to;
                const std::string_view w = line.substr(k, to - k);
                const bool word = first && inside == 0;
                k = to, first = false;
                if (!word) continue;
                if (w == "function") {
                    if (!in) {
                        std::string_view name = trim(line.substr(to));
                        const size_t eq = name.find('='), arguments = name.find('(');
                        if (eq != std::string_view::npos && eq < arguments) name = trim(name.substr(eq + 1));
                        size_t n = 0;
                        while (n < name.size() && name_char(name[n])) ++n;
                        out.push_back({std::string(name.substr(0, n)), at, s.size()});
                        in = true, open = 1;
                    } else ++open;
                } else if (!in) continue;
                else if (w == "if" || w == "for" || w == "while" || w == "switch" || w == "try" || w == "parfor" || w == "spmd" || w == "do" || w == "unwind_protect" ||
                         (w == "arguments" && trim(line.substr(to)).find('=') == std::string_view::npos))
                    ++open;
                else if ((w.starts_with("end") || w == "until") && (w == "end" || w == "until" || w.starts_with("endf") || w.starts_with("endi") || w.starts_with("endw") || w.starts_with("ends") || w.starts_with("end_")))
                    if (--open == 0) out.back().to = next, in = false;
            }
        }
        at = next;
    }
    return out;
}

// The prompt a line starts with (its length; 0: none): ">> ", or the debugger's.
size_t prompt_at(std::string_view l, bool octave) {
    return octave && l.starts_with("debug> ") ? 7 : l.starts_with("K>> ") ? 4 : l.starts_with(">> ") ? 3 : 0;
}

// A line as MATLAB's command window shows it: a backspace takes the
// character before it. A program's counter that writes over itself, and
// MATLAB's own marks around what it colours, "[\bWarning: ...]\b " and
// "{\bError ...}\b ".
std::string backspaced(std::string_view l) {
    if (l.ends_with("]\b ") || l.ends_with("}\b ")) l.remove_suffix(1);
    std::string out;
    for (const char c : l) {
        if (c != '\b') {
            out += c;
            continue;
        }
        while (!out.empty() && (static_cast<u8>(out.back()) & 0xC0) == 0x80) out.pop_back();  // (UTF-8: the whole character)
        if (!out.empty()) out.pop_back();
    }
    return out;
}

std::string unspaced(std::string s) {
    std::erase_if(s, [](char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; });
    return s;
}

// "Error: File: PATH Line: 2 Column: 8" at the start of `report`, which
// MATLAB wraps at a space, one of the path's too: how many lines it is (0:
// it is not that), the path with its white space left out, the line.
size_t syntax_place(std::string_view report, std::string* path, std::string_view* number) {
    if (!report.starts_with("Error: File:")) return 0;
    size_t end = 0;
    for (size_t lines = 1; lines <= 6 && end < report.size(); ++lines) {
        end = std::min(report.find('\n', end + (lines > 1)), report.size());
        const std::string_view all = report.substr(0, end);
        const size_t l = all.rfind("Line: ");
        if (l == std::string_view::npos || l < 13 || !all.substr(l).contains("Column:")) continue;
        *path = all.substr(12, l - 12);
        *path = unspaced(*path);
        *number = all.substr(l + 6);
        return lines;
    }
    return 0;
}

}  // namespace

void MatlabStream::line(std::string_view l, std::vector<MatlabSaid>* out) {
    std::string shown;
    if (l.find('\b') != std::string_view::npos) {
        const std::string_view all = trim(l);
        if (all == "]\b" || all == "}\b") return;  // (only the end of a colour)
        shown = backspaced(l);
        l = shown;
    }
    if (!l.empty() && l.front() == '\x01' && l.size() >= 2) {
        const char k = l[1];
        std::string_view rest = trim(l.substr(2));
        const size_t sp = rest.find(' ');
        const std::string id(rest.substr(0, sp));
        const std::string_view more = sp == std::string_view::npos ? std::string_view{} : trim(rest.substr(sp + 1));
        auto flush_report = [&] {
            if (!error_) return;
            error_ = false;
            while (!report_.empty() && (report_.back() == '\n' || report_.back() == ' ')) report_.pop_back();
            out->push_back({MatlabSaid::kError, id_, std::move(report_), 0, false, std::exchange(places_, {})});
            report_.clear();
        };
        switch (k) {
            case 'B':
                flush_report();
                id_ = id;
                places_.clear();
                out->push_back({MatlabSaid::kBegin, id, {}, 0, false});
                return;
            case 'P': {
                const size_t name = more.find(' '), bar = more.find('|');
                if (name == std::string_view::npos || bar == std::string_view::npos || bar < name) return;
                places_.push_back({std::string(more.substr(name + 1, bar - name - 1)), std::string(more.substr(bar + 1)), static_cast<u32>(std::max(0, std::atoi(std::string(more.substr(0, name)).c_str())))});
                return;
            }
            case 'X':
                flush_report();
                error_ = true;
                return;
            case 'F':
            case 'L':
                flush_report();
                out->push_back({k == 'L' ? MatlabSaid::kLive : MatlabSaid::kFigure, id, std::string(more), 0, false});
                return;
            case 'E':
                flush_report();
                out->push_back({MatlabSaid::kEnd, id, {}, more.empty() ? 0 : std::atoi(std::string(more).c_str()), false});
                if (id == id_) id_.clear();
                return;
            default: break;
        }
    }
    if (error_) {
        report_ += l;
        report_ += '\n';
        return;
    }
    std::string text(l);
    text += '\n';
    if (!out->empty() && out->back().kind == MatlabSaid::kText && out->back().id == id_) out->back().text += text;
    else out->push_back({MatlabSaid::kText, id_, std::move(text), 0, false});
}

std::vector<std::string> matlab_report_links(std::string_view report, const std::vector<MatlabPlace>& places) {
    std::vector<std::string> out;
    size_t next = 0;  // (the report has them in the stack's order)
    // The last part of a name: the report has "Shape/area" and "solve>helper" where the stack may have "Shape.area" and "helper".
    const auto last_part = [](std::string_view n) { return n.substr(n.find_last_of("./>") == std::string_view::npos ? 0 : n.find_last_of("./>") + 1); };
    for (size_t at = 0; at <= report.size();) {
        const size_t nl = std::min(report.find('\n', at), report.size());
        const std::string_view line = report.substr(at, nl - at), words = trim(line);
        std::string path;
        std::string_view name, number;
        const size_t lines = syntax_place(report.substr(at), &path, &number);
        for (size_t k = 1; k < lines; ++k) at = std::min(report.find('\n', at), report.size()) + 1;
        at = std::min(report.find('\n', at), report.size()) + 1;
        out.resize(out.size() + std::max<size_t>(lines, 1));
        if (lines) {
            // (the place found below)
        } else if (words.starts_with("Error in ") || words.starts_with("Error using ")) {
            const size_t l = words.rfind(" (line ");
            if (l == std::string_view::npos) continue;
            const size_t from = words.starts_with("Error in ") ? 9 : 12;
            name = words.substr(from, l - from), number = words.substr(l + 7);
        } else if (const size_t l = words.find(" at line "); line.starts_with("    ") && l != std::string_view::npos && words.contains(" column ")) {
            name = words.substr(0, l), number = words.substr(l + 9);
        } else {
            continue;
        }
        const u32 n = static_cast<u32>(std::max(0, std::atoi(std::string(number.substr(0, 9)).c_str())));
        for (size_t k = next; k < places.size(); ++k) {
            const MatlabPlace& p = places[k];
            if (p.line != n || p.file.empty() || (lines ? unspaced(p.name) != path : last_part(p.name) != last_part(name))) continue;
            std::fill(out.end() - static_cast<std::ptrdiff_t>(std::max<size_t>(lines, 1)), out.end(), p.file + ":" + std::to_string(p.line));
            next = k + 1;
            break;
        }
    }
    return out;
}

void MatlabStream::feed(std::string_view bytes, std::vector<MatlabSaid>* out) {
    part_ += bytes;
    size_t at = 0;
    for (;;) {
        const size_t nl = part_.find('\n', at);
        if (nl == std::string::npos) break;
        std::string_view l(part_.data() + at, nl - at);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        // (A prompt and then what the next command printed, on one line:
        // MATLAB wrote ">> " and then, the line read, its output. While
        // what was asked is not over, only where its mark follows: a line a
        // program prints may start with ">> " as well.)
        std::vector<MatlabSaid> first;
        std::string_view after = l;
        while (const size_t n = prompt_at(after, octave_)) {
            first.push_back({MatlabSaid::kPrompt, {}, {}, 0, n > 3});
            after.remove_prefix(n);
        }
        if (id_.empty() || after.starts_with('\x01')) {
            prompted(first, out);
            l = after;
        }
        // (A mark written in the middle of a line, a figure's drawn from a
        // timer while the program had written part of one: the line goes on
        // after it. Any other mark there: a command's output that ended
        // without a newline, which is a line of its own before it.)
        if (const size_t mark = l.find('\x01'); mark != std::string_view::npos && mark > 0) {
            held_ += l.substr(0, mark);
            if (l.size() > mark + 1 && l[mark + 1] != 'L') line(std::exchange(held_, {}), out);
            line(l.substr(mark), out);
        } else if (!held_.empty() && !l.starts_with('\x01')) {
            line(std::exchange(held_, {}) + std::string(l), out);
        } else {
            if (!held_.empty() && l.size() > 1 && l[1] != 'L') line(std::exchange(held_, {}), out);
            line(l, out);
        }
        at = nl + 1;
    }
    part_.erase(0, at);
    // What is left: a prompt (MATLAB is waiting), or a line not ended yet.
    // (Or several, one after another: Ctrl+C, and then a line that prints
    // nothing. Each now: one kept back would seem the end of what is asked next.)
    std::vector<MatlabSaid> prompts;
    for (std::string_view rest = part_; !rest.empty();) {
        const size_t end = std::min(rest.find("> "), rest.size() - 1) + 1;  // (as far as this one's "> ")
        const std::string_view one = rest.substr(0, std::min(end + 1, rest.size()));
        bool stopped = false;
        if (!prompt_of(one, octave_, &stopped)) return;
        prompts.push_back({MatlabSaid::kPrompt, {}, {}, 0, stopped});
        rest.remove_prefix(one.size());
    }
    prompted(prompts, out);
    part_.clear();
}

void MatlabStream::prompted(const std::vector<MatlabSaid>& prompts, std::vector<MatlabSaid>* out) {
    out->insert(out->end(), prompts.begin(), prompts.end());
    if (std::ranges::any_of(prompts, [](const MatlabSaid& p) { return !p.stopped; })) id_.clear();  // (at >> again: nothing asked is still open)
}

std::string matlab_quote(std::string_view s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\'') out += "''";
        else if (c == '\n') out += "' newline '";  // (never in what blit sends: a path, a name)
        else out += c;
    }
    return out + "'";
}

std::string matlab_eval_line(std::string_view id, bool stop_on_error) {
    const std::string q = matlab_quote(id);
    if (stop_on_error) return "eval(blit_session('eval', " + q + ")); blit_session('done', 0);\n";
    return "try, eval(blit_session('eval', " + q + ")); blit_session('done', 0); catch blit_err_, blit_session('done', blit_err_); clear blit_err_, end\n";
}

std::string matlab_section(std::string_view code, std::string_view script) {
    // The first line that starts with `function`, in the text and its number.
    auto functions = [](std::string_view s, size_t* line) {
        *line = 0;
        for (size_t at = 0; at < s.size(); ++*line) {
            const size_t nl = std::min(s.find('\n', at), s.size() - 1), w = std::min(s.find_first_not_of(" \t", at), s.size());
            if (s.substr(w).starts_with("function") && (w + 8 >= s.size() || s[w + 8] == ' ' || s[w + 8] == '\t')) return at;
            at = nl + 1;
        }
        return s.size();
    };
    size_t line = 0, lines = 0;
    const size_t from = functions(script, &line);
    std::string out(code);
    if (from == script.size() || functions(code, &lines) < code.size()) return out;
    if (!out.empty() && out.back() != '\n') out += '\n';
    for (lines = static_cast<size_t>(std::ranges::count(out, '\n')); lines < line; ++lines) out += '\n';
    for (size_t at = from; at < script.size();) {
        const size_t nl = std::min(script.find('\n', at), script.size());
        out += "%blit-function " + std::string(script.substr(at, nl - at)) + "\n";
        at = nl + 1;
    }
    return out;
}

std::string matlab_cell(std::string_view code, const std::vector<std::string>& before) {
    const std::vector<CellFunction> own = functions_in(code);
    std::set<std::string, std::less<>> said;
    std::string out, more;
    const auto add = [&](const CellFunction& f, std::string_view of) {
        if (!said.insert(f.name).second) return;
        more += "%blit-function %% " + f.name + "\n";
        for (size_t at = f.from; at < f.to;) {
            const size_t nl = std::min(of.find('\n', at), f.to);
            more += "%blit-function " + std::string(of.substr(at, nl - at)) + "\n";
            at = nl + 1;
        }
    };
    // (Their lines left empty, so that an error's are the cell's own.)
    size_t at = 0;
    for (const CellFunction& f : own) {
        out += code.substr(at, f.from - at);
        out.append(static_cast<size_t>(std::ranges::count(code.substr(f.from, f.to - f.from), '\n')), '\n');
        at = f.to;
    }
    out += code.substr(at);
    for (const CellFunction& f : own | std::views::reverse) add(f, code);
    for (const std::string& b : before | std::views::reverse)
        for (const CellFunction& f : functions_in(b) | std::views::reverse) add(f, b);
    if (more.empty()) return out;
    return out + (out.ends_with('\n') ? "" : "\n") + more;
}

std::string matlab_ask_line(std::string_view id, std::string_view what, const std::vector<std::string>& args) {
    std::string out = "blit_session('ask', " + matlab_quote(id) + ", " + matlab_quote(what);
    for (const std::string& a : args) out += ", " + matlab_quote(a);
    return out + ");\n";
}

bool matlab_debug_command(std::string_view line) {
    line = trim(line);
    while (!line.empty() && line.back() == ';') line.remove_suffix(1);
    line = trim(line);
    const std::string_view word = line.substr(0, line.find_first_of(" \t("));
    for (const std::string_view w : {"dbstep", "dbcont", "dbquit", "dbup", "dbdown", "return"})
        if (word == w) return true;
    return false;
}

// ---------------------------------------------------------------- matlab.unittest's diagnostics

namespace {

bool rule(std::string_view l) {
    l = trim(l);
    return l.size() >= 3 && l.find_first_not_of('-') == std::string_view::npos;
}

// The numbers in a value as MATLAB displays it ("     1     5     3", a
// "Columns 1 through 8" heading left out); false if anything else is in it.
bool numbers_of(const std::vector<std::string>& block, std::vector<double>* out) {
    for (const std::string& l : block) {
        const std::string_view t = trim(l);
        if (t.empty() || t.starts_with("Columns ") || t.starts_with("Column ")) continue;
        const char* p = l.c_str();
        while (*p) {
            while (*p == ' ' || *p == '\t') ++p;
            if (!*p) break;
            char* end = nullptr;
            const double v = std::strtod(p, &end);
            if (end == p) return false;
            out->push_back(v);
            p = end;
        }
    }
    return !out->empty();
}

std::string num(double v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}

}  // namespace

bool matlab_test_diff(std::string_view diagnostic, MatlabDiff* out) {
    const std::vector<std::string_view> ls = str_lines(diagnostic);
    std::vector<std::string> actual, expected, table;
    int in = 0;  // 1 actual, 2 expected, 3 the failure table
    size_t indent = 0;
    for (const std::string_view raw : ls) {
        const std::string_view t = trim(raw);
        if (t == "Actual Value:" || t == "Actual Value :") {
            in = 1, indent = raw.find_first_not_of(" \t");
            continue;
        }
        if (t == "Expected Value:" || t == "Expected Value :") {
            in = 2, indent = raw.find_first_not_of(" \t");
            continue;
        }
        if (t.starts_with("--> Failure table:")) {
            in = 3, indent = raw.find_first_not_of(" \t");
            continue;
        }
        if (t.starts_with("-->") && t.find("olerance") != std::string_view::npos && out->tolerance.empty()) {
            out->tolerance = std::string(trim(t.substr(3)));
            continue;
        }
        if (in == 0) continue;
        // (A block ends at a rule, a heading, or a line no further in than the heading's.)
        const size_t at = raw.find_first_not_of(" \t");
        if (rule(raw) || t.starts_with("-->") || t == "Stack Information:" || (at != std::string_view::npos && at <= indent && !t.empty() && in != 3)) {
            in = 0;
            continue;
        }
        if (in == 3 && at != std::string_view::npos && at <= indent) {
            in = 0;
            continue;
        }
        std::string l(raw.size() > indent ? raw.substr(indent) : std::string_view{});
        (in == 1 ? actual : in == 2 ? expected : table).push_back(std::move(l));
    }
    auto block = [](std::vector<std::string> b) {
        while (!b.empty() && trim(b.back()).empty()) b.pop_back();
        while (!b.empty() && trim(b.front()).empty()) b.erase(b.begin());
        std::string s;
        for (const std::string& l : b) s += l + "\n";
        if (!s.empty()) s.pop_back();
        return s;
    };
    if (actual.empty() && expected.empty()) return false;
    out->actual = block(actual);
    out->expected = block(expected);
    // The failure table's rows (its heading and its rule left out), else the
    // numbers that differ worked out from the two values.
    bool head = false;
    for (const std::string& l : table) {
        const std::string_view t = trim(l);
        if (t.empty()) continue;
        if (!head) {
            if (t.find("Actual") != std::string_view::npos) head = true, out->rows.push_back("index  actual  expected  difference");
            continue;
        }
        if (t.find_first_not_of("_ ") == std::string_view::npos) continue;
        // (Its columns as words: Index Actual Expected Error RelativeError ...; a row without an index: one value)
        std::vector<std::string> w;
        for (size_t a = 0; a < t.size();) {
            while (a < t.size() && t[a] == ' ') ++a;
            const size_t b = t.find(' ', a);
            if (a < t.size()) w.emplace_back(t.substr(a, (b == std::string_view::npos ? t.size() : b) - a));
            a = b == std::string_view::npos ? t.size() : b;
        }
        if (w.size() >= 4) out->rows.push_back(w[0] + "  " + w[1] + "  " + w[2] + "  " + w[3]);
        else if (w.size() == 3) out->rows.push_back("1  " + w[0] + "  " + w[1] + "  " + w[2]);
    }
    if (out->rows.empty()) {
        std::vector<double> a, e;
        if (numbers_of(actual, &a) && numbers_of(expected, &e) && a.size() == e.size()) {
            for (size_t i = 0; i < a.size(); ++i)
                if (!(a[i] == e[i] || (std::isnan(a[i]) && std::isnan(e[i])))) {
                    if (out->rows.empty()) out->rows.push_back("index  actual  expected  difference");
                    out->rows.push_back(std::to_string(i + 1) + "  " + num(a[i]) + "  " + num(e[i]) + "  " + num(a[i] - e[i]));
                }
        }
    }
    return true;
}

}  // namespace blit

// ---------------------------------------------------------------- blit_session.m

namespace blit {

namespace {

// What drawing a figure takes, a run's and the kept MATLAB's alike. (Ends
// blit_session.m, and a run's blit_figures.m.)
constexpr const char* kPicture = R"M(% The figure as a PNG, w by h of the tab's pixels: print, which lays it out
% at that size; but a figure with a 3-D view or transforms (the Robotics
% Toolbox's show(robot), view(2) over a 3-D scene) as it is rendered
% (getframe), as print left the robot's links out and the view as it was.
function picture(f, png, w, h, scale, ppi)
rendered = false;
ax = findobj(f, 'Type', 'axes');
for i = 1:numel(ax)
    [az, el] = view(ax(i));
    if el ~= 90 || az ~= 0 || ~isempty(findobj(ax(i), 'Type', 'hgtransform')) || ~isempty(findobj(ax(i), 'Type', 'light'))
        rendered = true;
    end
end
if rendered
    u = f.Units;
    f.Units = 'pixels';
    was = f.Position;
    done = false;
    try
        f.Position(3:4) = [w h] / scale;
        drawnow nocallbacks  % (its new size drawn: once an app's figure was printed, getframe waited for that for good)
        frame = getframe(f);
        imwrite(frame.cdata, png);
        done = true;
    catch
    end
    f.Position = was;  % (it may stay open: its size as it was)
    f.Units = u;
    if done
        return
    end
end
print(f, png, '-dpng', sprintf('-r%d', round(ppi * scale)));
end

% What a figure is called: its name, else its whole title (sgtitle's, a
% tiled layout's), else its first axes' title, else its number.
function called = figure_title(f)
called = f.Name;
if ~isempty(called)
    return
end
of = {};
try
    whole = [findall(f, 'Type', 'subplottext'); findall(f, 'Type', 'tiledlayout')];
    for i = 1:numel(whole)
        of{end + 1} = whole(i); %#ok<AGROW>
    end
catch
end
% (Polar and geographic axes and charts, a heatmap or a stacked plot, too: none is of the type axes.)
ax = findobj(f, '-isa', 'matlab.graphics.axis.AbstractAxes', '-or', '-isa', 'matlab.graphics.chart.Chart');
if ~isempty(ax)
    of{end + 1} = ax(end);  % (the first made: findobj lists the newest first)
end
for i = 1:numel(of)
    if isprop(of{i}, 'String')
        said = of{i}.String;
    elseif ~isprop(of{i}, 'Title')
        continue
    elseif isobject(of{i}.Title) && isprop(of{i}.Title, 'String')
        said = of{i}.Title.String;
    else
        said = of{i}.Title;  % (a chart's own: text)
    end
    if iscell(said)
        said = strjoin(said, ' ');
    end
    called = strtrim(char(said));
    if ~isempty(called)
        return
    end
end
called = sprintf('Figure %d', max([0 double(f.Number)]));  % (an app's has none)
end

% The figures drawn as the code goes, by `draw`, which a timer calls at the
% code's drawnow and pause calls. The timer starts with the first figure, and
% not before MATLAB has drawn one: the first takes it seconds, in which it
% runs timers, and a figure printed from one of them then never ended, nor
% did the drawnow it was in (R2026b).
function live_start(draw)
live_stop();
try
    if ~isempty(getappdata(groot, 'blit_drawn')) && ~isempty(findall(groot, 'Type', 'figure'))
        live_timer(draw);
        return
    end
    was = [];
    if isfield(get(groot, 'default'), 'defaultFigureCreateFcn')
        was = get(groot, 'DefaultFigureCreateFcn');
    end
    setappdata(groot, 'blit_create', {was});
    set(groot, 'DefaultFigureCreateFcn', @(f, e) live_first(f, e, draw));
catch
end
end

% The first figure is being made: one of blit's own drawn, out of sight, and
% then the timer started.
function live_first(f, e, draw)
was = live_unhook();
f.CreateFcn = was;
try
    if isempty(getappdata(groot, 'blit_drawn'))
        own = figure('Visible', 'off', 'IntegerHandle', 'off', 'HandleVisibility', 'off', 'CreateFcn', '');
        axes('Parent', own);
        drawnow
        delete(own);
        setappdata(groot, 'blit_drawn', true);
    end
    live_timer(draw);
catch
end
if ~isempty(was)
    hgfeval(was, f, e);  % (the user's own default)
end
end

function live_timer(draw)
start(timer('Name', 'blit_live', 'ExecutionMode', 'fixedSpacing', 'Period', 0.25, 'StartDelay', 0.25, 'BusyMode', 'drop', 'TimerFcn', @(~, ~) live_draw(draw)));
end

% (It may come as MATLAB is making or clearing a plot, which then warns of a
% scene that isn't whole: nothing the code did, and the next picture is right.)
function live_draw(draw)
[said, id] = lastwarn;
was = warning('off', 'all');
draw();
warning(was);
lastwarn(said, id);
end

% (Stopped before it is deleted: MATLAB warns of one deleted as it runs.)
function live_stop()
try
    live_unhook();
    t = timerfindall('Name', 'blit_live');
    if ~isempty(t)
        stop(t);
        delete(t);
    end
catch
end
end

% What a new figure calls as the user has it set, put back.
function was = live_unhook()
was = '';
had = getappdata(groot, 'blit_create');
if isempty(had)
    return
end
rmappdata(groot, 'blit_create');
now = get(groot, 'DefaultFigureCreateFcn');
if ~isa(now, 'function_handle') || ~contains(func2str(now), 'live_first(')
    was = now;  % (set by the code itself since)
elseif isempty(had{1})
    set(groot, 'DefaultFigureCreateFcn', 'remove');
else
    was = had{1};
    set(groot, 'DefaultFigureCreateFcn', was);
end
end
)M";

// What a MATLAB blit keeps at its prompt runs. Each line blit (or a run of
// blit_matlab_run.sh) writes to its input is run at the prompt:
//   blit_run_ = blit_session('run', JOB); try, eval(blit_run_); blit_session('ran', 0);
//     catch blit_err_, blit_session('ran', blit_err_); end
//   (a run of `matlab -batch`: as a MATLAB of its own would run it; its
//   output to JOB's .out, how it ended to its .done; then the workspace,
//   the globals, the figures cleared and the path, the warnings and the
//   folder as they were)
//   try, eval(blit_session('eval', ID)); blit_session('done', 0); catch ...
//   (the console's line or a section: FOLDER/ID.m's code run where the
//   prompt is, the base workspace or the frame the debugger is in; each
//   figure it drew or changed exported, as a picture)
//   blit_session('ask', ID, WHAT, ...)
//   (the workspace's variables, a value as a MAT-file, the path, the
//   functions that shadow MATLAB's, the call stack, figures' new limits,
//   an export, publish, the parallel pool, a cluster's batch jobs)
// Each of blit's framed by marks (char(1) and B, X, F or E, and its ID).
constexpr const char* kBlitSession = R"M(function varargout = blit_session(varargin)
%BLIT_SESSION blit's MATLAB, kept at its prompt for runs and blit's console (written by blit).
varargout = {};  % (given only where it is asked for: else it would be the workspace's ans)
out = '';
s = getappdata(groot, 'blit_session');  % (where clear all does not reach)
if nargin == 3 && strcmp(varargin{1}, 'start')  % (blit_session('start', FOLDER, OWNER): not a verb's ('done', 0) taken for it)
    s = struct('folder', varargin{2}, 'owner', varargin{3}, 'home', pwd, 'path', path, 'warnings', warning, 'run', '', 'id', '', 'marks', {{}});
    set(groot, 'DefaultFigureVisible', 'off');
    setappdata(groot, 'blit_session', s);
    part = fullfile(s.folder, 'ready.part');
    fid = fopen(part, 'w');
    fprintf(fid, '%d\n', feature('getpid'));
    fclose(fid);
    movefile(part, fullfile(s.folder, 'ready'));
    return
end
switch varargin{1}
    case 'run'
        job = varargin{2};
        lines = splitlines(fileread(job));
        delete(job);
        s.run = job(1:end - 4);
        setappdata(groot, 'blit_session', s);
        if numel(lines) < 3
            lines{3} = '';
        end
        setenv('BLIT_PLOTS', lines{2});
        cd(lines{1});
        rehash;
        rng('default');
        diary([s.run '.out']);
        out = strjoin(lines(3:end), newline);
        % (Its figures drawn into the Plots tab as it goes, from a timer that
        % runs at its drawnow and pause calls: an animation plays there, not
        % only its last frame.)
        if ~isempty(lines{2})
            live_start(@live_figures);
        end
        % (A statement that ends MATLAB, as a -batch run's exit(STATUS) does:
        % the run ends there with that status, and this MATLAB stays. It ended
        % the MATLAB kept here, and a passing test was said to have failed.)
        out = exits_said(out);
    case 'exit'
        status = 0;
        if nargin > 1 && ~isempty(varargin{2}) && (isnumeric(varargin{2}) || islogical(varargin{2}))
            status = double(varargin{2}(1));
        end
        error('blit:exit', '%d', status);
    case {'ran', 'interrupted'}
        if isempty(s.run)
            return
        end
        failed = 130;
        if strcmp(varargin{1}, 'ran')
            failed = double(isa(varargin{2}, 'MException'));
            if failed && strcmp(varargin{2}.identifier, 'blit:exit')  % (exit(STATUS): its status, nothing to report)
                failed = str2double(varargin{2}.message);
            elseif failed
                fprintf(2, '%s\n', getReport(varargin{2}, 'extended', 'hyperlinks', 'off'));
            end
        end
        live_stop();
        try
            figs = findall(groot, 'Type', 'figure');  % (a figure kept open: the next run's picture its own)
            for k = 1:numel(figs)
                if isappdata(figs(k), 'blit_live')
                    rmappdata(figs(k), 'blit_live');
                end
            end
        catch
        end
        diary off
        evalin('base', 'clear');
        clear global
        clear functions
        close all force
        path(s.path);
        warning(s.warnings);
        cd(s.home);
        done = s.run;
        s.run = '';
        setappdata(groot, 'blit_session', s);
        fid = fopen([done '.part'], 'w');
        fprintf(fid, '%d\n', failed);
        fclose(fid);
        movefile([done '.part'], [done '.done']);
    case 'eval'
        s.id = varargin{2};
        s.marks = figure_marks();
        setappdata(groot, 'blit_session', s);
        fprintf('\001B%s\n', s.id);
        file = fullfile(s.folder, [s.id '.m']);
        out = fileread(file);
        delete(file);
        cell_functions(fullfile(s.folder, 'cell'), out);
        % (Its figures drawn into the Plots tab as it goes, as a run's are;
        % not where MATLAB stops at errors that are caught, as the timer's are.)
        live_stop();
        try
            stops = dbstatus('-completenames');
            if ~any(strcmp({stops.cond}, 'caught error'))
                live_start(@live_eval);
            end
        catch
        end
    case 'done'
        status = 0;
        if isa(varargin{2}, 'MException')
            status = 1;
            said = regexp(varargin{2}.message, '^(?:Error: )?File: (.+?)\s+Line: (\d+) ', 'tokens', 'once');  % (a file that cannot be read: not in the stack)
            if ~isempty(said)
                file = which(said{1});
                if isempty(file)
                    file = said{1};
                end
                fprintf('\001P%s %s %s|%s\n', s.id, said{2}, said{1}, file);
            end
            for at = reshape(varargin{2}.stack, 1, [])
                fprintf('\001P%s %d %s|%s\n', s.id, at.line, at.name, at.file);
            end
            said = getReport(varargin{2}, 'extended', 'hyperlinks', 'off');
            if isempty(varargin{2}.stack)
                said = regexprep(said, '^Error using eval\s*\n', '');  % (blit's eval: at MATLAB's own prompt there is none)
            end
            fprintf('\001X%s\n%s\n', s.id, said);
        end
        live_stop();
        export_figures(s, s.id, s.marks, 'F');
        fprintf('\001E%s %d\n', s.id, status);
    case 'ask'
        id = varargin{2};
        what = varargin{3};
        args = varargin(4:end);
        fprintf('\001B%s\n', id);
        status = 0;
        try
            % (What is where the prompt is, the caller's: read here, not in a function below.)
            here = struct('names', {{}}, 'values', {{}});
            if strcmp(what, 'complete')  % (WORD: the names there are; what WORD's own names are looked for in)
                here.names = evalin('caller', 'who');
                base = strtok(args{1}, '.');
                if any(args{1} == '.') && any(strcmp(here.names, base))
                    here.values = {evalin('caller', base)};
                end
            elseif any(strcmp(what, {'vars', 'value', 'children', 'copy', 'filters'}))
                if any(strcmp(what, {'vars', 'filters'}))
                    here.names = evalin('caller', 'who');
                elseif strcmp(what, 'copy')
                    all_ = evalin('caller', 'whos');  % (FILE, PATHS, NAMES...: those there are, none over 64 MB)
                    here.names = intersect({all_([all_.bytes] <= 64e6).name}, args(3:end));
                else
                    here.names = args(1);
                end
                here.values = cell(size(here.names));
                for k = 1:numel(here.names)
                    here.values{k} = evalin('caller', here.names{k});
                end
            end
            ask(s, id, what, args, here);
        catch err
            status = 1;
            fprintf('\001X%s\n%s\n', id, err.message);
        end
        fprintf('\001E%s %d\n', id, status);
    case 'hit'  % (a breakpoint's hit count, the debug adapter's condition: true from the Nth time it is met on)
        hits = getappdata(groot, 'blit_hits');
        if isempty(hits)
            hits = containers.Map();
        end
        n = 1;
        if isKey(hits, varargin{2})
            n = hits(varargin{2}) + 1;
        end
        hits(varargin{2}) = n;
        setappdata(groot, 'blit_hits', hits);
        out = n >= varargin{3};
    case 'log'  % (a logpoint, the debug adapter's condition: its message said, each {expression} the caller's value; never a stop)
        msg = varargin{2};
        text = '';
        while true
            [a, b] = regexp(msg, '\{[^{}]*\}', 'once');
            if isempty(a)
                break
            end
            try
                v = evalin('caller', msg(a + 1:b - 1));
                if ischar(v) || isstring(v)
                    v = char(v);
                elseif (isnumeric(v) || islogical(v)) && isscalar(v)
                    v = num2str(v);
                else
                    v = strtrim(evalc('disp(v)'));
                end
            catch err
                v = ['<' err.message '>'];
            end
            text = [text msg(1:a - 1) v]; %#ok<AGROW>
            msg = msg(b + 1:end);
        end
        fprintf('%s\n', [text msg]);
        out = false;
end
if nargout > 0
    varargout = {out};
end
end

% The names that go on from what is typed: a variable's or a function's (each
% folder of the path looked in, a package's folders in it), a field's of the
% struct, table or object before the last point.
function found = completions(typed, here)
found = {};
parts = strsplit(typed, '.');
last = parts{end};
if ~isempty(here.values)
    v = here.values{1};
    for k = 2:numel(parts) - 1
        if ~(numel(v) == 1 && (isstruct(v) || isobject(v)))
            return
        end
        v = v.(parts{k});
    end
    if isstruct(v)
        found = fieldnames(v);
    elseif istable(v) || istimetable(v)
        found = v.Properties.VariableNames;
    elseif isobject(v)
        found = properties(v);
    end
else
    inside = '';
    if isscalar(parts)
        found = [reshape(here.names, 1, []), builtins()];
    else
        inside = strjoin(strcat('+', parts(1:end - 1)), filesep);
    end
    found = reshape(found, 1, []);
    ends = {'.m', '.mlx', '.p', '.mlapp', ['.' mexext]};
    folders = [{pwd}, strsplit(path, pathsep)];
    for k = 1:numel(folders)
        files = [dir(fullfile(folders{k}, inside, [last '*'])); dir(fullfile(folders{k}, inside, ['+' last '*']))];
        for j = 1:numel(files)
            [~, name, e] = fileparts(files(j).name);
            if files(j).isdir && startsWith(name, '+')
                found{end + 1} = name(2:end); %#ok<AGROW>
            elseif ~files(j).isdir && any(strcmp(e, ends)) && ~strcmp(name, 'Contents')
                found{end + 1} = name; %#ok<AGROW>
            end
        end
    end
    if isempty(found) && ~isempty(inside)
        found = package_names(strjoin(parts(1:end - 1), '.'));
    end
end
found = unique(reshape(found, 1, []));
found = found(startsWith(found, last) & ~startsWith(found, 'blit_') & cellfun(@isvarname, found));
found = found(1:min(end, 1000));
end

% The functions that are MATLAB's own and in no file (plot, sort, zeros): the
% names its folders' contents and signatures have that MATLAB says are
% built in, looked for once.
function names = builtins()
names = getappdata(groot, 'blit_builtins');
if ~isempty(names)
    return
end
folders = strsplit(path, pathsep);
folders = folders(startsWith(folders, fullfile(matlabroot, 'toolbox')));
words = {};
for k = 1:numel(folders)
    for file = {fullfile(folders{k}, 'Contents.m'), fullfile(folders{k}, 'resources', 'functionSignatures.json')}
        if isfile(file{1})
            words = [words, unique(regexp(fileread(file{1}), '\<[a-zA-Z]\w*', 'match'))]; %#ok<AGROW>
        end
    end
end
words = unique(words);
names = [{'containers'}, words(cellfun(@(w) exist(w, 'builtin') == 5, words))];
setappdata(groot, 'blit_builtins', names);
end

% What is in a package that is in no folder (containers.Map).
function names = package_names(package)
names = {};
try
    p = meta.package.fromName(package);
    if ~isempty(p)
        names = [{p.ClassList.Name}, {p.FunctionList.Name}, {p.PackageList.Name}];
        names = regexprep(names, '^.*\.', '');
    end
catch
end
end

function ask(s, id, what, args, here)
answer = fullfile(s.folder, [id '.json']);
switch what
    case 'vars'
        rows = cell(1, numel(here.names));
        for k = 1:numel(here.names)
            v = here.values{k};
            r = struct('name', here.names{k}, 'size', size_text(v), 'class', class(v), 'min', '', 'max', '', 'mean', '', 'value', glance(v));
            if (isnumeric(v) || islogical(v)) && ~isempty(v) && isreal(v) && numel(v) <= 5e7
                d = double(full(v(:)));
                r.min = num2str(min(d), 6);
                r.max = num2str(max(d), 6);
                r.mean = num2str(mean(d, 'omitnan'), 6);
            end
            rows{k} = r;
        end
        write_text(answer, jsonencode(rows));
    case 'complete'
        write_text(answer, jsonencode(completions(args{1}, here)));
    case 'copy'
        S = struct();
        for k = 1:numel(here.names)
            S.(here.names{k}) = here.values{k};
        end
        if exist(args{1}, 'file'), delete(args{1}); end
        if ~isempty(here.names), save(args{1}, '-struct', 'S', '-v7'); end
        write_text(args{2}, path);
        write_text(answer, jsonencode(here.names));
    case 'filters'
        rows = {};
        for k = 1:numel(here.names)
            try
                r = filter_of(here.values{k});
            catch
                r = []; % (a class that will not say)
            end
            if ~isempty(r)
                r.name = here.names{k};
                rows{end + 1} = r; %#ok<AGROW>
            end
        end
        if all(ismember({'z', 'p', 'k'}, here.names))
            pick = @(n) here.values{strcmp(here.names, n)};
            r = zpk_of(pick('z'), pick('p'), pick('k'));
            if ~isempty(r)
                r.name = 'zpk';
                rows{end + 1} = r;
            end
        end
        write_text(answer, jsonencode(rows));
    case 'value'
        v = here.values{1};
        if numel(args) > 1 && ~isempty(args{2})
            parts = strsplit(args{2}, ',');
            subs = cell(1, numel(parts));
            for k = 1:numel(parts)
                p = strtrim(parts{k});
                if strcmp(p, ':')
                    subs{k} = ':';
                else
                    subs{k} = str2num(p); %#ok<ST2NM>
                end
            end
            v = v(subs{:});
        end
        name = matlab.lang.makeValidName(args{1});
        folder = fullfile(s.folder, 'values', id);
        mkdir(folder);
        S.(name) = plain(v, 0);
        file = fullfile(folder, [name '.mat']);
        save(file, '-struct', 'S', '-v7');
        write_text(answer, jsonencode(struct('path', file, 'size', size_text(v), 'class', class(here.values{1}), 'dims', size(here.values{1}))));
    case 'children'
        v = here.values{1};
        e = args{1};
        rows = {};
        if isstruct(v) && isscalar(v)
            f = fieldnames(v);
            for k = 1:numel(f)
                rows{end + 1} = kid(f{k}, [e '.' f{k}], v.(f{k})); %#ok<AGROW>
            end
        elseif isstruct(v)
            for k = 1:min(numel(v), 100)
                rows{end + 1} = kid(sprintf('(%d)', k), sprintf('%s(%d)', e, k), v(k)); %#ok<AGROW>
            end
        elseif iscell(v)
            for k = 1:min(numel(v), 100)
                rows{end + 1} = kid(sprintf('{%d}', k), sprintf('%s{%d}', e, k), v{k}); %#ok<AGROW>
            end
        elseif isobject(v) && numel(v) == 1
            p = properties(v);
            for k = 1:numel(p)
                rows{end + 1} = kid(p{k}, [e '.' p{k}], v.(p{k})); %#ok<AGROW>
            end
        end
        write_text(answer, jsonencode(rows));
    case 'stack'
        [st, at] = dbstack('-completenames');
        me = [mfilename('fullpath') '.m'];
        keep = ~strcmp({st.file}, me);
        at = at - sum(~keep(1:min(at, end)));
        st = st(keep);
        frames = cell(1, numel(st));
        for k = 1:numel(st)
            frames{k} = struct('name', st(k).name, 'file', st(k).file, 'line', st(k).line);
        end
        write_text(answer, jsonencode(struct('frames', {frames}, 'current', max(at, 1))));
    case 'path'
        write_text(answer, jsonencode(struct('path', {strsplit(path, pathsep)}, 'initial', {strsplit(s.path, pathsep)}, 'pwd', pwd)));
    case 'breaks'  % (the lines MATLAB has breakpoints on in a file: where the debug adapter's dbstop put them)
        b = dbstatus(args{1});
        lines = [];
        for k = 1:numel(b)
            lines = [lines, reshape(b(k).line, 1, [])]; %#ok<AGROW>
        end
        write_text(answer, jsonencode(struct('lines', {num2cell(unique(lines))})));
    case 'shadows'
        root = args{1};
        files = dir(fullfile(root, '**', '*.m'));
        rows = {};
        for k = 1:numel(files)
            [~, n] = fileparts(files(k).name);
            mine = fullfile(files(k).folder, files(k).name);
            % (A package's, a class's and a private one hide none of that name, and no class's method is hidden.)
            if ~isempty(regexp(mine(numel(root) + 1:end), '[\\/]([+@]|private[\\/])', 'once'))
                continue
            end
            w = which('-all', n);
            if numel(w) < 2
                continue
            end
            others = w(~startsWith(w, root) & ~strcmp(w, mine) & cellfun(@isempty, regexp(w, '[\\/](@|private[\\/])| is a ', 'once')));
            if ~isempty(others)
                rows{end + 1} = struct('name', n, 'file', mine, 'shadows', {others(:)'}); %#ok<AGROW>
            end
        end
        write_text(answer, jsonencode(rows));
    case 'figures'
        figs = findall(groot, 'Type', 'figure');
        for k = 1:numel(figs)
            f = figs(k);
            name = getappdata(f, 'blit_name');
            if isempty(name)
                continue
            end
            folder = getappdata(f, 'blit_folder');
            in = fullfile(folder, [name '.in']);
            if ~isfile(in)
                continue
            end
            said = splitlines(fileread(in));
            from = getappdata(f, 'blit_in');
            if isempty(from)
                from = 0;
            end
            setappdata(f, 'blit_in', numel(said) - 1);  % (the last is what follows the last line's end: nothing yet)
            ax = axes_of(f);
            gone = false;
            for j = from + 1:numel(said)
                w = strsplit(strtrim(said{j}));
                if strcmp(w{1}, 'lim') && numel(w) == 6
                    i = str2double(w{2}) + 1;
                    if i >= 1 && i <= numel(ax)
                        ax(i).XLim = [str2double(w{3}) str2double(w{4})];
                        ax(i).YLim = [str2double(w{5}) str2double(w{6})];
                    end
                elseif strcmp(w{1}, 'home')
                    home = getappdata(f, 'blit_home');
                    for i = 1:min(numel(ax), size(home, 1))
                        ax(i).XLim = home(i, 1:2);
                        ax(i).YLim = home(i, 3:4);
                    end
                elseif strcmp(w{1}, 'close')
                    close(f);
                    gone = true;
                    break
                end
            end
            if ~gone
                export_one(s, f);
            end
        end
        write_text(answer, '[]');
    case 'export'
        % ('NAME' or 'gcf', PATH, png|svg|pdf, width and height in pixels, dots per inch)
        f = [];
        if strcmp(args{1}, 'gcf')
            f = get(groot, 'CurrentFigure');
        else
            figs = findall(groot, 'Type', 'figure');
            for k = 1:numel(figs)
                if strcmp(getappdata(figs(k), 'blit_name'), args{1})
                    f = figs(k);
                end
            end
        end
        if isempty(f)
            error('That figure is not open in this MATLAB any more');
        end
        w = str2double(args{4});
        h = str2double(args{5});
        dpi = str2double(args{6});
        f.PaperUnits = 'inches';
        f.PaperPositionMode = 'manual';
        f.PaperPosition = [0 0 w h] / dpi;
        f.PaperSize = [w h] / dpi;
        print(f, args{2}, ['-d' args{3}], sprintf('-r%d', round(dpi)));
        write_text(answer, jsonencode(struct('path', args{2})));
    case 'publish'
        p = publish(args{1}, 'format', args{2}, 'outputDir', args{3});
        write_text(answer, jsonencode(struct('path', p)));
    case 'codegen'
        % (FILE, ITS -ARGS as MATLAB, KIND: lib, ert (Embedded Coder's) or
        % mex, FOLDER) MATLAB Coder's C for the function, its messages and files
        [folder, fn] = fileparts(args{1});
        old = cd(folder);
        back = onCleanup(@() cd(old));
        switch args{3}
            case 'ert'
                cfg = coder.config('lib', 'ecoder', true);
            case 'mex'
                cfg = coder.config('mex');
            otherwise
                cfg = coder.config('lib');
        end
        if ~strcmp(args{3}, 'mex')
            cfg.TargetLang = 'C';
            cfg.GenCodeOnly = true;
            % (The lines of the function said in the C made from them: what "Go to the generated code" reads.)
            try
                cfg.GenerateComments = true;
                cfg.MATLABSourceComments = true;
                cfg.MATLABSourceCommentLineNumbers = true;
            catch
            end
            try
                cfg.GenerateExampleMain = 'DoNotGenerate';
            catch
            end
        end
        cfg.GenerateReport = true;
        inputs = eval(args{2});
        [info, failed] = codegen_info(cfg, fn, inputs, args{4});
        msgs = {};
        try
            for m = info.Messages(:)'
                r = struct('text', '', 'severity', '', 'file', '', 'line', 0);
                r.text = char(m.Text);
                r.severity = char(m.Type);
                try
                    r.file = char(m.File.Path);
                    of = char(m.File.Text);
                    r.line = 1 + nnz(of(1:min(end, double(m.StartIndex) - 1)) == newline);
                catch
                end
                msgs{end + 1} = r; %#ok<AGROW>
            end
        catch
        end
        report = fullfile(args{4}, 'html', 'report.mldatx');
        if ~isfile(report)
            report = '';
        end
        listed = [dir(fullfile(args{4}, '*.c')); dir(fullfile(args{4}, '*.h'))];
        write_text(answer, jsonencode(struct('folder', args{4}, 'error', failed, 'messages', {msgs}, 'files', {{listed.name}}, 'report', report)));
    case 'fixfloat'
        % (MODEL, FILE) the model run as designed and with every type double
        % in its place, each block's output logged; the numbers in FILE, one
        % double after another, and here where each signal's are
        write_text(answer, jsonencode(struct('signals', {fixfloat_run(args{1}, args{2})})));
    case 'depends'
        % (FILE) the files and products it needs, the Dependency Analyzer's
        [files, prods] = matlab.codetools.requiredFilesAndProducts(args{1});
        write_text(answer, jsonencode(struct('files', {cellstr(files)}, 'products', {products_of(prods)})));
    case 'needs'
        % (ROOT, 'PRODUCT=LICENCE|...') the products all of a project's code
        % needs, those installed, and which have a licence here
        code = [dir(fullfile(args{1}, '**', '*.m')); dir(fullfile(args{1}, '**', '*.mlx'))];
        code = fullfile({code.folder}, {code.name});
        rest = extractAfter(code, strlength(args{1}));
        code = code(~contains(rest, [filesep '.']));
        prods = [];
        failed = '';
        code = code(1:min(end, 2000));
        while ~isempty(code)
            try
                [~, prods] = matlab.codetools.requiredFilesAndProducts(code);
                break
            catch err
                % (One it cannot read, a syntax error's: the others' without it.)
                bad = cellfun(@(c) contains(err.message, [ c ]), code);
                if ~any(bad)
                    failed = err.message;
                    break
                end
                code = code(~bad);
            end
        end
        v = ver;
        here = cell(1, numel(v));
        for k = 1:numel(v)
            here{k} = struct('name', v(k).Name, 'version', v(k).Version);
        end
        pairs = strsplit(args{2}, '|');
        there = cell(1, numel(pairs));
        for k = 1:numel(pairs)
            p = strsplit(pairs{k}, '=');
            there{k} = struct('name', p{1}, 'there', double(license('test', p{2})));  % (asked, not taken)
        end
        used = license('inuse');
        write_text(answer, jsonencode(struct('products', {products_of(prods)}, 'installed', {here}, 'licensed', {there}, 'inuse', {{used.feature}}, 'error', failed)));
    case 'package'
        % (FOLDER, NAME, VERSION, IDENTIFIER, OUTPUT, a toolbox .prj or '')
        if ~isempty(args{6})
            opts = matlab.addons.toolbox.ToolboxOptions(args{6});
        else
            opts = matlab.addons.toolbox.ToolboxOptions(args{1}, args{4});
            opts.ToolboxName = args{2};
            opts.ToolboxVersion = args{3};
            files = string(opts.ToolboxFiles);
            rel = erase(files, string(args{1}) + filesep);
            keep = ~contains(filesep + rel, filesep + ".") & ~startsWith(rel, ["release" + filesep, "build" + filesep, "resources" + filesep + "project"]) & ~endsWith(rel, [".asv", ".mltbx"]);
            opts.ToolboxFiles = files(keep);
            if isempty(opts.ToolboxMatlabPath)
                opts.ToolboxMatlabPath = string(args{1});
            end
        end
        opts.OutputFile = args{5};
        code = cellstr(string(opts.ToolboxFiles));
        code = code(endsWith(code, {'.m', '.mlx'}));
        prods = [];
        if ~isempty(code)
            try
                [~, prods] = matlab.codetools.requiredFilesAndProducts(code);
            catch
            end
        end
        if ~isempty(prods) && isprop(opts, 'ProductDependencies')
            others = string({prods.Name});
            others = others(others ~= "MATLAB");
            if ~isempty(others)
                opts.ProductDependencies = others;
            end
        end
        matlab.addons.toolbox.packageToolbox(opts);
        write_text(answer, jsonencode(struct('path', char(opts.OutputFile), 'name', char(opts.ToolboxName), 'version', char(opts.ToolboxVersion), ...
            'files', {cellstr(string(opts.ToolboxFiles))}, 'products', {products_of(prods)})));
    case 'parallel'
        % (PROFILE or '' the default one, the NUMBERS of the jobs blit has whole) the pool and a cluster's jobs
        write_text(answer, jsonencode(parallel_now(args{1}, args{2})));
    case 'pool_start'
        % (PROFILE, how many WORKERS or '' the profile's own number)
        parallel_need();
        if isempty(args{2})
            parpool(args{1});
        else
            parpool(args{1}, str2double(args{2}));
        end
        write_text(answer, '{}');
    case 'pool_stop'
        parallel_need();
        delete(gcp('nocreate'));
        write_text(answer, '{}');
    case 'batch'
        % (FOLDER, NAME, PROFILE, workers of its own POOL, OUTPUTS or '' a script, INPUTS as MATLAB)
        parallel_need();
        old = cd(args{1});
        back = onCleanup(@() cd(old));
        c = parcluster(args{3});
        more = {};
        if str2double(args{4}) > 0
            more = {'Pool', str2double(args{4})};
        end
        if isempty(args{5})
            % (Nothing of the workspace sent: as a run of the file starts.)
            j = batch(c, args{2}, 'Workspace', struct(), more{:});
        else
            j = batch(c, args{2}, str2double(args{5}), evalin('base', args{6}), more{:});
        end
        try
            j.Name = args{2};
        catch
        end
        write_text(answer, jsonencode(struct('id', j.ID)));
    case 'job'
        % (PROFILE, NUMBER, log, results, cancel, delete or again)
        parallel_need();
        c = parcluster(args{1});
        j = findJob(c, 'ID', str2double(args{2}));
        if isempty(j)
            error('Batch job %s is not there any more', args{2});
        end
        r = struct();
        switch args{3}
            case 'log'
                r.text = job_log(c, j);
            case 'results'
                S = job_results(j);
                if isempty(fieldnames(S))
                    error('Batch job %s gave no results', args{2});
                end
                folder = fullfile(s.folder, 'values', id);
                mkdir(folder);
                r.path = fullfile(folder, ['job' args{2} '.mat']);
                save(r.path, '-struct', 'S', '-v7');
            case 'cancel'
                cancel(j);
            case 'delete'
                delete(j);
            case 'again'
                k = recreate(j);
                submit(k);
                r.id = k.ID;
        end
        write_text(answer, jsonencode(r));
    otherwise
        error('blit_session: no such question: %s', what);
end
end

function rows = fixfloat_run(model, numbers)
% (In a copy of the model, in a folder of its own: the one the user has, open
% or not, is not changed. A signal of a block that is locked, a library's, or
% inside a MATLAB Function cannot be logged, and is left out.)
[folder, name] = fileparts(model);
work = tempname;
mkdir(work);
copy = ['blit_' name];
copy = copy(1:min(end, namelengthmax));
copyfile(model, fullfile(work, [copy '.slx']), 'f');
fileattrib(fullfile(work, [copy '.slx']), '+w');
before = path;
addpath(folder, work);
tidy = onCleanup(@() fixfloat_tidy(copy, before, work));
load_system(copy);
outs = find_system(copy, 'LookUnderMasks', 'functional', 'FindAll', 'on', 'Type', 'port', 'PortType', 'outport');
marks = {};
for k = 1:numel(outs)
    try
        tag = sprintf('blit_%d', k);
        set_param(outs(k), 'DataLogging', 'on', 'DataLoggingNameMode', 'Custom', 'DataLoggingName', tag);
        marks{end + 1} = struct('tag', tag, 'sid', get_param(get_param(outs(k), 'Parent'), 'SID'), 'port', get_param(outs(k), 'PortNumber')); %#ok<AGROW>
    catch
    end
end
in = Simulink.SimulationInput(copy);
in = in.setModelParameter('SignalLogging', 'on', 'SignalLoggingName', 'blit_log', 'SignalLoggingSaveFormat', 'Dataset', 'ReturnWorkspaceOutputs', 'on');
fixed = sim(in);
float = sim(in.setModelParameter('DataTypeOverride', 'Double', 'DataTypeOverrideAppliesTo', 'AllNumericTypes'));
fid = fopen(numbers, 'w');
shut = onCleanup(@() fclose(fid));
at = 0;
rows = {};
for k = 1:numel(marks)
    try
        a = fixed.get('blit_log').getElement(marks{k}.tag).Values;
        b = float.get('blit_log').getElement(marks{k}.tag).Values;
        [va, vb] = deal(fixfloat_columns(a), fixfloat_columns(b));
    catch  % (a bus, or not in both)
        continue
    end
    r = struct('sid', marks{k}.sid, 'port', marks{k}.port, 'name', '', 'type', class(a.Data), 'step', 0, 'lo', [], 'hi', [], 'at', 0, 'n', numel(a.Time), 'fn', numel(b.Time));
    if isa(a.Data, 'embedded.fi')
        nt = a.Data.numerictype;
        r.type = nt.tostring;
        if strcmp(nt.Scaling, 'BinaryPoint')  % (as Simulink writes it over a line: sfix16_En12)
            signs = 'us';
            r.type = sprintf('%cfix%d_En%d', signs(1 + logical(nt.SignednessBool)), nt.WordLength, nt.FractionLength);
        end
        r.step = double(eps(a.Data(1)));
        [r.lo, r.hi] = deal(double(lowerbound(a.Data)), double(upperbound(a.Data)));
    elseif isinteger(a.Data)
        r.step = 1;
        [r.lo, r.hi] = deal(double(intmin(class(a.Data))), double(intmax(class(a.Data))));
    end
    for e = 1:min([size(va, 2), size(vb, 2), 16])
        r.at = at;
        if size(va, 2) > 1
            r.name = sprintf('%s(%d)', get_param([copy ':' marks{k}.sid], 'Name'), e);
        end
        all = [a.Time(:); va(:, e); b.Time(:); vb(:, e)];
        fwrite(fid, all, 'double');
        at = at + numel(all);
        rows{end + 1} = r; %#ok<AGROW>
    end
end
end

function v = fixfloat_columns(s)
% (A signal's values, a row a time.)
v = double(s.Data);
n = numel(s.Time);
if size(v, 1) ~= n
    v = reshape(v, [], n).';
else
    v = reshape(v, n, []);
end
end

function fixfloat_tidy(copy, before, work)
try
    close_system(copy, 0);
catch
end
path(before);
try
    rmdir(work, 's');
catch
end
end

function [m, unlicensed] = parallel_missing()
m = '';
unlicensed = false;
if ~exist('parpool', 'file')
    m = 'Parallel Computing Toolbox';
elseif ~license('test', 'Distrib_Computing_Toolbox')
    m = 'Parallel Computing Toolbox';
    unlicensed = true;
end
end

function parallel_need()
[m, unlicensed] = parallel_missing();
if unlicensed
    error('This MATLAB''s license has no %s', m);
elseif ~isempty(m)
    error('''parpool'' requires %s.', m);
end
end

function r = parallel_now(profile, known)
r = struct('missing', '', 'unlicensed', false, 'profiles', {{}}, 'standard', '', 'profile', profile, 'local', false, 'takes_jobs', true, ...
    'root', matlabroot, 'pool', [], 'jobs', {{}}, 'older', 0, 'error', '');
[r.missing, r.unlicensed] = parallel_missing();
if ~isempty(r.missing)
    return
end
try
    [r.profiles, r.standard] = parallel.listProfiles;
catch  % (before R2022b)
    [r.profiles, r.standard] = parallel.clusterProfiles;
end
if isempty(profile)
    r.profile = r.standard;
end
p = gcp('nocreate');
if ~isempty(p)
    r.pool = pool_now(p);
end
try
    c = parcluster(r.profile);
    r.local = isa(c, 'parallel.cluster.Local');
    r.takes_jobs = isprop(c, 'Jobs');
    if ~r.takes_jobs
        return
    end
    jobs = c.Jobs;
    ids = str2double(strsplit(known, ','));
    r.older = max(0, numel(jobs) - 100);
    for k = r.older + 1:numel(jobs)
        if any(ids == jobs(k).ID)
            r.jobs{end + 1} = struct('id', jobs(k).ID, 'known', true);
        else
            r.jobs{end + 1} = job_now(jobs(k));
        end
    end
catch err
    r.error = err.message;
end
end

function r = pool_now(p)
r = struct('profile', '', 'workers', p.NumWorkers, 'busy', [], 'idle', 0, 'threads', isa(p, 'parallel.ThreadPool'), 'here', false, ...
    'waiting', 0, 'list', {{}}, 'calls', {{}});
if isprop(p, 'Busy')
    r.busy = p.Busy;
end
try
    if isfinite(p.IdleTimeout)
        r.idle = p.IdleTimeout;
    end
catch
end
if r.threads
    r.profile = 'Threads';
else
    try
        r.here = isa(p.Cluster, 'parallel.cluster.Local');
        r.profile = char(p.Cluster.Profile);
    catch
    end
    try
        r.list = pool_workers(p);
    catch
    end
end
try
    q = p.FevalQueue;
    r.waiting = numel(q.QueuedFutures);
    r.calls = [calls_of(q.RunningFutures), calls_of(q.QueuedFutures)];
catch
end
end

function c = calls_of(futures)
c = {};
for k = 1:min(numel(futures), 200)
    f = futures(k);
    c{end + 1} = struct('function', function_text(f.Function), 'state', char(f.State), 'started', seconds_of(f.StartDateTime)); %#ok<AGROW>
    if numel(c) >= 10 && strcmp(c{end}.state, 'queued')
        return
    end
end
end

function rows = pool_workers(p)
rows = {};
if isprop(p, 'Workers')
    w = p.Workers;
    for k = 1:numel(w)
        rows{end + 1} = worker_now(w(k)); %#ok<AGROW>
    end
    return
end
% (Before R2025a the pool does not say: each worker is asked who it is, once
% a pool, and only while it has nothing to do.)
had = getappdata(groot, 'blit_pool');
if isempty(had) || ~isequal(had.pool, p)
    q = p.FevalQueue;
    if ~isempty(q.RunningFutures) || ~isempty(q.QueuedFutures)
        return
    end
    f = parfevalOnAll(p, @() {{char(java.net.InetAddress.getLocalHost.getHostName), feature('getpid')}}, 1);
    if ~wait(f, 'finished', 10)
        cancel(f);
        return
    end
    said = fetchOutputs(f);
    for k = 1:numel(said)
        rows{end + 1} = struct('host', said{k}{1}, 'pid', said{k}{2}); %#ok<AGROW>
    end
    had = struct('pool', p, 'rows', {rows});
    setappdata(groot, 'blit_pool', had);
end
rows = had.rows;
end

function r = worker_now(w)
r = struct('host', '', 'pid', 0);
try
    r.host = char(w.Host);
catch
    try
        r.host = char(w.Name);  % (MATLAB Job Scheduler's have a name)
    catch
    end
end
try
    r.pid = double(w.ProcessId);
catch
end
end

function r = job_now(j)
r = struct('id', j.ID, 'name', char(j.Name), 'type', char(j.Type), 'state', char(j.State), 'user', '', 'submitted', seconds_of(j.SubmitDateTime), ...
    'started', seconds_of(j.StartDateTime), 'finished', seconds_of(j.FinishDateTime), 'tasks', 0, 'done', 0, 'running', 0, 'failed', 0, 'failures', {{}});
try
    r.user = char(j.Username);
catch
end
tasks = j.Tasks;
r.tasks = numel(tasks);
for k = 1:numel(tasks)
    t = tasks(k);
    state = char(t.State);
    r.running = r.running + double(strcmp(state, 'running'));
    if ~any(strcmp(state, {'finished', 'failed'}))
        continue
    end
    r.done = r.done + 1;
    if isempty(t.Error) && isempty(t.ErrorMessage)
        continue
    end
    r.failed = r.failed + 1;
    if numel(r.failures) >= 20
        continue
    end
    e = task_error(t);
    f = struct('id', t.ID, 'error', char(t.ErrorMessage), 'host', '', 'stack', {{}});
    if ~isempty(e)
        f.error = e.message;
        for m = 1:numel(e.stack)
            f.stack{end + 1} = struct('name', e.stack(m).name, 'file', e.stack(m).file, 'line', e.stack(m).line);
        end
    end
    try
        w = worker_now(t.Worker);
        f.host = w.host;
    catch
    end
    r.failures{end + 1} = f;
end
end

function e = task_error(t)
e = t.Error;
try  % (from a parfor: what the worker's own error was)
    if isa(e, 'ParallelException') && ~isempty(e.remotecause)
        e = e.remotecause{1};
    end
catch
end
end

function n = seconds_of(t)
n = 0;
if isempty(t) || ~isdatetime(t) || isnat(t)
    return
end
if isempty(t.TimeZone)
    t.TimeZone = 'local';
end
n = floor(posixtime(t));
end

function f = function_text(f)
if isa(f, 'function_handle')
    f = func2str(f);
end
f = char(f);
end

function text = job_log(c, j)
text = '';
tasks = j.Tasks;
together = any(strcmp(char(j.Type), {'pool', 'spmd'}));  % (its tasks one run: one log of the cluster's)
for k = 1:min(numel(tasks), 100)
    t = tasks(k);
    said = '';
    try
        said = char(t.Diary);
    catch
    end
    e = task_error(t);
    if ~isempty(e)
        said = [said newline getReport(e, 'extended', 'hyperlinks', 'off')]; %#ok<AGROW>
    elseif ~isempty(t.ErrorMessage)
        said = [said newline char(t.ErrorMessage)]; %#ok<AGROW>
    end
    if ~together && ~isempty(t.ErrorMessage)
        said = [said cluster_log(c, t)]; %#ok<AGROW>
    end
    if isempty(strtrim(said))
        continue
    end
    if numel(tasks) > 1
        text = [text sprintf('Task %d (%s)\n', t.ID, char(t.State))]; %#ok<AGROW>
    end
    text = [text said newline]; %#ok<AGROW>
end
if together
    text = [text cluster_log(c, j)];
end
end

function text = cluster_log(c, of)
text = '';
try
    said = char(getDebugLog(c, of));
    if ~isempty(strtrim(said))
        text = [newline 'The cluster''s log' newline said newline];
    end
catch
end
end

function S = job_results(j)
S = struct();
try  % (a script's: its variables)
    v = load(j);
    names = fieldnames(v);
    for k = 1:numel(names)
        S.(names{k}) = plain(v.(names{k}), 0);
    end
    return
catch
end
tasks = j.Tasks;
for k = 1:numel(tasks)
    out = tasks(k).OutputArguments;
    for m = 1:numel(out)
        name = sprintf('out%d', m);
        if numel(tasks) > 1
            name = sprintf('task%d_out%d', tasks(k).ID, m);
        end
        S.(name) = plain(out{m}, 0);
    end
end
end

function p = products_of(prods)
p = {};
for k = 1:numel(prods)
    p{end + 1} = struct('name', prods(k).Name, 'version', prods(k).Version, 'certain', logical(prods(k).Certain)); %#ok<AGROW>
end
end

function r = kid(name, e, v)
r = struct('name', name, 'expr', e, 'class', class(v), 'size', size_text(v), 'value', glance(v), ...
    'kids', (isstruct(v) || iscell(v) || (isobject(v) && numel(v) == 1 && ~isstring(v) && ~isenum(v))) && ~isempty(v));
end

function t = size_text(v)
t = strjoin(arrayfun(@num2str, size(v), 'UniformOutput', false), 'x');
end

function g = glance(v)
g = '';
try
    if ischar(v) && (isrow(v) || isempty(v)) && numel(v) <= 80
        g = ['''' v ''''];
    elseif isstring(v) && isscalar(v)
        g = ['"' char(v) '"'];
    elseif isenum(v)  % (before the numbers: one may be a kind of logical, on and off)
        if isscalar(v)
            g = char(string(v));
        end
    elseif (isnumeric(v) || islogical(v)) && isscalar(v)
        g = num2str(v, 6);
    elseif (isnumeric(v) || islogical(v)) && isvector(v) && numel(v) <= 10 && ~issparse(v)
        g = mat2str(v, 5);
    elseif isstruct(v) && isscalar(v)
        g = strjoin(fieldnames(v)', ', ');
    elseif isa(v, 'datetime') || isa(v, 'duration') || isa(v, 'categorical')
        if isscalar(v)
            g = char(string(v));
        end
    end
catch
    g = '';
end
end

% A value as the MAT-file blit reads can hold it: a string array as a
% cell of character rows, a table (or timetable) as a struct of its
% columns, a datetime, duration, categorical or enumeration as text, a
% dictionary (or containers.Map) as its keys and values, another object as
% its properties; inside structs and cells too.
function v = plain(v, depth)
if depth > 4
    return
end
if isstring(v)
    v = cellstr(v);
elseif istimetable(v)
    v = plain(timetable2table(v), depth);
elseif istable(v)
    cols = v.Properties.VariableNames;
    t = struct();
    for k = 1:numel(cols)
        t.(matlab.lang.makeValidName(cols{k})) = plain(v.(cols{k}), depth + 1);
    end
    if ~isempty(v.Properties.RowNames)
        t.RowNames = v.Properties.RowNames;
    end
    v = t;
elseif isa(v, 'datetime') || isa(v, 'duration') || isa(v, 'calendarDuration') || isa(v, 'categorical') || isenum(v)
    v = cellstr(string(v));
elseif isa(v, 'dictionary') || isa(v, 'containers.Map')
    t = struct('keys', {{}}, 'values', {{}});
    if ~isa(v, 'dictionary') || isConfigured(v)
        t.keys = plain(reshape(keys(v), [], 1), depth + 1);
        t.values = plain(reshape(values(v), [], 1), depth + 1);
    end
    v = t;
elseif isstruct(v)
    f = fieldnames(v);
    for k = 1:numel(v)
        for j = 1:numel(f)
            v(k).(f{j}) = plain(v(k).(f{j}), depth + 1);
        end
    end
elseif iscell(v)
    for k = 1:numel(v)
        v{k} = plain(v{k}, depth + 1);
    end
elseif isobject(v) && ~isa(v, 'function_handle')
    w = warning('off', 'MATLAB:structOnObject');
    v = plain(struct(v), depth + 1);
    warning(w);
end
end

% The functions a note's cells have made (matlab_cell), which no eval may
% have in it: each a file of its own, until the next code that is run.
function cell_functions(folder, code)
old = dir(fullfile(folder, '*.m'));
for k = 1:numel(old)
    delete(fullfile(folder, old(k).name));
    clear(old(k).name(1:end - 2));
end
at = regexp(code, '^%blit-function %% ', 'lineanchors');
if isempty(at)
    return
end
if ~isfolder(folder)
    mkdir(folder);
end
at(end + 1) = numel(code) + 1;
for k = 1:numel(at) - 1
    text = regexprep(code(at(k):at(k + 1) - 1), '^%blit-function ', '', 'lineanchors');
    name = regexp(text, '\w+', 'match', 'once');
    write_text(fullfile(folder, [name '.m']), regexprep(text, '^[^\n]*\n', '', 'once'));
end
addpath(folder);
rehash
end

function m = figure_marks()
figs = findall(groot, 'Type', 'figure');
m = cell(numel(figs), 2);
for k = 1:numel(figs)
    m{k, 1} = figs(k);
    m{k, 2} = figure_sig(figs(k));
end
end

% What a figure shows, in numbers: changed, they say it was drawn on.
function g = figure_sig(f)
objs = findall(f);
g = numel(objs);
for k = 1:numel(objs)
    h = objs(k);
    try
        for p = {'XData', 'YData', 'ZData', 'CData'}
            if isprop(h, p{1})
                d = double(h.(p{1})(:));
                g = [g, numel(d), sum(d(isfinite(d)))]; %#ok<AGROW>
            end
        end
        if isprop(h, 'XLim')
            g = [g, h.XLim, h.YLim]; %#ok<AGROW>
        end
        if isprop(h, 'String') && ischar(h.String)
            g = [g, sum(double(h.String))]; %#ok<AGROW>
        end
    catch
    end
end
end

% The run's figures drawn into the Plots tab as it goes (its timer's).
function live_figures()
try
    if exist('blit_figures', 'file')
        blit_figures('live');
    end
catch
end
end

% The same for what blit's console or a section runs: each picture named
% with a mark of its own, for a MATLAB on another machine.
function live_eval()
try
    s = getappdata(groot, 'blit_session');
    seen = getappdata(groot, 'blit_live_marks');
    if isempty(seen) || ~strcmp(seen{1}, s.id)
        seen = {s.id, s.marks};
    end
    export_figures(s, s.id, seen{2}, 'L');
    setappdata(groot, 'blit_live_marks', {s.id, figure_marks()});
catch
end
end

% Each figure drawn on or made since `marks`, exported (in place of what it was).
function export_figures(s, id, marks, kind)
figs = findall(groot, 'Type', 'figure');
for k = 1:numel(figs)
    f = figs(k);
    was = [];
    for j = 1:size(marks, 1)
        if isvalid(marks{j, 1}) && marks{j, 1} == f
            was = marks{j, 2};
        end
    end
    if ~isempty(was) && isequal(was, figure_sig(f))
        continue
    end
    png = export_one(s, f);
    if ~isempty(png)
        fprintf('\001%s%s %s\n', kind, id, png);
    end
end
end

function ax = axes_of(f)
ax = findobj(f, 'Type', 'axes');
ax = flipud(ax(:));  % (the first made first: findobj lists the newest first)
end

% A statement's exit and quit as blit_session's 'exit'; but not where it is
% quoted text or a comment that says the word.
function out = exits_said(out)
plain = out;  % (the same, each character of a text an x and of a comment a blank)
quote = '';
k = 1;
while k <= numel(out)
    c = out(k);
    if ~isempty(quote)
        if c == newline
            quote = '';
        else
            plain(k) = 'x';
            if c == quote && k < numel(out) && out(k + 1) == quote  % (doubled: one of the text's own)
                k = k + 1;
                plain(k) = 'x';
            elseif c == quote
                quote = '';
            end
        end
    elseif c == '"' || (c == '''' && (k == 1 || isempty(regexp(out(k - 1), '[\w)\]}''".]', 'once'))))  % (after a value, ' transposes it)
        quote = c;
        plain(k) = 'x';
    elseif c == '%' || strcmp(out(k:min(k + 2, end)), '...')
        while k <= numel(out) && out(k) ~= newline
            plain(k) = ' ';
            k = k + 1;
        end
        continue
    end
    k = k + 1;
end
calls = {'[;,\s](exit|quit)\s*\(', '[;,\s](exit|quit)\s*(?=$|[;,\n])'};
said = {'blit_session(''exit'', ', 'blit_session(''exit'', 0)'};
for i = 1:2
    [from, to] = regexp([' ' plain], calls{i}, 'start', 'end');
    for k = numel(from):-1:1
        out = [out(1:from(k) - 1) said{i} out(to(k):end)];
        plain = [plain(1:from(k) - 1) said{i} plain(to(k):end)];
    end
end
end

% A figure as a picture at the Plots tab's size, into its folder (BLIT_PLOTS,
% else the session's), by a name it keeps: drawn again, it is the same
% picture, changed; with its axes beside it (NAME.axes), so that blit can
% pan and zoom them (NAME.in, read by blit_session('ask', ID, 'figures')).
function png = export_one(s, f)
png = '';
folder = getenv('BLIT_PLOTS');
if isempty(folder) || exist(folder, 'dir') ~= 7
    folder = fullfile(s.folder, 'figures');
    if exist(folder, 'dir') ~= 7
        mkdir(folder);
    end
end
w = 800; h = 600; scale = 1;
try
    said = strsplit(strtrim(fileread(fullfile(folder, 'size'))));
    w = str2double(said{1}); h = str2double(said{2}); scale = str2double(said{3});
catch
end
h = min(h, round(w * 3 / 4));  % (a tall tab's: landscape, not the tab's shape)
name = getappdata(f, 'blit_name');
if isempty(name) || ~strcmp(getappdata(f, 'blit_folder'), folder)
    name = sprintf('%d-%d-%d', round(posixtime(datetime('now', 'TimeZone', 'UTC')) * 1000), feature('getpid'), double(f.Number));
    setappdata(f, 'blit_name', name);
    setappdata(f, 'blit_folder', folder);
    setappdata(f, 'blit_in', 0);
end
ax = axes_of(f);
home = zeros(numel(ax), 4);
for i = 1:numel(ax)
    home(i, :) = [ax(i).XLim ax(i).YLim];
end
if isempty(getappdata(f, 'blit_home'))
    setappdata(f, 'blit_home', home);
end
ppi = get(groot, 'ScreenPixelsPerInch');
f.PaperUnits = 'inches';
f.PaperPositionMode = 'manual';
f.PaperPosition = [0 0 w h] / scale / ppi;
part = fullfile(folder, 'matlab-part');
if exist(part, 'dir') ~= 7
    mkdir(part);
end
tmp = fullfile(part, [name '.png']);
picture(f, tmp, w, h, scale, ppi);
% (Its axes: each one's box in the picture's pixels, from the top left, its
% limits and scales; a 3-D one's is not panned.)
lines = '';
for i = 1:numel(ax)
    u = ax(i).Units;
    ax(i).Units = 'normalized';
    p = ax(i).Position;
    ax(i).Units = u;
    xs = ax(i).XScale;
    ys = ax(i).YScale;
    [~, el] = view(ax(i));
    if el ~= 90
        xs = 'none';
        ys = 'none';
    end
    lines = [lines sprintf('%d %g %g %g %g %.17g %.17g %.17g %.17g %s %s\n', i - 1, p(1) * w, (1 - p(2) - p(4)) * h, ...
        (p(1) + p(3)) * w, (1 - p(2)) * h, ax(i).XLim, ax(i).YLim, xs, ys)]; %#ok<AGROW>
end
write_text(fullfile(folder, [name '.axes']), lines);
% (What each axes draws, for blit's data tips and brushing: a line each of
% its lines', scatters' and bars' data, "AXES<tab>NAME<tab>X,...<tab>Y,...",
% the first drawn first.)
data = '';
try
    for i = 1:numel(ax)
        ch = flipud(ax(i).Children(:));
        for k = 1:numel(ch)
            try
                % (Not a surface's or a picture's: their X and Y are a grid's sides, no points.)
                if any(strcmp(ch(k).Type, {'surface', 'image', 'contour', 'functionsurface'}))
                    continue
                end
                x = double(ch(k).XData);
                y = double(ch(k).YData);
            catch
                continue
            end
            if isempty(x) || ~isvector(x) || numel(x) ~= numel(y) || numel(x) > 200000
                continue
            end
            called = '';
            try
                called = char(ch(k).DisplayName);
            catch
            end
            if isempty(called)
                c = class(ch(k));
                called = sprintf('%s %d', c(find(c == '.', 1, 'last') + 1:end), k);
            end
            called = strrep(strrep(called, sprintf('\t'), ' '), newline, ' ');
            data = [data sprintf('%d\t%s\t', i - 1, called) sprintf('%.17g,', x) sprintf('\t') sprintf('%.17g,', y) newline]; %#ok<AGROW>
        end
    end
catch
end
write_text(fullfile(folder, [name '.data']), data);
write_text(fullfile(folder, [name '.title']), figure_title(f));
png = fullfile(folder, [name '.png']);
movefile(tmp, png);
end

% codegen, its report's information kept where it failed too (-reportinfo
% names a variable, which codegen makes in the base workspace).
function [info, failed] = codegen_info(cfg, fn, inputs, folder)
info = [];
failed = '';
try
    codegen('-config', cfg, fn, '-args', inputs, '-d', folder, '-reportinfo', 'blit_codegen_info');
catch err
    failed = err.message;
end
if evalin('base', 'exist(''blit_codegen_info'', ''var'')')
    info = evalin('base', 'blit_codegen_info');
    evalin('base', 'clear blit_codegen_info');
end
end

% A variable that is a filter, or numbers that could be part of one, as
% blit reads it (filterread.hpp): its numbers as text, every digit kept.
function r = filter_of(v)
r = [];
say = @(x) strtrim(sprintf('%.17g ', double(full(x))));
if isnumeric(v)
    if ~isreal(v) || isempty(v) || numel(v) > 6 * 4096 || ndims(v) > 2
        return
    elseif size(v, 2) == 6 && all(v(:, 4) == 1)
        r = struct('kind', 'sos', 'sos', say(v'));
    elseif isvector(v) && numel(v) <= 4096
        r = struct('kind', 'row', 'row', say(v));
    end
    return
end
if ~(isstruct(v) || isobject(v)) || numel(v) ~= 1  % (isscalar says no of a dfilt object)
    return
end
has = @(n) (isstruct(v) && isfield(v, n)) || (isobject(v) && isprop(v, n));
fs = '';
if has('SampleRate') && isnumeric(v.SampleRate) && isscalar(v.SampleRate) && ~(isa(v, 'digitalFilter') && v.SampleRate == 2)
    fs = say(v.SampleRate); % (a digitalFilter of no rate says 2)
end
if isa(v, 'digitalFilter')
    if ~isfir(v) && size(v.Coefficients, 2) == 6
        r = struct('kind', 'sos', 'sos', say(v.Coefficients'));
    else
        [b, a] = tf(v);
        r = struct('kind', 'tf', 'b', say(b), 'a', say(a));
    end
elseif isa(v, 'tf') || isa(v, 'zpk') || isa(v, 'ss')
    if v.Ts == 0 || ~issiso(v)
        return
    end
    [b, a] = tfdata(v, 'v');
    r = struct('kind', 'tf', 'b', say(b), 'a', say(a));
    if v.Ts > 0
        fs = say(1 / v.Ts);
    end
elseif has('sosMatrix') || has('SOSMatrix') || has('sos')
    if has('sosMatrix')
        sos = v.sosMatrix;
    elseif has('SOSMatrix')
        sos = v.SOSMatrix;
    else
        sos = v.sos;
    end
    r = struct('kind', 'sos', 'sos', say(sos'));
    if has('ScaleValues')
        r.g = say(v.ScaleValues);
    elseif has('g')
        r.g = say(v.g);
    end
elseif has('b') && has('a')
    r = struct('kind', 'tf', 'b', say(v.b), 'a', say(v.a));
elseif has('Numerator') && has('Denominator')
    if size(v.Denominator, 1) > 1 || size(v.Numerator, 1) > 1 % (a section a row)
        b = v.Numerator;
        a = v.Denominator;
        b(:, end + 1:3) = 0;
        a(:, end + 1:3) = 0;
        r = struct('kind', 'sos', 'sos', say([b a]'));
        if has('ScaleValues') && (~has('HasScaleValues') || v.HasScaleValues)
            r.g = say(v.ScaleValues);
        end
    else
        r = struct('kind', 'tf', 'b', say(v.Numerator), 'a', say(v.Denominator));
    end
elseif has('Numerator')
    r = struct('kind', 'tf', 'b', say(v.Numerator), 'a', '1');
end
if ~isempty(r) && ~isempty(fs)
    r.fs = fs;
end
end

function r = zpk_of(z, p, k)
r = [];
if ~isnumeric(z) || ~isnumeric(p) || ~isnumeric(k) || ~isscalar(k) || ~isreal(k) || isempty(p) || max(numel(z), numel(p)) > 64
    return
end
say = @(x) strtrim(sprintf('%.17g ', reshape([real(x(:)) imag(x(:))].', 1, [])));
r = struct('kind', 'zpk', 'z', say(z), 'p', say(p), 'k', sprintf('%.17g', k));
end

function write_text(file, text)
fid = fopen(file, 'w', 'n', 'UTF-8');
fprintf(fid, '%s', text);
fclose(fid);
end
)M";

}  // namespace

std::string_view matlab_session_helper() {
    static const std::string whole = std::string(kBlitSession) + "\n" + kPicture;
    return whole;
}

std::string_view matlab_picture_function() { return kPicture; }

}  // namespace blit
