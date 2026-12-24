// A shell text read far enough to find its pipelines (pipechain.hpp): its
// quotes, substitutions, groups, loops and here documents followed, its
// words told apart. Nothing is run or expanded: what only the shell could
// tell is marked as not known.
#include "pipechain.hpp"

#include <algorithm>
#include <utility>

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr int kDeepest = 12;  // (substitutions inside one another; a deeper one is not read)

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool name_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || digit(c); }
bool ends_word(char c) { return blank(c) || c == '\n' || c == ';' || c == '|' || c == '&' || c == '(' || c == ')' || c == '<' || c == '>'; }

// Each gives the place after what begins at `i`, kNone where it is not closed.
size_t past_quoted(std::string_view s, size_t i);
size_t past_paren(std::string_view s, size_t i) {  // at the (
    int depth = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '\\') i += 2;
        else if (c == '\'' || c == '"' || c == '`') {
            if ((i = past_quoted(s, i)) == kNone) return kNone;
        } else {
            if (c == '(') ++depth;
            if (c == ')' && --depth == 0) return i + 1;
            ++i;
        }
    }
    return kNone;
}
size_t past_brace(std::string_view s, size_t i) {  // at the { of ${
    int depth = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '\\') i += 2;
        else if (c == '\'' || c == '"' || c == '`') {
            if ((i = past_quoted(s, i)) == kNone) return kNone;
        } else {
            if (c == '{') ++depth;
            if (c == '}' && --depth == 0) return i + 1;
            ++i;
        }
    }
    return kNone;
}
size_t past_quoted(std::string_view s, size_t i) {  // at a ', a " or a `
    const char q = s[i++];
    if (q == '\'') {
        const size_t end = s.find('\'', i);
        return end == kNone ? kNone : end + 1;
    }
    while (i < s.size()) {
        const char c = s[i];
        if (c == q) return i + 1;
        if (c == '\\') i += 2;
        else if (q == '"' && c == '`') {
            if ((i = past_quoted(s, i)) == kNone) return kNone;
        } else if (q == '"' && c == '$' && i + 1 < s.size() && (s[i + 1] == '(' || s[i + 1] == '{')) {
            if ((i = s[i + 1] == '(' ? past_paren(s, i + 1) : past_brace(s, i + 1)) == kNone) return kNone;
        } else ++i;
    }
    return kNone;
}
size_t past_ansi(std::string_view s, size_t i) {  // at the ' of $'
    for (++i; i < s.size(); ++i) {
        if (s[i] == '\\') ++i;
        else if (s[i] == '\'') return i + 1;
    }
    return kNone;
}
size_t past_word(std::string_view s, size_t i) {
    while (i < s.size() && !ends_word(s[i])) {
        const char c = s[i];
        if (c == '\\') i = std::min(i + 2, s.size());
        else if (c == '\'' || c == '"' || c == '`') {
            if ((i = past_quoted(s, i)) == kNone) return kNone;
        } else if (c == '$' && i + 1 < s.size() && (s[i + 1] == '(' || s[i + 1] == '{' || s[i + 1] == '\'')) {
            i = s[i + 1] == '(' ? past_paren(s, i + 1) : s[i + 1] == '{' ? past_brace(s, i + 1) : past_ansi(s, i + 1);
            if (i == kNone) return kNone;
        } else ++i;
    }
    return i;
}

// ---- the pipelines of a text

struct Found {
    PipeChain chain;
    u32 depth = 0;
};

struct Scan {
    std::string_view s;
    // What is being read: the text itself, or a group, loop, if or case in it.
    struct Frame {
        char kind = 0;  // '(' '{', 'k': closed by done or fi, 'c': by esac; 0: the text
        PipeChain chain;
        bool started = false;  // its last step has begun
        u64 step_from = 0, step_to = 0;
        std::string cds;       // the `cd DIR &&` before, on the line
        bool header = false;   // (between for and do, case and in: words, no commands)
        bool pattern = false;  // (in a case: before a pattern's ))
        bool command = true;   // a command may begin here
        bool redirect = false;  // the next word is a file's name
    };
    std::vector<Frame> frames{1};
    std::vector<Found> found;
    std::vector<std::pair<std::string, bool>> here;  // here documents to come: how each ends (true: tabs before it)

