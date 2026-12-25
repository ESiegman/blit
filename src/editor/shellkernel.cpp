#include "shellkernel.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <utility>

#include "shell.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr char kMark = '\x1e';  // (a record separator: a mark's first and last byte)

// The variables a shell sets for itself as it runs, which are nobody's.
bool own_variable(std::string_view name) {
    static constexpr std::string_view kOwn[] = {
        "_", "LINENO", "RANDOM", "SRANDOM", "SECONDS", "EPOCHSECONDS", "EPOCHREALTIME", "PIPESTATUS", "pipestatus", "FUNCNAME", "OPTIND", "OPTARG", "PPID",
        "PS1", "PS2", "PS3", "PS4", "PWD", "PROMPT", "PROMPT2", "PROMPT3", "PROMPT4", "prompt", "OLDPWD", "TTYIDLE", "status", "?", "HISTCMD", "COLUMNS", "LINES", "ERRNO", "SHELLOPTS",
        "POSIXLY_CORRECT", "PROMPT_COMMAND", "argv", "commands", "history", "historywords", "jobdirs", "jobstates", "jobtexts", "ZSH_EVAL_CONTEXT", "zsh_eval_context", "funcstack",
        "ZSH_SUBSHELL", "dirstack", "DIRSTACK"};
    return std::ranges::find(kOwn, name) != std::end(kOwn) || name.starts_with("__blit_") || name.starts_with("BASH_");
}

bool name_char(char c, bool first) {
    const auto u = static_cast<unsigned char>(c);
    return c == '_' || std::isalpha(u) || (!first && std::isdigit(u));
}

// The length of the "name=" a line starts with (0: it does not).
size_t name_length(std::string_view line) {
    size_t n = 0;
    while (n < line.size() && name_char(line[n], n == 0)) ++n;
    return n && n < line.size() && line[n] == '=' ? n : 0;
}

// Past one quoted piece starting at `at` ('..', $'..' or ".."); its text
// put after *out. `at` is at its first quote or $.
size_t past_quotes(std::string_view s, size_t at, std::string* out) {
    const bool dollar = s[at] == '$';
    if (dollar) ++at;
    const char q = s[at++];
    while (at < s.size() && s[at] != q) {
        if (s[at] != '\\' || (q == '\'' && !dollar) || at + 1 == s.size()) {
            *out += s[at++];
            continue;
        }
        const char c = s[at + 1];
        at += 2;
        if (!dollar) {
            if (c != '"' && c != '\\' && c != '$' && c != '`') *out += '\\';
            *out += c;
            continue;
        }
        if (c >= '0' && c <= '7') {
            int v = c - '0';
            for (int k = 0; k < 2 && at < s.size() && s[at] >= '0' && s[at] <= '7'; ++k) v = v * 8 + (s[at++] - '0');
            *out += static_cast<char>(v);
            continue;
        }
        static constexpr std::string_view kFrom = "abefnrtvE", kTo = "\a\b\x1b\f\n\r\t\v\x1b";
        const size_t which = kFrom.find(c);
        *out += which == std::string_view::npos ? c : kTo[which];
    }
    return std::min(at + 1, s.size());
}

bool quote_at(std::string_view s, size_t at) {
    return s[at] == '\'' || s[at] == '"' || (s[at] == '$' && at + 1 < s.size() && s[at + 1] == '\'');
}

// Past a value: to the newline outside quotes and brackets that ends it.
size_t value_end(std::string_view s, size_t at) {
    int depth = 0;
    std::string drop;
    while (at < s.size()) {
        if (quote_at(s, at)) {
            at = past_quotes(s, at, &drop);
            drop.clear();
        } else if (s[at] == '\\' && at + 1 < s.size()) {
            at += 2;
        } else {
            if (s[at] == '\n' && depth <= 0) break;
            if (s[at] == '(') ++depth;
            if (s[at] == ')') --depth;
            ++at;
        }
    }
    return at;
}

std::string csv_field(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

// A value in one short line.
std::string in_a_line(std::string_view s) {
    std::string out;
    for (size_t at = 0; at < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
        if (out.size() > 200) return out + "\xE2\x80\xA6";
        if (s[at] == '\n') out += "\xE2\x8F\x8E";  // ⏎
        else if (d.cp == 0xFFFD || d.cp < 0x20) out += "\xEF\xBF\xBD";
        else out += s.substr(at, d.len);
        at += d.len;
    }
    return out;
}

bool a_number(const std::string& s) {
    if (s.empty() || !(std::isdigit(static_cast<unsigned char>(s.back())) || s.back() == '.')) return false;
    if (s.find_first_not_of("0123456789.+-eE") != std::string::npos) return false;
    char* end = nullptr;
    std::strtod(s.c_str(), &end);
    return !*end;
}

}  // namespace

