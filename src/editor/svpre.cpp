#include "svpre.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 64;  // (macros in macros, files in files)
constexpr std::string_view kNoDefault = "\x01";

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }
bool word_first(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }

// From a quote to after the one that closes it (or the line's end).
size_t string_end(std::string_view s, size_t i) {
    for (++i; i < s.size() && s[i] != '"' && s[i] != '\n'; ++i)
        if (s[i] == '\\' && i + 1 < s.size()) ++i;
    return std::min(i + 1, s.size());
}

// The `ifdefs open where the reading is.
class Arms {
public:
    explicit Arms(const SvMacros& macros) : macros_(macros) {}
    bool reading() const { return arms_.empty() || (arms_.back().on && arms_.back().outer); }
    u32 open() const { return arms_.empty() ? 0 : arms_.back().line; }
    // A directive's word, what follows it at s[*at]: whether it was one of
    // these (*at then after the name it takes); `lost`, there is none open.
    bool take(std::string_view word, std::string_view s, size_t* at, u32 line, bool* lost) {
        const bool first = word == "ifdef" || word == "ifndef", with = first || word == "elsif";
        if (!with && word != "else" && word != "endif") return false;
        bool known = false;
        if (with) {
            size_t i = *at;
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
            const size_t from = i;
            while (i < s.size() && word_char(s[i])) ++i;
            known = macros_.contains(s.substr(from, i - from));
            *at = i;
        }
        if (first) {
            const bool on = (word == "ifdef") == known;
            arms_.push_back({on, on, reading(), line});
        } else if (arms_.empty()) {
            *lost = true;
        } else if (word == "endif") {
            arms_.pop_back();
        } else {
            Arm& a = arms_.back();
            a.on = !a.taken && (word == "else" || known);
            a.taken = a.taken || a.on;
        }
        return true;
    }

private:
    struct Arm {
        bool on, taken, outer;
        u32 line;
    };
    const SvMacros& macros_;
    std::vector<Arm> arms_;
};

class Reader {
public:
    Reader(const SvPreIo& io, SvMacros* macros, SvPre* out) : io_(io), macros_(*macros), out_(*out) {}
    bool file(const std::string& path, std::string_view s, int deep);
    std::string why;

private:
    void put(std::string_view t, u32 file, u32 line);
    void put_line(u32 file, u32 line);
    bool fail(const std::string& path, u32 line, const std::string& what) {
        if (why.empty()) why = path.substr(path.find_last_of('/') + 1) + ":" + std::to_string(line) + ": " + what;
        return false;
    }
    bool macro(std::string_view s, size_t* at, const std::string& path, u32 line, int deep, std::set<std::string>& within, std::string* text);
    bool expand(std::string_view s, const std::string& path, u32 line, int deep, std::set<std::string>& within, std::string* text);
    static bool arguments(std::string_view s, size_t* at, std::vector<std::string>* out);
    void define(std::string_view line);

    const SvPreIo& io_;
    SvMacros& macros_;
    SvPre& out_;
    bool fresh_ = true;  // (nothing yet on the line being written)
};

void Reader::put(std::string_view t, u32 file, u32 line) {
    for (const char c : t) {
        if (fresh_) out_.lines.push_back({file, line}), fresh_ = false;
        out_.text += c;
        if (c == '\n') fresh_ = true;
    }
}

// The line being written ended, so that what follows has a line of its own.
void Reader::put_line(u32 file, u32 line) {
    if (!fresh_) put("\n", file, line);
}

// The arguments from the ( at *at, to after its ).
bool Reader::arguments(std::string_view s, size_t* at, std::vector<std::string>* out) {
    size_t i = *at + 1, from = i;
    int depth = 0;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') {
            i = string_end(s, i) - 1;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if ((c == ')' && !depth) || (c == ',' && !depth)) {
            out->emplace_back(str_trim(s.substr(from, i - from)));
            from = i + 1;
            if (c == ')') return *at = i + 1, true;
        } else if (c == ')' || c == ']' || c == '}') {
            --depth;
        }
    }
    return false;
}

