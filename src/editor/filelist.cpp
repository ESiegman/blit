#include "filelist.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

// "a/./b/../c" as "a/c"; absolute stays absolute.
std::string normal(const std::string& p) {
    std::vector<std::string> parts;
    size_t at = 0;
    while (at <= p.size()) {
        size_t slash = p.find('/', at);
        if (slash == std::string::npos) slash = p.size();
        const std::string part = p.substr(at, slash - at);
        at = slash + 1;
        if (part.empty() || part == ".") continue;
        if (part == ".." && !parts.empty() && parts.back() != "..") {
            parts.pop_back();
            continue;
        }
        parts.push_back(part);
    }
    std::string out = !p.empty() && p[0] == '/' ? "/" : "";
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
    return out.empty() ? "." : out;
}

std::string folder_of(const std::string& path) { return path_dir(path).empty() ? "." : std::string(path_dir(path)); }

std::string absolute(const std::string& p, const std::string& base, const std::function<std::string(const std::string&)>& env) {
    if (p.starts_with("~/") && env) return normal(env("HOME") + p.substr(1));
    if (!p.empty() && p[0] == '/') return normal(p);
    return normal(base + "/" + p);
}

// $NAME, ${NAME} and $(NAME), as tools expand them.
std::string expand(std::string_view w, const std::function<std::string(const std::string&)>& env) {
    std::string out;
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i] != '$' || i + 1 >= w.size()) {
            out += w[i];
            continue;
        }
        size_t start = i + 1, end;
        const char open = w[start];
        if (open == '{' || open == '(') {
            const char close = open == '{' ? '}' : ')';
            end = w.find(close, start + 1);
            if (end == std::string_view::npos) {
                out += w[i];
                continue;
            }
            const std::string name(w.substr(start + 1, end - start - 1));
            out += env ? env(name) : std::string();
            i = end;
            continue;
        }
        end = start;
        while (end < w.size() && (std::isalnum(static_cast<unsigned char>(w[end])) || w[end] == '_')) ++end;
        if (end == start) {
            out += w[i];
            continue;
        }
        out += env ? env(std::string(w.substr(start, end - start))) : std::string();
        i = end - 1;
    }
    return out;
}

void add_once(std::vector<std::string>& v, const std::string& s) {
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}

// The parts of "+incdir+a+b" after its name: "a", "b".
std::vector<std::string> plus_parts(std::string_view w, size_t from) {
    std::vector<std::string> out;
    while (from < w.size()) {
        size_t plus = w.find('+', from);
        if (plus == std::string_view::npos) plus = w.size();
        if (plus > from) out.emplace_back(w.substr(from, plus - from));
        from = plus + 1;
    }
    return out;
}

bool starts_ci(std::string_view w, std::string_view with) {
    if (w.size() < with.size()) return false;
    for (size_t i = 0; i < with.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(w[i])) != with[i]) return false;
    return true;
}

// Switches known to take the next word as their value (tools' own: kept, not read as files).
bool takes_value(std::string_view w) {
    static const char* const kTakes[] = {"--top", "-top", "-o", "-s", "--timescale", "-timescale", "-L", "-work", "--work", "-l", "-P", "-G", "-pvalue", "--std", "-std"};
    for (const char* t : kTakes)
        if (w == t) return true;
    return false;
}

}  // namespace