std::map<std::string, std::string> shell_set_read(std::string_view text) {
    std::map<std::string, std::string> out;
    for (size_t at = 0; at < text.size();) {
        const size_t n = name_length(text.substr(at));
        if (!n) {  // (no variable's: a line of something else)
            const size_t nl = text.find('\n', at);
            at = nl == std::string_view::npos ? text.size() : nl + 1;
            continue;
        }
        const size_t from = at + n + 1, end = value_end(text, from);
        out[std::string(text.substr(at, n))] = std::string(text.substr(from, end - from));
        at = end + 1;
    }
    return out;
}

std::string shell_value_read(std::string_view s, int* words) {
    *words = -1;
    std::string out;
    if (s.starts_with('(')) {  // bash: ([0]="a b" [1]="c"), zsh: ( 'a b' c )
        *words = 0;
        for (size_t at = 1; at < s.size() && s[at] != ')';) {
            if (s[at] == ' ' || s[at] == '\n') {
                ++at;
                continue;
            }
            std::string word;
            if (s[at] == '[')
                if (const size_t shut = s.find("]=", at); shut != std::string_view::npos) at = shut + 2;
            while (at < s.size() && s[at] != ' ' && s[at] != ')' && s[at] != '\n') {
                if (quote_at(s, at)) at = past_quotes(s, at, &word);
                else if (s[at] == '\\' && at + 1 < s.size()) word += s[at + 1], at += 2;
                else word += s[at++];
            }
            out += (*words ? " " : "") + (word.empty() || word.find(' ') != std::string::npos ? "'" + word + "'" : word);
            ++*words;
        }
        return out;
    }
    for (size_t at = 0; at < s.size();) {
        if (quote_at(s, at)) at = past_quotes(s, at, &out);
        else if (s[at] == '\\' && at + 1 < s.size()) out += s[at + 1], at += 2;
        else out += s[at++];
    }
    return out;
}

std::string ShellTalk::command(std::string_view shell) {
    if (shell == "zsh") return "exec zsh -f -i";
    // (ENV: a file an interactive sh would run first. An sh that is bash, as
    // a Mac's: without its line editor, which prints back what it is sent.)
    const std::string sh = "unset ENV; [ -z \"$(sh -c 'echo $BASH_VERSION')\" ] || exec sh --noediting -i; exec sh -i";
    if (shell == "sh") return sh;
    const std::string bash = "exec bash --norc --noprofile --noediting -i";
    return shell == "bash" ? bash : "command -v bash >/dev/null 2>&1 && " + bash + "; " + sh;
}

std::string ShellTalk::done() const { return std::string(1, kMark) + token_ + " "; }

namespace {
std::string note_of(u64 n, int kind, u64 id) { return std::to_string(n) + " " + std::to_string(kind) + " " + std::to_string(id) + ";"; }
std::string number_line(u64 n) { return std::string(ShellTalk::kAsk) + std::to_string(n) + "; } 2>/dev/null; "; }  // (what "set -x" would say of it, dropped)
constexpr u64 kLater = 1'000'000;  // (more than one blit asks: numbers of its own for what is asked once it has gone)
}  // namespace

std::string ShellTalk::set_line(Asked a) {
    asked_[++last_] = a;
    note_ += note_of(last_, a.kind, a.id);
    return number_line(last_);
}

void ShellTalk::recall(std::string_view note) {
    while (!note.empty()) {
        const size_t semi = std::min(note.find(';'), note.size());
        const std::string one(note.substr(0, semi));
        note.remove_prefix(std::min(semi + 1, note.size()));
        char* end = nullptr;
        const u64 n = std::strtoull(one.c_str(), &end, 10);
        const u64 kind = std::strtoull(end, &end, 10), id = std::strtoull(end, nullptr, 10);
        if (!n || kind > Asked::kVars) continue;
        asked_[n] = {static_cast<Asked::Kind>(kind), id};
        last_ = std::max(last_, n);
    }
}
void ShellTalk::recalled() { last_ += 2 * kLater; }