// The macro used at s[*at], a `, written out.
bool Reader::macro(std::string_view s, size_t* at, const std::string& path, u32 line, int deep, std::set<std::string>& within, std::string* text) {
    size_t i = *at + 1;
    const size_t from = i;
    while (i < s.size() && word_char(s[i])) ++i;
    const std::string name(s.substr(from, i - from));
    if (name == "__LINE__") return *text += std::to_string(line), *at = i, true;
    if (name == "__FILE__") return *text += "\"" + path + "\"", *at = i, true;
    const auto it = macros_.find(name);
    if (it == macros_.end()) return fail(path, line, "`" + name + " is not defined");
    if (deep > kDeepest || within.contains(name)) return fail(path, line, "`" + name + " is made of itself");
    const SvMacro m = it->second;
    std::vector<std::string> given;
    if (m.takes) {
        size_t k = i;
        while (k < s.size() && std::isspace(static_cast<unsigned char>(s[k]))) ++k;
        if (k >= s.size() || s[k] != '(' || !arguments(s, &k, &given)) return fail(path, line, "`" + name + " takes arguments");
        i = k;
        if (given.size() > m.args.size() && !(m.args.empty() && given.size() == 1 && given[0].empty())) return fail(path, line, "`" + name + " is given too many arguments");
        given.resize(m.args.size(), std::string(kNoDefault));
        for (size_t a = 0; a < given.size(); ++a) {
            if (given[a].empty() && m.args[a].second != kNoDefault) given[a] = m.args[a].second;
            if (given[a] == kNoDefault) {
                if (m.args[a].second == kNoDefault) return fail(path, line, "`" + name + " needs its argument " + m.args[a].first);
                given[a] = m.args[a].second;
            }
        }
    }
    *at = i;
    // (Its arguments put in; `` joins, `" and `\`" are a string's quotes, in which arguments go in as well.)
    std::string body;
    const std::string_view b = m.body;
    for (size_t k = 0; k < b.size();) {
        if (b[k] == '`' && k + 1 < b.size() && b[k + 1] == '`') {
            k += 2;
        } else if (b[k] == '`' && k + 1 < b.size() && b[k + 1] == '"') {
            body += '"', k += 2;
        } else if (b.substr(k).starts_with("`\\`\"")) {
            body += "\\\"", k += 4;
        } else if (b[k] == '"') {
            const size_t e = string_end(b, k);
            body += b.substr(k, e - k), k = e;
        } else if (word_first(b[k]) || b[k] == '$' || (b[k] == '`' && k + 1 < b.size() && word_first(b[k + 1]))) {
            size_t e = k + 1;
            while (e < b.size() && word_char(b[e])) ++e;
            const std::string_view w = b.substr(k, e - k);
            size_t a = 0;
            while (a < given.size() && m.args[a].first != w) ++a;
            body += a < given.size() ? std::string_view(given[a]) : w;
            k = e;
        } else if (std::isdigit(static_cast<unsigned char>(b[k]))) {  // (8'hff: not a word)
            while (k < b.size() && word_char(b[k])) body += b[k++];
        } else {
            body += b[k++];
        }
    }
    // (An argument may use the macro it is given to; its body may not.)
    std::set<std::string> in = within;
    if (body.find("`" + name) == std::string::npos || m.body.find("`" + name) != std::string::npos) in.insert(name);
    return expand(body, path, line, deep + 1, in, text);
}

