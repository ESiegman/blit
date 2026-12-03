#include "remarks.hpp"

#include <algorithm>
#include <charconv>
#include <map>

#include "addrsrc.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

u32 number(std::string_view s) {
    u32 n = 0;
    s = trim(s);
    std::from_chars(s.data(), s.data() + s.size(), n);
    return n;
}

// A scalar as YAML writes it: 'single' ('' a quote), "double" (\ escapes), or plain.
std::string scalar(std::string_view v) {
    v = trim(v);
    std::string out;
    if (v.size() >= 2 && v.front() == '\'' && v.back() == '\'') {
        v = v.substr(1, v.size() - 2);
        for (size_t i = 0; i < v.size(); ++i) {
            out += v[i];
            if (v[i] == '\'' && i + 1 < v.size() && v[i + 1] == '\'') ++i;
        }
        return out;
    }
    if (v.size() >= 2 && v.front() == '"' && v.back() == '"') {
        v = v.substr(1, v.size() - 2);
        for (size_t i = 0; i < v.size(); ++i) {
            if (v[i] == '\\' && i + 1 < v.size()) {
                const char c = v[++i];
                out += c == 'n' ? '\n' : c == 't' ? '\t' : c;
            } else {
                out += v[i];
            }
        }
        return out;
    }
    return std::string(v);
}

// Whether a quoted scalar starting a value goes on past its line (a long
// one YAML wrapped): it opens a quote it does not close.
bool open_quote(std::string_view v) {
    v = trim(v);
    if (v.empty() || (v.front() != '\'' && v.front() != '"')) return false;
    const char q = v.front();
    if (v.size() == 1) return true;
    if (v.back() != q) return true;
    if (q == '\'') {  // (an even run of quotes at the end is quotes in it, not its end)
        size_t run = 0;
        for (size_t i = v.size(); i > 1 && v[i - 1] == '\''; --i) ++run;
        return run % 2 == 0;
    }
    size_t slashes = 0;
    for (size_t i = v.size() - 1; i > 1 && v[i - 1] == '\\'; --i) ++slashes;
    return slashes % 2 == 1;
}

// "{ File: a.cpp, Line: 5, Column: 10 }"
void debug_loc(std::string_view v, std::string* file, u32* line, u32* col) {
    v = trim(v);
    if (v.starts_with('{')) v.remove_prefix(1);
    if (v.ends_with('}')) v.remove_suffix(1);
    // (A file's name may be quoted, and have a comma in it.)
    while (!v.empty()) {
        v = trim(v);
        const size_t colon = v.find(':');
        if (colon == std::string_view::npos) break;
        const std::string_view key = trim(v.substr(0, colon));
        std::string_view rest = trim(v.substr(colon + 1));
        size_t end = 0;
        if (!rest.empty() && (rest[0] == '\'' || rest[0] == '"')) {
            const char q = rest[0];
            end = 1;
            while (end < rest.size()) {
                if (rest[end] == q && !(q == '\'' && end + 1 < rest.size() && rest[end + 1] == '\'')) break;
                end += rest[end] == q || (q == '"' && rest[end] == '\\') ? 2 : 1;
            }
            end = std::min(end + 1, rest.size());
        } else {
            end = std::min(rest.size(), rest.find(','));
        }
        const std::string_view val = rest.substr(0, end);
        if (key == "File") *file = scalar(val);
        else if (key == "Line") *line = number(val);
        else if (key == "Column") *col = number(val);
        rest.remove_prefix(end);
        rest = trim(rest);
        if (rest.starts_with(',')) rest.remove_prefix(1);
        v = rest;
    }
}

std::string demangle_word(const std::string& w) {
    if (w.starts_with("_Z")) return demangled(w);
    if (w.starts_with("__Z")) return demangled(w.substr(1));
    return w;
}

}  // namespace

bool looks_like_remarks(std::string_view text) {
    const size_t at = text.find_first_not_of(" \t\r\n");
    return at != std::string_view::npos && text.substr(at).starts_with("--- !");
}