    void token(size_t from, size_t to) {
        Frame& f = frames.back();
        if (!f.started) f.started = true, f.step_from = from;
        f.step_to = to;
        f.command = false;
    }
    void step_ends(bool errors_too) {
        Frame& f = frames.back();
        if (f.started) f.chain.steps.push_back({f.step_from, f.step_to, std::string(s.substr(f.step_from, f.step_to - f.step_from)), errors_too, {}});
        else if (f.chain.wrong.empty()) f.chain.wrong = "There is no command before a |";
        f.started = false;
        f.command = true;
    }
    // (`listed`: the next command follows on the same line, by && or ;)
    void chain_ends(size_t at, bool listed);
    void push(char kind, size_t from, size_t to) {
        token(from, to);
        const std::string cds = frames.back().cds;
        Frame f;
        f.kind = kind;
        f.cds = cds;
        frames.push_back(std::move(f));
    }
    void pop(size_t from, size_t to) {
        chain_ends(from, false);
        frames.pop_back();
        token(to, to);
    }
    bool run();  // false: something was not closed
};

bool only_cd(std::string_view step);

void Scan::chain_ends(size_t at, bool listed) {
    Frame& f = frames.back();
    if (f.started) step_ends(false);
    if (!f.chain.steps.empty() && !f.header) {
        f.chain.from = f.chain.steps.front().from;
        f.chain.to = std::max<u64>(f.chain.steps.back().to, at);
        f.chain.before = f.cds;
        const bool cd = f.chain.steps.size() == 1 && only_cd(f.chain.steps[0].text);
        if (cd && listed) f.cds += f.chain.steps[0].text + " && ";
        found.push_back({std::move(f.chain), static_cast<u32>(frames.size())});
    }
    if (!listed) f.cds.clear();
    f.chain = {};
    f.started = f.redirect = false;
    f.command = true;
}