bool Reader::expand(std::string_view s, const std::string& path, u32 line, int deep, std::set<std::string>& within, std::string* text) {
    Arms arms(macros_);  // (a macro can have an `ifdef of its own in it)
    bool lost = false;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '"') {
            const size_t e = string_end(s, i);
            for (; i < e; ++i) {
                if (s[i] == '\\' && i + 1 < e && s[i + 1] == '\n') ++i;  // (a string that goes on: one line of it now)
                else if (arms.reading()) *text += s[i];
            }
        } else if (s[i] == '`' && i + 1 < s.size() && word_first(s[i + 1])) {
            size_t e = i + 1;
            while (e < s.size() && word_char(s[e])) ++e;
            const std::string_view word = s.substr(i + 1, e - i - 1);
            if (arms.take(word, s, &e, line, &lost)) {
                if (lost) return fail(path, line, "`" + std::string(word) + " with no `ifdef in a macro");
                i = e;
            } else if (!arms.reading()) {
                i = e;
            } else if (word == "define" || word == "undef") {
                const size_t nl = std::min(s.find('\n', e), s.size());
                const std::string_view r = s.substr(e, nl - e);
                if (word == "define") define(r);
                else if (const auto it = macros_.find(str_trim(r)); it != macros_.end()) macros_.erase(it);
                i = nl;
            } else if (!macro(s, &i, path, line, deep, within, text)) {
                return false;
            }
        } else {
            if (arms.reading()) *text += s[i] == '\n' ? ' ' : s[i];
            ++i;
        }
    }
    if (arms.open()) return fail(path, line, "an `ifdef with no `endif in a macro");
    return true;
}

// What follows `define: "NAME(a, b=1) body".
void Reader::define(std::string_view line) {
    line = str_trim(line);
    size_t i = 0;
    while (i < line.size() && word_char(line[i])) ++i;
    const std::string name(line.substr(0, i));
    if (name.empty()) return;
    SvMacro m;
    if (i < line.size() && line[i] == '(') {
        std::vector<std::string> args;
        if (!arguments(line, &i, &args)) return;
        m.takes = true;
        for (const std::string& a : args) {
            if (a.empty()) continue;
            const size_t eq = a.find('=');
            m.args.emplace_back(str_trim(std::string_view(a).substr(0, eq)), eq == std::string::npos ? std::string(kNoDefault) : std::string(str_trim(std::string_view(a).substr(eq + 1))));
        }
    }
    m.body = str_trim(line.substr(i));
    macros_[name] = std::move(m);
}