std::vector<FileListWord> filelist_words(std::string_view text, const std::function<std::string(const std::string&)>& env) {
    std::vector<FileListWord> out;
    u32 line = 1, col = 1;
    size_t i = 0;
    auto step = [&] {
        if (text[i] == '\n') ++line, col = 1;
        else ++col;
        ++i;
    };
    while (i < text.size()) {
        const char c = text[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || (c == '\\' && i + 1 < text.size() && (text[i + 1] == '\n' || text[i + 1] == '\r'))) {
            step();
            continue;
        }
        if ((c == '/' && i + 1 < text.size() && text[i + 1] == '/') || c == '#') {
            while (i < text.size() && text[i] != '\n') step();
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            step(), step();
            while (i < text.size() && !(text[i] == '*' && i + 1 < text.size() && text[i + 1] == '/')) step();
            if (i < text.size()) step(), step();
            continue;
        }
        FileListWord w;
        w.line = line, w.col = col;
        std::string raw;
        if (c == '"' || c == '\'') {
            const char q = c;
            step();
            while (i < text.size() && text[i] != q && text[i] != '\n') raw += text[i], step();
            if (i < text.size() && text[i] == q) step();
        } else {
            while (i < text.size() && text[i] != ' ' && text[i] != '\t' && text[i] != '\r' && text[i] != '\n') {
                if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') break;  // (a comment right after it)
                raw += text[i], step();
            }
        }
        w.end_col = col;
        w.text = expand(raw, env);
        // (A name with nothing in it: its switch would take the next word for its value, or the list's folder.)
        if (w.text != raw && (w.text.empty() || w.text == "-I" || (w.text.size() == 8 && starts_ci(w.text, "+incdir+")) || w.text == "-D" || w.text == "-F" || w.text == "-f" || w.text == "-y" || w.text == "-v")) w.unset = raw;
        out.push_back(std::move(w));
    }
    return out;
}

FileList filelist_read(const std::string& path, const FileListIo& io, const std::string& run_dir) {
    FileList fl;
    std::set<std::string> reading;  // (the lists being read now: one that includes itself is a problem)
    const std::string top_dir = run_dir.empty() ? folder_of(normal(path)) : normal(run_dir);
    std::function<void(const std::string&, const std::string&, const FileListProblem*)> one = [&](const std::string& list, const std::string& base, const FileListProblem* from) {
        std::string text;
        const bool there = io.read && io.read(list, &text);
        fl.reads.push_back({FileListRead::kList, list, from ? from->list : std::string(), from ? from->line : 0, from ? from->col : 0, there});
        if (!there) {
            if (from) {
                FileListProblem p = *from;
                p.message = "no such file list: " + list;
                fl.problems.push_back(std::move(p));
            } else {
                fl.problems.push_back({list, 0, 0, "cannot read " + list, false});
            }
            return;
        }
        if (reading.contains(list)) {
            if (from) {
                FileListProblem p = *from;
                p.message = "includes itself: " + list;
                fl.problems.push_back(std::move(p));
            }
            return;
        }
        reading.insert(list);
        add_once(fl.lists, list);
        const std::vector<FileListWord> words = filelist_words(text, io.env);
        auto problem = [&](const FileListWord& w, std::string message, bool warning = false) { fl.problems.push_back({list, w.line, w.col, std::move(message), warning}); };
        auto check = [&](const std::string& p, FileListRead::Kind kind, const FileListWord& w) {
            const bool dir = kind == FileListRead::kIncDir || kind == FileListRead::kLibDir;
            const bool is = !io.exists || io.exists(p, dir);
            fl.reads.push_back({kind, p, list, w.line, w.col, is});
            if (!is) problem(w, std::string("no such ") + (dir ? "folder" : "file") + ": " + p);
        };
        auto nothing = [&](const FileListWord& w) { problem(w, "nothing is in " + w.unset + " (a variable that is not set?)"); };
        auto define = [&](const std::string& d, const FileListWord& w) {
            fl.defines.push_back(d);
            fl.reads.push_back({FileListRead::kDefine, d, list, w.line, w.col, true});
        };
        auto value = [&](size_t& k) -> const FileListWord* {
            if (k + 1 >= words.size()) {
                problem(words[k], words[k].text + " without its value");
                return nullptr;
            }
            if (words[++k].unset.empty()) return &words[k];
            nothing(words[k]);
            return nullptr;
        };
        for (size_t k = 0; k < words.size(); ++k) {
            const FileListWord& w = words[k];
            const std::string& t = w.text;
            if (!w.unset.empty()) {
                nothing(w);
            } else if (t.empty()) {
                problem(w, "an empty name");
            } else if (t == "-f" || t == "-F" || t == "-c" || t == "-file") {
                const FileListWord* v = value(k);
                if (!v) continue;
                const std::string sub = absolute(v->text, t == "-F" ? folder_of(list) : base, io.env);
                FileListProblem at{list, v->line, v->col, {}, false};
                one(sub, t == "-F" ? folder_of(sub) : base, &at);
            } else if (starts_ci(t, "+incdir+")) {
                for (const std::string& d : plus_parts(t, 8)) {
                    const std::string a = absolute(d, base, io.env);
                    check(a, FileListRead::kIncDir, w);
                    add_once(fl.incdirs, a);
                }
            } else if (t == "-I" || t == "--include-directory" || t == "-incdir") {
                const FileListWord* v = value(k);
                if (!v) continue;
                const std::string a = absolute(v->text, base, io.env);
                check(a, FileListRead::kIncDir, *v);
                add_once(fl.incdirs, a);
            } else if (t.size() > 2 && t.starts_with("-I")) {
                const std::string a = absolute(t.substr(2), base, io.env);
                check(a, FileListRead::kIncDir, w);
                add_once(fl.incdirs, a);
            } else if (starts_ci(t, "+define+")) {
                for (const std::string& d : plus_parts(t, 8)) define(d, w);
            } else if (t == "-D" || t == "--define-macro") {
                if (const FileListWord* v = value(k)) define(v->text, *v);
            } else if (t.size() > 2 && t.starts_with("-D")) {
                define(t.substr(2), w);
            } else if (t == "-y") {
                const FileListWord* v = value(k);
                if (!v) continue;
                const std::string a = absolute(v->text, base, io.env);
                check(a, FileListRead::kLibDir, *v);
                add_once(fl.libdirs, a);
            } else if (t == "-v") {
                const FileListWord* v = value(k);
                if (!v) continue;
                const std::string a = absolute(v->text, base, io.env);
                check(a, FileListRead::kLibFile, *v);
                add_once(fl.libfiles, a);
            } else if (starts_ci(t, "+libext+")) {
                for (const std::string& e : plus_parts(t, 8)) add_once(fl.libexts, e);
            } else if (t == "--top" || t == "-top" || t == "--top-module") {
                if (const FileListWord* v = value(k)) fl.top = v->text;
            } else if (t.starts_with("--top=")) {
                fl.top = t.substr(6);
            } else if (t[0] == '-' || t[0] == '+') {
                fl.other.push_back(t);
                if (takes_value(t) && k + 1 < words.size()) fl.other.push_back(words[++k].text);
            } else {
                const std::string a = absolute(t, base, io.env);
                check(a, FileListRead::kFile, w);
                add_once(fl.files, a);
            }
        }
        reading.erase(list);
    };
    const std::string first = normal(path);
    one(first, top_dir, nullptr);
    return fl;
}