std::vector<Remark> parse_remarks(std::string_view text, size_t most) {
    std::vector<Remark> out;
    Remark r;
    bool in = false, args = false;
    auto end = [&] {
        if (in && out.size() < most) out.push_back(std::move(r));
        r = Remark{};
        in = args = false;
    };
    // The lines, a quoted scalar YAML wrapped joined back into one.
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string line(text.substr(at, nl - at));
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (const size_t c = line.find(": "); c != std::string::npos && open_quote(std::string_view(line).substr(c + 2))) {
            while (at < text.size() && open_quote(std::string_view(line).substr(c + 2))) {
                nl = text.find('\n', at);
                if (nl == std::string_view::npos) nl = text.size();
                line += " ";
                line += trim(text.substr(at, nl - at));
                at = nl + 1;
            }
        }
        const std::string_view l = line;
        if (l.starts_with("--- !")) {
            end();
            in = true;
            r.kind = std::string(trim(l.substr(5)));
            continue;
        }
        if (l.starts_with("...")) {
            end();
            continue;
        }
        if (!in || trim(l).empty()) continue;
        if (l[0] != ' ' && l[0] != '-') {  // a key of the remark's own
            args = false;
            const size_t colon = l.find(':');
            if (colon == std::string_view::npos) continue;
            const std::string_view key = l.substr(0, colon), val = l.substr(colon + 1);
            if (key == "Pass") r.pass = scalar(val);
            else if (key == "Name") r.name = scalar(val);
            else if (key == "Function") r.function = demangle_word(scalar(val));
            else if (key == "DebugLoc") debug_loc(val, &r.file, &r.line, &r.col);
            else if (key == "Hotness") r.hotness = number(val);
            else if (key == "Args") args = true;
            continue;
        }
        if (!args) continue;
        // An Args entry ("  - String: ' will not be inlined into '"), or a key
        // of the one before it ("    DebugLoc: {...}", left out of the message).
        std::string_view t = trim(l);
        const bool entry = t.starts_with("- ");
        if (entry) t = trim(t.substr(2));
        const size_t colon = t.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view key = trim(t.substr(0, colon));
        if (!entry || key == "DebugLoc") continue;
        r.message += demangle_word(scalar(t.substr(colon + 1)));
    }
    end();
    return out;
}

std::string remarks_target(std::string_view path) {
    const std::string_view name = path.substr(path.find_last_of('/') + 1);
    if (const size_t at = name.find("-amdgcn-amd-amdhsa-"); at != std::string_view::npos) {
        std::string_view arch = name.substr(at + 19);
        arch = arch.substr(0, arch.find(".opt"));
        return std::string(arch);
    }
    if (const size_t at = name.find("-cuda-nvptx64-nvidia-cuda-"); at != std::string_view::npos) {
        std::string_view arch = name.substr(at + 26);
        return std::string(arch.substr(0, arch.find(".opt")));
    }
    return "host";
}

std::string remarks_table(const std::vector<std::pair<std::string, Remark>>& by_target) {
    auto cell = [](std::string s) {
        std::ranges::replace(s, '\t', ' ');
        std::ranges::replace(s, '\n', ' ');
        return s;
    };
    std::map<std::string, size_t> count;
    for (const auto& [target, r] : by_target) ++count[r.pass];
    std::vector<const std::pair<std::string, Remark>*> rows;
    for (const auto& x : by_target) rows.push_back(&x);
    std::ranges::stable_sort(rows, [&](const auto* a, const auto* b) {
        const size_t ca = count[a->second.pass], cb = count[b->second.pass];
        if (ca != cb) return ca > cb;
        if (a->second.pass != b->second.pass) return a->second.pass < b->second.pass;
        if (a->second.file != b->second.file) return a->second.file < b->second.file;
        return a->second.line < b->second.line;
    });
    std::string out = "Kind\tPass\tName\tFunction\tPlace\tTarget\tMessage\n";
    for (const auto* x : rows) {
        const Remark& r = x->second;
        std::string place = r.file.empty() ? std::string() : r.file + (r.line ? ":" + std::to_string(r.line) + (r.col ? ":" + std::to_string(r.col) : "") : "");
        out += cell(r.kind) + "\t" + cell(r.pass) + "\t" + cell(r.name) + "\t" + cell(r.function) + "\t" + cell(place) + "\t" + cell(x->first) + "\t" + cell(r.message) + "\n";
    }
    return out;
}

}  // namespace blit