bool Reader::file(const std::string& path, std::string_view s, int deep) {
    if (deep > kDeepest) return fail(path, 1, "files that include each other");
    const u32 id = static_cast<u32>(out_.files.size());
    out_.files.push_back(path);
    u32 line = 1;
    Arms arms(macros_);
    bool lost = false;
    size_t i = 0;
    // What a directive has after it, to the end of its line (`define's goes on after a \);
    // its comments left out.
    auto rest = [&](bool goes_on) {
        std::string r;
        while (i < s.size() && s[i] != '\n') {
            if (s[i] == '\\' && goes_on) {
                const size_t nl = i + 1 < s.size() && s[i + 1] == '\r' ? i + 2 : i + 1;
                if (nl < s.size() && s[nl] == '\n') {
                    r += '\n', i = nl + 1, ++line;
                    continue;
                }
            }
            if (s[i] == '"') {
                const size_t e = string_end(s, i);
                r += s.substr(i, e - i), i = e;
                continue;
            }
            if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/') {
                while (i < s.size() && s[i] != '\n') {
                    if (s[i] == '\\' && goes_on && i + 1 < s.size() && s[i + 1] == '\n') break;
                    ++i;
                }
                continue;
            }
            if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*') {
                size_t e = s.find("*/", i + 2);
                e = e == std::string_view::npos ? s.size() : e + 2;
                line += static_cast<u32>(std::ranges::count(s.substr(i, e - i), '\n'));
                r += ' ', i = e;
                continue;
            }
            r += s[i++];
        }
        return r;
    };
    while (i < s.size()) {
        const char c = s[i];
        if (c == '\n') {
            put("\n", id, line++);
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            size_t e = s.find("*/", i + 2);
            e = e == std::string_view::npos ? s.size() : e + 2;
            for (; i < e; ++i)
                if (s[i] == '\n') put("\n", id, line++);
            put(" ", id, line);
            continue;
        }
        if (c == '"') {
            size_t e = string_end(s, i);
            if (s.substr(i).starts_with("\"\"\"")) e = std::min(s.find("\"\"\"", i + 3), s.size() - 3) + 3;
            for (; i < e; ++i) {
                if (arms.reading() || s[i] == '\n') put(s.substr(i, 1), id, line);
                line += s[i] == '\n';
            }
            continue;
        }
        if (c == '\\' && arms.reading()) {  // (an escaped name: whatever is in it)
            while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) put(s.substr(i++, 1), id, line);
            continue;
        }
        if (c != '`' || i + 1 >= s.size() || !word_first(s[i + 1])) {
            if (arms.reading()) put(s.substr(i, 1), id, line);
            ++i;
            continue;
        }
        size_t e = i + 1;
        while (e < s.size() && word_char(s[e])) ++e;
        const std::string_view word = s.substr(i + 1, e - i - 1);
        const u32 at = line;
        if (size_t k = e; arms.take(word, s, &k, line, &lost)) {
            if (lost) return fail(path, line, "`" + std::string(word) + " with no `ifdef");
            i = k;
        } else if (!arms.reading()) {
            i = e;
            if (word == "define") rest(true);  // (its lines, whatever is on them)
            for (u32 l = at; l < line; ++l) put("\n", id, l);
        } else if (word == "define" || word == "undef") {
            const size_t from = i;
            i = e;
            const std::string r = rest(word == "define");
            if (word == "define") define(r);
            else if (const auto it = macros_.find(str_trim(r)); it != macros_.end()) macros_.erase(it);
            u32 l = at;
            for (size_t x = from; x < i; ++x) put(s.substr(x, 1), id, l), l += s[x] == '\n';
        } else if (word == "include") {
            i = e;
            std::string name(str_trim(rest(false)));
            if (name.starts_with('`')) {
                std::string x;
                std::set<std::string> in;
                if (!expand(name, path, line, 0, in, &x)) return false;
                name = str_trim(x);
            }
            const char close = name.starts_with('<') ? '>' : '"';
            const size_t end = name.size() > 1 ? name.find(close, 1) : std::string::npos;
            if (end == std::string::npos) return fail(path, line, "an `include with no file's name");
            name = name.substr(1, end - 1);
            std::vector<std::string> tries;
            if (name.starts_with('/')) tries.push_back(name);
            else {
                const size_t slash = path.find_last_of('/');
                tries.push_back((slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + name);
                for (const std::string& d : io_.incdirs) tries.push_back(d + "/" + name);
            }
            std::string text, found;
            for (const std::string& t : tries)
                if (io_.read(t, &text)) {
                    found = t;
                    break;
                }
            if (found.empty()) return fail(path, line, "`include \"" + name + "\" was not found");
            put_line(id, line);
            if (!file(found, text, deep + 1)) return false;
            put_line(id, line);
        } else if (word == "timescale" || word == "default_nettype" || word == "resetall" || word == "celldefine" || word == "endcelldefine" || word == "begin_keywords" ||
                   word == "end_keywords" || word == "pragma" || word == "unconnected_drive" || word == "nounconnected_drive" || word == "line" || word == "protect" ||
                   word == "endprotect" || word == "undefineall") {
            i = e;
            const std::string r = rest(false);
            if (word == "undefineall") macros_.clear();
            // (`line: the places are blit's own to keep.)
            if (word != "line") put_line(id, line), put("`" + std::string(word) + r, id, line);
        } else {
            std::string x;
            std::set<std::string> in;
            if (!macro(s, &i, path, line, 0, in, &x)) return false;
            line += static_cast<u32>(std::ranges::count(s.substr(e, i - e), '\n'));
            put(x, id, at);
            for (u32 l = at; l < line; ++l) put("\n", id, l);  // (as many lines as it was written on)
        }
    }
    if (arms.open()) return fail(path, arms.open(), "an `ifdef with no `endif");
    return true;
}

}  // namespace

bool sv_preprocess(const std::string& path, std::string_view text, const SvPreIo& io, SvMacros* macros, SvPre* out, std::string* why) {
    *out = {};
    Reader r(io, macros, out);
    const bool ok = r.file(path, text, 0);
    if (!ok) *why = r.why;
    if (!out->text.empty() && out->text.back() != '\n') out->text += '\n';
    return ok;
}

void sv_define(std::string_view define, SvMacros* macros) {
    const size_t eq = define.find('=');
    SvMacro m;
    if (eq != std::string_view::npos) m.body = define.substr(eq + 1);
    (*macros)[std::string(define.substr(0, eq))] = std::move(m);
}

}  // namespace blit