bool Scan::run() {
    size_t i = 0;
    const auto peek = [&](size_t k) { return i + k < s.size() ? s[i + k] : '\0'; };
    const auto unclosed = [&](size_t from, const char* what) {
        token(from, s.size());
        frames.back().chain.wrong = what;
        frames.back().header = false;
        while (frames.size() > 1) {
            std::string wrong = frames.back().chain.wrong;
            chain_ends(s.size(), false);
            frames.pop_back();
            token(s.size(), s.size());
            frames.back().chain.wrong = std::move(wrong);
        }
        chain_ends(s.size(), false);
        return false;
    };
    while (i < s.size()) {
        Frame& f = frames.back();
        const char c = s[i];
        if (blank(c)) {
            ++i;
        } else if (c == '\\' && (peek(1) == '\n' || (peek(1) == '\r' && peek(2) == '\n'))) {
            i += peek(1) == '\n' ? 2 : 3;
        } else if (c == '#') {
            i = std::min(s.find('\n', i), s.size());
        } else if (c == '\n') {
            // (After a | the pipeline goes on, on the next line.)
            if (f.pattern) f.started = false;
            else if (f.started || f.chain.steps.empty()) chain_ends(i, false);
            ++i;
            for (const auto& [end, tabs] : here) {
                while (i < s.size()) {
                    const size_t eol = std::min(s.find('\n', i), s.size());
                    std::string_view line = s.substr(i, eol - i);
                    if (tabs) line.remove_prefix(std::min(line.find_first_not_of('\t'), line.size()));
                    i = std::min(eol + 1, s.size());
                    if (line == end) break;
                }
            }
            here.clear();
        } else if (c == ';') {
            const bool two = peek(1) == ';' || peek(1) == '&';
            if (!f.pattern) chain_ends(i, !two);
            if (two && f.kind == 'c') f.pattern = true, f.cds.clear();
            i += two ? 2 : 1;
        } else if (c == '|' && f.pattern) {
            ++i;
        } else if (c == '|') {
            if (peek(1) == '|') {
                chain_ends(i, false);
                i += 2;
            } else {
                const bool errors = peek(1) == '&';
                step_ends(errors);
                i += errors ? 2 : 1;
            }
        } else if (c == '&' && peek(1) == '>') {
            token(i, i + 2);
            f.redirect = true;
            i += peek(2) == '>' ? 3 : 2;
        } else if (c == '&') {
            chain_ends(i, peek(1) == '&');
            i += peek(1) == '&' ? 2 : 1;
        } else if (c == ')') {
            if (f.pattern) f.pattern = false, f.started = false, f.command = true;
            else if (f.kind == '(') pop(i, i + 1);
            ++i;
        } else if (c == '(') {
            if (f.pattern) {
                ++i;
            } else if (f.command && !f.header) {
                push('(', i, i + 1);
                ++i;
            } else {
                // (A function's (), an array's words, for ((;;)).)
                const size_t end = past_paren(s, i);
                if (end == kNone) return unclosed(i, "A ( is not closed");
                const bool function = s.substr(i + 1, end - i - 2).find_first_not_of(" \t\r\n") == kNone;
                token(i, end);
                if (function) f.started = false, f.command = true;
                i = end;
            }
        } else if (c == '<' || c == '>') {
            const size_t from = i;
            if (peek(1) == '(') {
                const size_t end = past_paren(s, i + 1);
                if (end == kNone) return unclosed(i, "A ( is not closed");
                token(from, end);
                f.redirect = false;
                i = end;
                continue;
            }
            if (c == '<' && peek(1) == '<' && peek(2) != '<') {
                i += 2;
                const bool tabs = peek(0) == '-';
                if (tabs) ++i;
                while (i < s.size() && blank(s[i])) ++i;
                const size_t end = past_word(s, i);
                if (end == kNone) return unclosed(from, "A quote is not closed");
                std::string word;
                for (const char w : s.substr(i, end - i))
                    if (w != '\'' && w != '"' && w != '\\') word += w;
                here.emplace_back(std::move(word), tabs);
                token(from, end);
                f.chain.wrong = "A here document (<<) is not run here: put its text in a file";
                i = end;
                continue;
            }
            while (i < s.size() && (s[i] == '<' || s[i] == '>' || s[i] == '&' || (s[i] == '|' && s[i - 1] == '>'))) ++i;
            const bool command = f.command;
            token(from, i);
            f.command = command;
            f.redirect = true;
        } else {
            const size_t from = i, end = past_word(s, i);
            if (end == kNone) return unclosed(from, "A quote or a bracket is not closed");
            const std::string_view w = s.substr(from, end - from);
            i = end;
            if (f.redirect) {
                const bool command = f.command;
                token(from, end);
                f.command = command;
                f.redirect = false;
                continue;
            }
            if (f.pattern) {
                if (w == "esac") f.pattern = false, pop(from, end);
                continue;
            }
            if (f.header) {
                if (f.kind == 'c' && w == "in") f.header = f.started = false, f.pattern = true;
                else if (w == "do" && f.command) f.header = f.started = false;
                else token(from, end);
                continue;
            }
            if (!f.command) {
                // (NAME=(words): an array.)
                token(from, end);
                continue;
            }
            const auto one_of = [&](std::initializer_list<std::string_view> all) { return std::ranges::find(all, w) != all.end(); };
            if (one_of({"then", "do", "else", "elif", "!"})) continue;
            if (w == "{") push('{', from, end);
            else if (one_of({"if", "while", "until"})) push('k', from, end);
            else if (one_of({"for", "select", "case"})) push(w == "case" ? 'c' : 'k', from, end), frames.back().header = true;
            else if ((w == "}" && f.kind == '{') || (one_of({"done", "fi"}) && f.kind == 'k') || (w == "esac" && f.kind == 'c')) pop(from, end);
            else if (w == "function") {
                while (i < s.size() && blank(s[i])) ++i;
                i = std::min(past_word(s, i), s.size());
            } else if (w == "[[") {
                const size_t close = s.find("]]", end);
                if (close == kNone) return unclosed(from, "A [[ is not closed");
                token(from, close + 2);
                i = close + 2;
            } else token(from, end);
        }
    }
    if (frames.size() > 1) return unclosed(s.size(), "A group, a loop or an if is not closed");
    chain_ends(s.size(), false);
    return true;
}

