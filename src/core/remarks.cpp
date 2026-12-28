#include "remarks.hpp"

#include <algorithm>
#include <charconv>
#include <map>

#include "addrsrc.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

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

// ---------------------------------------------------------------- GCC's

constexpr std::string_view kGccRecord = "[{\"format\": \"1\", \"generator\"";

// Past a JSON value at text[at] (which is well formed: its end is only
// looked for): what a record is, before it is read.
size_t past_value(std::string_view text, size_t at) {
    u32 depth = 0;
    for (; at < text.size(); ++at) {
        const char c = text[at];
        if (c == '"') {
            for (++at; at < text.size() && text[at] != '"'; ++at)
                if (text[at] == '\\') ++at;
        } else if (c == '{' || c == '[') {
            ++depth;
            continue;
        } else if (c == '}' || c == ']') {
            if (depth == 0) return at;  // (the end of what it is in)
            --depth;
        } else if (depth || (c != ',' && c != ' ' && c != '\n')) {
            continue;
        } else {
            return at;
        }
        if (!depth) return std::min(at + 1, text.size());
    }
    return text.size();
}
size_t past_comma(std::string_view text, size_t at) {
    const size_t to = text.find_first_not_of(", \t\r\n", at);
    return to == std::string_view::npos ? text.size() : to;
}

void gcc_passes(json::Value list, std::map<std::string, std::string, std::less<>>* names) {
    for (const json::Value p : list) {
        names->emplace(std::string(p["id"].str()), std::string(p["name"].str()));
        gcc_passes(p["children"], names);
    }
}

const char* gcc_kind(std::string_view k) { return k == "success" || k == "optimized" ? "Passed" : k == "failure" || k == "missed" ? "Missed" : "Analysis"; }

// Its line breaks as spaces, none at its ends.
std::string one_line(std::string_view s) {
    std::string out;
    for (const char c : s) {
        const bool space = c == '\n' || c == '\r' || c == '\t' || c == ' ';
        if (!space) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void gcc_record(json::Value v, const std::string& pass, bool step, size_t most, std::vector<Remark>* out) {
    if (out->size() >= most) return;
    Remark r;
    const bool scope = v["kind"].str() == "scope";
    r.kind = gcc_kind(v["kind"].str());
    r.pass = pass;
    r.step = step || scope;
    r.function = demangle_word(std::string(v["function"].str()));
    const json::Value at = v["location"], count = v["count"];
    r.file = std::string(at["file"].str());
    r.line = static_cast<u32>(at["line"].integer()), r.col = static_cast<u32>(at["column"].integer());
    // (A guess at how often it runs is not a profile's count.)
    if (const std::string_view q = count["quality"].str(); q == "precise" || q == "adjusted" || q == "auto-fdo" || q == "afdo") r.hotness = static_cast<u64>(std::max<i64>(0, count["value"].integer()));
    std::string said;
    for (const json::Value m : v["message"]) {
        if (m.is_string()) said += m.str();
        else
            for (const char* key : {"expr", "stmt", "symtab_node"})
                if (m[key].is_string()) said += m[key].str();
    }
    r.message = one_line(said);
    if (!r.message.empty()) out->push_back(std::move(r));
    for (const json::Value c : v["children"]) gcc_record(c, pass, true, most, out);
}

// GCC's record: [what made it, its passes, its records]. It is large (47 MB
// for 500 lines of C++), nearly all of it steps: each record's end is found,
// and only what is asked for is read.
std::vector<Remark> gcc_json(std::string_view text, size_t most, bool steps) {
    std::vector<Remark> out;
    size_t at = past_comma(text, past_value(text, text.find('[') + 1));
    size_t end = past_value(text, at);
    json::Doc doc;
    std::map<std::string, std::string, std::less<>> passes;
    if (doc.parse(std::string(text.substr(at, end - at)))) gcc_passes(doc.root(), &passes);
    at = past_comma(text, end);
    if (at >= text.size() || text[at] != '[') return out;
    for (at = past_comma(text, at + 1); at < text.size() && text[at] == '{' && out.size() < most; at = past_comma(text, end)) {
        end = past_value(text, at);
        const std::string_view r = text.substr(at, end - at);
        // (Its kind and its pass are said before its message and what is under it.)
        const auto said = [&](std::string_view key) {
            const size_t k = r.find(key);
            return k == std::string_view::npos ? std::string_view() : r.substr(k + key.size(), r.find('"', k + key.size()) - k - key.size());
        };
        const auto pass = passes.find(said("\"pass\": \""));
        const std::string name = pass == passes.end() ? std::string() : pass->second;
        if (said("\"kind\": \"") == "scope" && (!steps || name != "vect")) continue;
        if (doc.parse(std::string(r))) gcc_record(doc.root(), name, false, most, &out);
    }
    return out;
}

// A line of -fopt-info's ("a.c:16:23: optimized: loop vectorized"): where its
// place, its kind and what it says are. A step's is a space further in.
bool gcc_line(std::string_view l, Remark* r) {
    for (const std::string_view kind : {": optimized: ", ": missed: ", ": note: "}) {
        const size_t k = l.find(kind);
        if (k == std::string_view::npos) continue;
        const std::string_view place = l.substr(0, k), said = l.substr(k + kind.size());
        const size_t c = place.rfind(':');
        const size_t n = c == std::string_view::npos || c == 0 ? std::string_view::npos : place.rfind(':', c - 1);
        if (n == std::string_view::npos || n == 0) return false;
        r->line = number(place.substr(n + 1, c - n - 1)), r->col = number(place.substr(c + 1));
        if (!r->line) return false;
        r->file = std::string(place.substr(0, n));
        r->kind = gcc_kind(kind.substr(2, kind.size() - 4));
        r->step = said.starts_with(' ');
        r->message = one_line(said);
        if (r->message.starts_with(' ')) r->message.erase(0, 1);
        return true;
    }
    return false;
}

std::vector<Remark> gcc_text(std::string_view text, size_t most, bool steps) {
    std::vector<Remark> out;
    for (size_t at = 0; at < text.size() && out.size() < most;) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        Remark r;
        if (gcc_line(text.substr(at, nl - at), &r) && (steps || !r.step)) out.push_back(std::move(r));
        at = nl + 1;
    }
    return out;
}

bool looks_like_gcc_text(std::string_view text) {
    // (A build's output with such lines among its warnings is a build's output.)
    for (const std::string_view w : {": warning: ", ": error: "})
        if (text.substr(0, 1u << 16).find(w) != std::string_view::npos) return false;
    Remark r;
    for (int lines = 0; lines < 20 && !text.empty(); ++lines) {  // (its first lines may be of no place)
        const size_t nl = std::min(text.find('\n'), text.size());
        if (gcc_line(text.substr(0, nl), &r)) return r.kind != "Analysis" || r.message.find("vectorized") != std::string::npos || r.message.find("===") != std::string::npos;
        text.remove_prefix(std::min(nl + 1, text.size()));
    }
    return false;
}

}  // namespace