std::string filelist_path_at(std::string_view word, const std::string& base) {
    std::string w(word);
    while (!w.empty() && (w.back() == ',' || w.back() == ';')) w.pop_back();
    if (w.empty()) return {};
    if (starts_ci(w, "+incdir+")) {
        const std::vector<std::string> parts = plus_parts(w, 8);
        return parts.empty() ? std::string() : absolute(parts[0], base, nullptr);
    }
    if (starts_ci(w, "+define+") || starts_ci(w, "+libext+") || w[0] == '+') return {};
    if (w.size() > 2 && w.starts_with("-I")) return absolute(w.substr(2), base, nullptr);
    if (w[0] == '-') return {};
    return absolute(w, base, nullptr);
}

std::vector<std::string> filelist_candidates(const std::vector<std::string>& names_in_root, const std::string& want) {
    std::vector<std::string> out;
    auto have = [&](const std::string& n) { return std::find(names_in_root.begin(), names_in_root.end(), n) != names_in_root.end(); };
    if (!want.empty()) out.push_back(want);
    for (const char* n : {"files.f", "rtl.f", "sources.f", "filelist.f", "verible.filelist"})
        if (have(n)) add_once(out, n);
    std::vector<std::string> rest;
    for (const std::string& n : names_in_root)
        if (n.size() > 2 && n.ends_with(".f")) rest.push_back(n);
    std::sort(rest.begin(), rest.end());
    for (const std::string& n : rest) add_once(out, n);
    return out;
}

}  // namespace blit