// ---- one step's words

std::string all_write(std::string_view commands, const PipeReads& reads, int deep);
std::string step_writes(std::string_view s, const PipeReads& reads, int deep);

struct Words {
    std::vector<PipeWord> words;
    std::string writes;
};

// What $ begins at i, put into the word; the place after it.
size_t dollar(std::string_view s, size_t i, PipeWord* w, const PipeReads& reads, int deep) {
    const char n = i + 1 < s.size() ? s[i + 1] : '\0';
    if (n == '(') {
        const size_t end = std::min(past_paren(s, i + 1), s.size());
        w->unknown = true;
        const std::string_view in = s.substr(i + 2, end - i - 2 - (end > i + 2 ? 1 : 0));
        const bool sum = in.starts_with('(') && in.ends_with(')');
        if (!sum) {
            if (std::string why = all_write(in, reads, deep + 1); !why.empty() && w->runs.empty()) w->runs = std::move(why);
        } else if (in.find("$(") != kNone || in.find('`') != kNone) w->runs = "a command is run inside $((...))";
        return end;
    }
    if (n == '{') {
        const size_t end = std::min(past_brace(s, i + 1), s.size());
        const std::string_view in = s.substr(i + 2, end - i - 2 - (end > i + 2 ? 1 : 0));
        if (std::ranges::all_of(in, name_char)) w->named = true;
        else w->unknown = true;
        if (in.find("$(") != kNone || in.find('`') != kNone || in.find("@P") != kNone) w->runs = "a command is run inside ${...}";
        return end;
    }
    if (name_char(n)) {
        w->named = true;
        ++i;
        if (digit(n)) return i + 1;
        while (i < s.size() && name_char(s[i])) ++i;
        return i;
    }
    if (n && std::string_view("?*@#$!-").contains(n)) return w->named = true, i + 2;
    w->text += '$';
    return i + 1;
}

size_t backquoted(std::string_view s, size_t i, PipeWord* w, const PipeReads& reads, int deep) {
    const size_t end = std::min(past_quoted(s, i), s.size());
    std::string in;
    for (size_t k = i + 1; k + 1 < end; ++k) {
        if (s[k] == '\\' && k + 2 < end && std::string_view("\\`$").contains(s[k + 1])) ++k;
        in += s[k];
    }
    w->unknown = true;
    if (std::string why = all_write(in, reads, deep + 1); !why.empty() && w->runs.empty()) w->runs = std::move(why);
    return end;
}

size_t read_word(std::string_view s, size_t i, PipeWord* w, const PipeReads& reads, int deep) {
    const size_t from = i;
    bool braces = false;
    while (i < s.size() && !ends_word(s[i])) {
        const char c = s[i];
        if (c == '\\') {
            if (i + 1 < s.size() && s[i + 1] != '\n') w->text += s[i + 1], w->quoted = true;
            i = std::min(i + 2, s.size());
        } else if (c == '\'') {
            const size_t end = std::min(past_quoted(s, i), s.size());
            w->text += s.substr(i + 1, end - i - 2);
            w->quoted = true;
            i = end;
        } else if (c == '"') {
            w->quoted = true;
            for (++i; i < s.size() && s[i] != '"';) {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    if (!std::string_view("$`\"\\\n").contains(s[i + 1])) w->text += '\\';
                    if (s[i + 1] != '\n') w->text += s[i + 1];
                    i += 2;
                } else if (s[i] == '$') i = dollar(s, i, w, reads, deep);
                else if (s[i] == '`') i = backquoted(s, i, w, reads, deep);
                else w->text += s[i++];
            }
            i = std::min(i + 1, s.size());
        } else if (c == '`') {
            i = backquoted(s, i, w, reads, deep);
        } else if (c == '$' && i + 1 < s.size() && s[i + 1] == '\'') {
            w->quoted = w->unknown = true;
            i = std::min(past_ansi(s, i + 1), s.size());
        } else if (c == '$' && i + 1 < s.size() && s[i + 1] == '"') {
            ++i;
        } else if (c == '$') {
            i = dollar(s, i, w, reads, deep);
        } else {
            if (i == from && (c == '*' || c == '?' || (c == '[' && i + 1 < s.size() && !ends_word(s[i + 1])))) w->unknown = true;
            if (c == '{') braces = true;
            w->text += c;
            ++i;
        }
    }
    if (braces && w->text != "{}" && w->text != "{") w->unknown = true;
    return i;
}