bool remarks_file(std::string_view path) {
    return std::ranges::any_of(kRemarksEndings, [&](std::string_view e) { return path.ends_with(e); });
}

bool looks_like_remarks(std::string_view text) {
    const size_t at = text.find_first_not_of(" \t\r\n");
    if (at == std::string_view::npos) return false;
    text.remove_prefix(at);
    return text.starts_with("--- !") || text.starts_with(kGccRecord) || looks_like_gcc_text(text);
}

std::vector<Remark> parse_remarks(std::string_view text, size_t most, bool steps) {
    if (const size_t first = text.find_first_not_of(" \t\r\n"); first != std::string_view::npos && !text.substr(first).starts_with("--- !"))
        return text.substr(first).starts_with(kGccRecord) ? gcc_json(text.substr(first), most, steps) : gcc_text(text, most, steps);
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
    // (k-hip-amdgcn-amd-amdhsa-gfx942.opt.yaml; from ROCm 10.2 k-hip-amdgpu9.42-amd-amdhsa-gfx942.)
    if (const size_t at = name.find("-amd-amdhsa-"); at != std::string_view::npos) {
        std::string_view arch = name.substr(at + 12);
        arch = arch.substr(0, arch.find(".opt"));
        return std::string(arch);
    }
    if (const size_t at = name.find("-cuda-nvptx64-nvidia-cuda-"); at != std::string_view::npos) {
        std::string_view arch = name.substr(at + 26);
        return std::string(arch.substr(0, arch.find(".opt")));
    }
    return "host";
}

std::string remarks_table(const std::vector<std::pair<std::string, Remark>>& by_target, const std::vector<u64>& heat, const std::function<std::string(u64)>& share) {
    auto cell = [](std::string s) {
        std::ranges::replace(s, '\t', ' ');
        std::ranges::replace(s, '\n', ' ');
        return s;
    };
    std::map<std::string, size_t> count;
    for (const auto& [target, r] : by_target) ++count[r.pass];
    std::vector<const std::pair<std::string, Remark>*> rows;
    for (const auto& x : by_target) rows.push_back(&x);
    const auto hot = [&](const auto* x) { return heat.empty() ? x->second.hotness : heat[static_cast<size_t>(x - by_target.data())]; };
    const bool any = std::ranges::any_of(rows, [&](const auto* x) { return hot(x) > 0; });
    std::ranges::stable_sort(rows, [&](const auto* a, const auto* b) {
        if (hot(a) != hot(b)) return hot(a) > hot(b);
        const size_t ca = count[a->second.pass], cb = count[b->second.pass];
        if (ca != cb) return ca > cb;
        if (a->second.pass != b->second.pass) return a->second.pass < b->second.pass;
        if (a->second.file != b->second.file) return a->second.file < b->second.file;
        return a->second.line < b->second.line;
    });
    std::string out = std::string(!any ? "" : heat.empty() ? "Hotness\t" : "Profile\t") + "Kind\tPass\tName\tFunction\tPlace\tTarget\tMessage\n";
    for (const auto* x : rows) {
        const Remark& r = x->second;
        std::string place = r.file.empty() ? std::string() : r.file + (r.line ? ":" + std::to_string(r.line) + (r.col ? ":" + std::to_string(r.col) : "") : "");
        if (any) out += (heat.empty() ? std::to_string(hot(x)) : hot(x) ? share(hot(x)) : std::string()) + "\t";
        out += cell(r.kind) + "\t" + cell(r.pass) + "\t" + cell(r.name) + "\t" + cell(r.function) + "\t" + cell(place) + "\t" + cell(x->first) + "\t" + cell(r.message) + "\n";
    }
    return out;
}

}  // namespace blit