std::string ShellTalk::later(u64 cell, std::string_view code, u64 after, std::string* note) const {
    const u64 n = last_ + kLater + after;
    *note = note_of(n, Asked::kCell, cell);
    return number_line(n) + cell_line(code);
}

std::string ShellTalk::hello() {
    // (Errors join the output, in the order they are written, the prompt
    // too, which is written as an error. No history, no "!" in a line, no
    // timeout, no mail; bash 3.2 runs programs in groups of their own, which
    // Ctrl+C would not reach, until told not to. zsh writes $? as %?.)
    std::string out = set_line({Asked::kHello}) + "exec 2>&1; unset TMOUT MAILCHECK MAIL PROMPT_COMMAND; PS2=; "
        "if [ -n \"$BASH_VERSION\" ]; then set +mH +o history; fi; "
        "if [ -n \"$ZSH_VERSION\" ]; then unsetopt banghist monitor prompt_cr prompt_sp; setopt prompt_subst; fi; ";
    const std::string mark = done() + "$__blit_n $?" + kMark;
    out += "__blit_ps='" + mark + "'; __blit_end() { PS1=$__blit_ps; return $1; }; PS1=$__blit_ps; "
        "printf '\\n%s\\n%s\\n' \"${BASH_VERSION:+bash $BASH_VERSION}${ZSH_VERSION:+zsh $ZSH_VERSION}\" $$\n";
    asked_[++last_] = {Asked::kBefore};
    note_ += note_of(last_, Asked::kBefore, 0);
    return out + std::string(kAsk) + std::to_string(last_) + "; }; ( [ -n \"$BASH_VERSION\" ] && set -o posix; set )\n";
}

std::string ShellTalk::cell_line(std::string_view code) const {
    // (Its input is empty: the shell's own is the cells to come.)
    return "{ eval " + sh_quote(code) + "\n} </dev/null 2>&1; { __blit_end $?; } 2>/dev/null\n";
}
std::string ShellTalk::run(u64 cell, std::string_view code) { return set_line({Asked::kCell, cell}) + cell_line(code); }

std::string ShellTalk::variables(u64 id) { return set_line({Asked::kVars, id}) + "( [ -n \"$BASH_VERSION\" ] && set -o posix; set )\n"; }

// What bash says each time a program ends by a signal (the sort of "sort |
// head"), as it has no terminal to set right: nothing a cell printed. Taken
// out of the text; and where one may still be coming, at its end (npos: nowhere).
static size_t ungrumble(std::string* text) {
    constexpr std::string_view kOpens = "sh: [", kSays = ")] tcsetattr: ";
    for (size_t at = 0; (at = text->find(kOpens, at)) != std::string::npos;) {
        const size_t from = at >= 2 && text->compare(at - 2, 2, "ba") == 0 ? at - 2 : at;
        size_t p = text->find_first_not_of("0123456789: (", at + kOpens.size());
        const std::string_view rest = p == std::string::npos ? std::string_view() : std::string_view(*text).substr(p);
        if (!rest.starts_with(kSays) && !kSays.starts_with(rest)) {
            ++at;
            continue;
        }
        const size_t nl = text->find('\n', at);
        if (nl == std::string::npos) return text->size() - at < 200 ? from : std::string::npos;
        if (rest.starts_with(kSays)) text->erase(from, nl + 1 - from), at = from;
        else ++at;
    }
    for (size_t n = kOpens.size() + 1; n; --n)  // ("bash: ", cut anywhere)
        if (text->ends_with(std::string_view("bash: [").substr(0, n))) return text->size() - n;
    return std::string::npos;
}