// A device that a program reading it may take something from, or change.
bool device(std::string_view path) {
    constexpr std::string_view kPlain[] = {"/dev/null", "/dev/zero", "/dev/random", "/dev/urandom", "/dev/stdin"};
    return path.starts_with("/dev/") && !path.starts_with("/dev/fd/") && std::ranges::find(kPlain, path) == std::end(kPlain);
}

Words read_words(std::string_view s, const PipeReads& reads, int deep) {
    Words out;
    size_t i = 0;
    const auto say = [&](std::string why) {
        if (out.writes.empty()) out.writes = std::move(why);
    };
    while (i < s.size()) {
        const char c = s[i];
        if (blank(c) || c == '\n') {
            ++i;
        } else if (c == '\\' && i + 1 < s.size() && s[i + 1] == '\n') {
            i += 2;
        } else if (c == '#') {
            i = std::min(s.find('\n', i), s.size());
        } else if (c == '(' || c == ')' || c == ';' || c == '|' || (c == '&' && s.substr(i, 2) != "&>")) {
            say("it is a group of commands");
            return out;
        } else if ((c == '<' || c == '>') && i + 1 < s.size() && s[i + 1] == '(') {
            const size_t end = std::min(past_paren(s, i + 1), s.size());
            if (c == '>') say("it writes to another command, with >(...)");
            else if (std::string why = all_write(s.substr(i + 2, end - i - 3), reads, deep + 1); !why.empty()) say(std::move(why));
            PipeWord w;
            w.text = "/dev/fd/63";
            out.words.push_back(std::move(w));
            i = end;
        } else if (c == '<' || c == '>' || c == '&') {
            std::string op;
            while (i < s.size() && (s[i] == '<' || s[i] == '>' || s[i] == '&' || (s[i] == '|' && op.ends_with('>')))) op += s[i++];
            while (i < s.size() && blank(s[i])) ++i;
            PipeWord to;
            i = read_word(s, i, &to, reads, deep);
            if (!to.runs.empty()) say(to.runs);
            if (op == "<<<") continue;
            const bool number = !to.unknown && !to.named && !to.text.empty() && std::ranges::all_of(to.text, [](char d) { return digit(d) || d == '-'; });
            if ((op == ">&" || op == "<&") && number) continue;
            const std::string_view name = to.text;
            if (op == "<") {
                if (device(name)) say("it reads a device, " + to.text);
            } else if (op.contains('>') && name != "/dev/null" && name != "/dev/stderr" && name != "/dev/stdout") {
                say(to.unknown || to.named || to.text.empty() ? "it writes to a file" : "it writes to " + to.text);
            }
        } else {
            PipeWord w;
            const size_t from = i;
            i = read_word(s, i, &w, reads, deep);
            // (2>: the number is the redirection's)
            if (i < s.size() && (s[i] == '<' || s[i] == '>') && std::ranges::all_of(s.substr(from, i - from), digit)) continue;
            if (!w.runs.empty()) say(w.runs);
            out.words.push_back(std::move(w));
        }
    }
    return out;
}

std::string step_writes(std::string_view s, const PipeReads& reads, int deep) {
    if (deep > kDeepest) return "its substitutions go too deep to be read";
    Words w = read_words(s, reads, deep);
    if (!w.writes.empty()) return w.writes;
    size_t first = 0;
    for (; first < w.words.size(); ++first) {
        const PipeWord& p = w.words[first];
        const size_t eq = p.text.find('=');
        if (eq == kNone || eq == 0 || digit(p.text[0]) || !std::ranges::all_of(p.text.substr(0, eq), [](char c) { return name_char(c) || c == '+'; })) break;
        const std::string name = p.text.substr(0, eq);
        if (!name.starts_with("LC_") && name != "LANG" && name != "TZ" && name != "COLUMNS") return "it sets " + name + " for what it runs";
    }
    w.words.erase(w.words.begin(), w.words.begin() + static_cast<std::ptrdiff_t>(first));
    if (w.words.empty()) return first ? "" : "there is no command in it";
    constexpr std::string_view kGroups[] = {"{", "}", "[[", "!", "if", "while", "until", "for", "select", "case", "function", "time", "then", "do", "done", "fi", "esac"};
    if (!w.words[0].quoted && std::ranges::find(kGroups, w.words[0].text) != std::end(kGroups)) return "it is a group of commands";
    for (const PipeWord& p : w.words)
        if (device(p.text)) return "it reads a device, " + p.text;
    return pipe_words_write(w.words, reads);
}

// Every command of a text (a substitution's): why one may write.
std::string all_write(std::string_view commands, const PipeReads& reads, int deep) {
    if (deep > kDeepest) return "its substitutions go too deep to be read";
    Scan scan;
    scan.s = commands;
    if (!scan.run()) return "a command inside it cannot be read";
    for (const Found& f : scan.found) {
        if (!f.chain.wrong.empty()) return "a command inside it cannot be read";
        for (const PipeStep& p : f.chain.steps)
            if (!only_cd(p.text))
                if (std::string why = step_writes(p.text, reads, deep); !why.empty()) return why;
    }
    return {};
}

bool only_cd(std::string_view step) {
    if (!step.starts_with("cd")) return false;
    const Words w = read_words(step, {}, kDeepest);  // (a substitution is not looked into: it is not taken)
    return w.writes.empty() && w.words.size() == 2 && w.words[0].text == "cd" && !w.words[1].unknown;
}

}  // namespace

size_t PipeChain::step_at(u64 at) const {
    for (size_t i = 0; i < steps.size(); ++i)
        if (at <= steps[i].to || (i + 1 < steps.size() && at < steps[i + 1].from && at <= steps[i].to + 1)) return i;
    return steps.empty() ? 0 : steps.size() - 1;
}

PipeChain pipe_chain_at(std::string_view text, u64 at, const PipeReads& reads) {
    Scan scan;
    scan.s = text;
    scan.run();
    at = std::min<u64>(at, text.size());
    Found* best = nullptr;
    for (Found& f : scan.found) {
        if (at < f.chain.from || at > f.chain.to) continue;
        const bool several = f.chain.steps.size() > 1;
        if (!best) {
            best = &f;
            continue;
        }
        const bool best_several = best->chain.steps.size() > 1;
        if (several != best_several ? several : several ? f.depth < best->depth : f.depth >= best->depth) best = &f;
    }
    if (!best) {  // (beside one, on its line)
        const size_t nl = at ? text.rfind('\n', at - 1) : kNone, sol = nl == kNone ? 0 : nl + 1, eol = std::min(text.find('\n', at), text.size());
        for (Found& f : scan.found)
            if (f.chain.from <= eol && f.chain.to >= sol && (!best || f.chain.from <= at)) best = &f;
    }
    if (!best) return {};
    PipeChain c = std::move(best->chain);
    for (PipeStep& s : c.steps) s.writes = step_writes(s.text, reads, 0);
    return c;
}

std::string pipe_step_writes(std::string_view step, const PipeReads& reads) { return step_writes(step, reads, 0); }

std::string pipe_shell(std::string_view text) {
    if (!text.starts_with("#!")) return {};
    std::string_view line = text.substr(2, std::min(text.find('\n'), text.size()) - 2);
    std::string last;
    while (!line.empty()) {
        const size_t from = std::min(line.find_first_not_of(" \t\r"), line.size()), to = std::min(line.find_first_of(" \t\r", from), line.size());
        std::string_view w = line.substr(from, to - from);
        line.remove_prefix(to);
        w.remove_prefix(w.rfind('/') == kNone ? 0 : w.rfind('/') + 1);
        for (const std::string_view sh : {"sh", "bash", "dash", "zsh", "ksh", "mksh", "ash"})
            if (w == sh) return std::string(sh);
        if (w != "env" && !w.starts_with('-')) break;
    }
    return {};
}

}  // namespace blit