std::vector<ShellTalk::Said> ShellTalk::heard(std::string_view bytes) {
    std::vector<Said> out;
    text_ += bytes;
    const std::string opens = done();
    // The one whose turn it is: the first not done.
    auto text_of_cell = [&](std::string s) {
        if (asked_.empty() || asked_.begin()->second.kind != Asked::kCell) return;
        Asked& a = asked_.begin()->second;
        if (!std::exchange(a.started, true)) out.push_back({Said::kStart, a.id, 0, -1, {}});
        if (bash3_) end_ += s, end_.erase(0, end_.size() - std::min<size_t>(end_.size(), 400));
        if (!s.empty()) out.push_back({Said::kText, a.id, 0, -1, std::move(s)});
    };
    for (;;) {
        size_t at = text_.find(opens);
        const size_t shut = at == std::string::npos ? at : text_.find(kMark, at + 1);
        if (shut == std::string::npos) {
            // What is no mark's start can be said now, if a cell prints it.
            if (asked_.empty()) {
                if (at == std::string::npos && text_.size() > opens.size()) text_.erase(0, text_.size() - opens.size());  // (a program left running prints: no cell's)
                return out;
            }
            if (asked_.begin()->second.kind != Asked::kCell) return out;
            const size_t grumble = ungrumble(&text_);
            size_t keep = at = text_.find(opens);
            if (keep == std::string::npos) {
                keep = text_.size();
                for (size_t n = std::min(opens.size(), text_.size()); n; --n)
                    if (text_.ends_with(std::string_view(opens).substr(0, n))) {
                        keep -= n;
                        break;
                    }
                if (keep == text_.size()) {  // (a character cut in two)
                    size_t back = 0;
                    while (back < 3 && back < keep && is_cont(static_cast<u8>(text_[keep - 1 - back]))) ++back;
                    if (back < keep) {
                        const u8 lead = static_cast<u8>(text_[keep - 1 - back]);
                        const size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
                        if (want > back + 1) keep -= back + 1;
                    }
                }
            }
            keep = std::min(keep, grumble);
            text_of_cell(text_.substr(0, keep));
            text_.erase(0, keep);
            return out;
        }
        std::string said = text_.substr(0, at);
        char* end = nullptr;
        const std::string mark = text_.substr(at + opens.size(), shut - at - opens.size());
        text_.erase(0, shut + 1);
        const u64 n = std::strtoull(mark.c_str(), &end, 10);
        int status = static_cast<int>(std::strtol(end, nullptr, 10));
        const auto it = asked_.find(n);
        if (it == asked_.end()) continue;  // (a prompt more: Ctrl+C with nothing running)
        // (Any before it have gone without a mark of their own: that cannot
        // be, but none is waited for.)
        while (asked_.begin()->first != n) {
            if (const Asked& a = asked_.begin()->second; a.kind == Asked::kCell) out.push_back({Said::kDone, a.id, 1, -1, {}});
            asked_.erase(asked_.begin());
        }
        const Asked a = it->second;
        if (a.kind == Asked::kCell) {
            ungrumble(&said);
            text_of_cell(std::move(said));
            asked_.erase(it);
            const std::string all = std::exchange(end_, {});
            const std::string last = all.substr(all.size() < 2 ? 0 : all.rfind('\n', all.size() - 2) + 1);  // (npos + 1: 0)
            if (!status && (last.starts_with("bash: ") || last.starts_with("sh: ")) && last.find("syntax error") != std::string::npos) status = 2;
            out.push_back({Said::kDone, a.id, status, -1, {}});
            continue;
        }
        asked_.erase(it);
        if (a.kind == Asked::kHello) {  // (its two last lines: what it is, and its process; before them, what a shell with no terminal grumbles)
            while (said.ends_with('\n')) said.pop_back();
            const size_t nl = said.rfind('\n'), line = nl == std::string::npos || !nl ? std::string::npos : said.rfind('\n', nl - 1);
            Said s;
            s.kind = Said::kReady;
            s.pid = std::strtoll(said.c_str() + (nl == std::string::npos ? 0 : nl + 1), nullptr, 10);
            if (nl != std::string::npos) s.text = said.substr(line == std::string::npos ? 0 : line + 1, nl - (line == std::string::npos ? 0 : line + 1));
            if (!s.text.starts_with("bash ") && !s.text.starts_with("zsh ")) s.text = "sh";
            bash3_ = s.text.starts_with("bash 3.");
            out.push_back(std::move(s));
            continue;
        }
        std::map<std::string, std::string> vars = shell_set_read(said);
        if (a.kind == Asked::kBefore) {
            before_ = std::move(vars);
            continue;
        }
        Said s;
        s.kind = Said::kVariables;
        s.cell = a.id;
        s.text = "name,type,shape,value\n";
        for (const auto& [name, quoted] : vars) {
            if (own_variable(name)) continue;
            if (const auto was = before_.find(name); was != before_.end() && was->second == quoted) continue;
            int words = -1;
            const std::string value = shell_value_read(quoted, &words);
            s.text += name + "," + (words >= 0 ? "list" : a_number(value) ? "number" : "text") + "," + csv_field(words >= 0 ? "(" + std::to_string(words) + ")" : "") + "," + csv_field(in_a_line(value)) + "\n";
            ++s.count;
        }
        out.push_back(std::move(s));
    }
}

}  // namespace blit
