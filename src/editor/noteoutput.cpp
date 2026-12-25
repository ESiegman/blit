#include "noteoutput.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <utility>

#include "diagramlang.hpp"
#include "sqltext.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
u32 fnv(u32 h, std::string_view s) {
    for (const char c : s) h = (h ^ static_cast<u8>(c)) * 16777619u;
    return h;
}
constexpr u32 kFnv = 2166136261u;

std::string hex8(u32 h) {
    char b[12];
    std::snprintf(b, sizeof b, "%08x", h);
    return b;
}

// The hash of cells one after another, each a step from the one before.
u32 run_step(u32 h, std::string_view code) {
    h = fnv(h, str_trim_right(code));
    return (h ^ 0x1e) * 16777619u;
}

// A text's lines, each [start, end) without its line break; one after the
// last line break, as an editor has it.
std::vector<std::pair<size_t, size_t>> lines_of(std::string_view text) {
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t at = 0;;) {
        const size_t nl = text.find('\n', at);
        size_t end = nl == kNone ? text.size() : nl;
        if (end > at && text[end - 1] == '\r') --end;
        out.emplace_back(at, end);
        if (nl == kNone) return out;
        at = nl + 1;
    }
}

// A line without the >s and blanks in front of it.
std::string_view inside(std::string_view line) {
    const size_t at = line.find_first_not_of(" \t>");
    return at == kNone ? std::string_view() : str_trim_right(line.substr(at));
}

// A line that is a saved picture and nothing else: its file's name, the
// width it is given, and where the text it goes by is in the line.
struct PictureLine {
    std::string name;
    u32 width = 0;
    size_t alt = 0, alt_end = 0;  // (in `line`)
    bool wiki = false;
};
bool picture_line(std::string_view line, PictureLine* out) {
    const std::string_view s = inside(line);
    if (s.empty()) return false;
    const size_t off = static_cast<size_t>(s.data() - line.data());
    const auto name_of = [](std::string_view path) {
        if (const size_t slash = path.rfind('/'); slash != kNone) path.remove_prefix(slash + 1);
        return std::string(path);
    };
    if (s.starts_with("![[") && s.ends_with("]]") && s.find("]]") == s.size() - 2) {
        const std::string_view in = s.substr(3, s.size() - 5);
        const size_t bar = std::min(in.find('|'), in.size());
        out->name = name_of(in.substr(0, bar));
        out->wiki = true;
        out->alt = off + 3 + bar, out->alt_end = off + s.size() - 2;
        if (const std::string_view said = in.substr(bar); !said.empty()) {
            const std::string_view size = said.substr(said.rfind('|') + 1);
            u32 w = 0;
            for (const char c : size) w = c >= '0' && c <= '9' && w < 100'000 ? w * 10 + static_cast<u32>(c - '0') : 1'000'000;
            if (!size.empty() && w < 100'000) out->width = w;
        }
        return note_said_picture(out->name);
    }
    if (s.starts_with("![") && s.ends_with(')')) {
        const size_t shut = s.find("](");
        if (shut == kNone || s.find(')') != s.size() - 1) return false;
        out->name = name_of(s.substr(shut + 2, s.size() - shut - 3));
        out->wiki = false;
        out->alt = off + 2, out->alt_end = off + shut;
        return note_said_picture(out->name);
    }
    return false;
}

}  // namespace

std::string note_kernel(std::string_view lang) {
    std::string l = str_lower(lang);
    // ("{python}", as Quarto and R Markdown write it, "{r}".)
    if (l.starts_with('{')) l = l.substr(1, l.find_first_of("}, ") == kNone ? kNone : l.find_first_of("}, ") - 1);
    if (l.starts_with('.')) l.erase(0, 1);
    static const std::map<std::string, std::string, std::less<>> kNames = {
        {"py", "python"}, {"python3", "python"}, {"ipython", "python"}, {"ipython3", "python"}, {"sh", "bash"}, {"shell", "bash"}, {"jl", "julia"},
        {"js", "javascript"}, {"node", "javascript"}, {"ts", "typescript"}, {"rs", "rust"}, {"c++", "cpp"}, {"cxx", "cpp"}, {"cc", "cpp"}, {"hs", "haskell"},
        {"rb", "ruby"}, {"kt", "kotlin"}, {"golang", "go"}, {"cs", "csharp"}, {"c#", "csharp"}, {"f#", "fsharp"}, {"ml", "ocaml"}, {"pl", "perl"}, {"clj", "clojure"}, {"luajit", "lua"},
        {"m", "matlab"}, {"octave", "matlab"}, {"duckdb", "sql"}};
    if (const auto it = kNames.find(l); it != kNames.end()) return it->second;
    static constexpr std::string_view kNoCode[] = {
        "", "text", "txt", "plain", "plaintext", "none", "output", "result", "console", "shell-session", "terminal", "log", "json", "jsonc", "json5", "jsonl", "yaml", "yml", "toml", "ini",
        "cfg", "conf", "properties", "csv", "tsv", "xml", "html", "css", "scss", "less", "svg", "markdown", "md", "mdx", "rst", "org", "diff", "patch", "math", "latex", "tex", "bibtex", "bib",
        "regex", "http", "dockerfile", "docker", "makefile", "make", "cmake", "ninja", "gitignore", "query", "tasks", "cards", "vega", "vega-lite", "dataview", "blocks", "raw", "wavedrom", "dot", "graphviz", "gv"};
    if (std::ranges::find(kNoCode, l) != std::end(kNoCode) || diagram_fence(l)) return {};
    return l;
}

bool note_frames(std::string_view kernel) { return kernel != "bash" && kernel != "zsh" && kernel != "c" && kernel != "cpp" && kernel != "lua" && kernel != "matlab"; }

namespace {

bool named_rows(std::string_view kernel, std::string_view code) {
    std::string name, why;
    return kernel == "sql" && sql_result_name(code, &name, &why) && !name.empty();
}

}  // namespace

std::vector<size_t> note_run_above(const std::vector<NoteRunCell>& cells, size_t k) {
    std::vector<size_t> out;
    if (k >= cells.size()) return out;
    const std::string& own = cells[k].kernel;
    for (size_t c = 0; c < k; ++c)
        if (cells[c].kernel == own || (own == "sql" && note_frames(cells[c].kernel)) || (note_frames(own) && named_rows(cells[c].kernel, cells[c].code))) out.push_back(c);
    return out;
}

std::string note_run_hash(const std::vector<std::string>& codes) {
    u32 h = kFnv;
    for (const std::string& c : codes) h = run_step(h, c);
    return hex8(h);
}

std::string note_said_picture(std::string_view run, std::string_view bytes, std::string_view ending) {
    return "cell-" + std::string(run) + "-" + hex8(fnv(fnv(kFnv, bytes), ending)) + "." + std::string(ending);
}

bool note_said_picture(std::string_view name) {
    const auto hex = [&](size_t from) {
        return std::ranges::all_of(name.substr(from, 8), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
    };
    return name.size() > 23 && name.starts_with("cell-") && hex(5) && name[13] == '-' && hex(14) && name[22] == '.' && name.find('.', 23) == kNone;
}

std::vector<NoteRunCell> note_run_cells(std::string_view text) {
    std::vector<NoteRunCell> out;
    if (text.find("```") == kNone && text.find("~~~") == kNone) return out;
    const std::vector<NoteCell> cells = note_read(text).cells;
    const std::vector<std::pair<size_t, size_t>> lines = lines_of(text);
    const auto line = [&](size_t k) { return text.substr(lines[k].first, lines[k].second - lines[k].first); };
    struct Kernel {
        u32 cells = 0, hash = kFnv;
    };
    std::map<std::string, Kernel> kernels;
    // (What note_run_above says, kept as it goes: `given`, what every kernel
    // has of the SQL above it, and what SQL depends on.)
    u32 given = kFnv;
    for (size_t c = 0; c < cells.size(); ++c) {
        const NoteCell& cell = cells[c];
        std::string kernel = cell.output() || !cell.closed ? std::string() : note_kernel(cell.lang);
        if (kernel.empty()) continue;
        NoteRunCell r;
        r.cell = cell;
        r.kernel = std::move(kernel);
        r.code = note_cell_code(text, cell);
        if (r.code.ends_with('\n')) r.code.pop_back();
        const bool frames = note_frames(r.kernel), sql = r.kernel == "sql";
        if (frames) kernels.try_emplace("sql", Kernel{});
        Kernel& k = kernels.try_emplace(r.kernel, Kernel{0, frames ? given : kFnv}).first->second;
        r.nth = ++k.cells;
        if (named_rows(r.kernel, r.code)) {
            for (auto& [name, other] : kernels)
                if (note_frames(name)) other.hash = run_step(other.hash, r.code);
            given = run_step(given, r.code);
        } else {
            k.hash = run_step(k.hash, r.code);
            if (frames && !sql) kernels["sql"].hash = run_step(kernels["sql"].hash, r.code);
        }
        r.end = cell.end;
        // What is saved: blocks and pictures one after another (blank lines
        // may be between), the first of them with the run it is of.
        size_t next = c + 1;
        for (size_t at = cell.end; at < lines.size();) {
            if (inside(line(at)).empty()) {
                if (++at > r.end + 1u) break;  // (one blank line)
                continue;
            }
            NoteSaid s;
            s.line = static_cast<u32>(at);
            PictureLine pic;
            while (next < cells.size() && cells[next].line < at) ++next;
            if (next < cells.size() && cells[next].line == at) {
                CellOutput info;
                if (cells[next].lang != "output" || !cells[next].closed || cells[next].quote != cell.quote || !cell_output(cells[next].info, &info)) break;
                if (r.said.empty() && info.run.empty()) break;  // (someone's own)
                if (r.said.empty()) r.run = info.run;
                s.kind = info.error ? NoteSaid::kError : info.markdown ? NoteSaid::kMarkdown : NoteSaid::kText;
                s.text = note_cell_code(text, cells[next]);
                if (s.text.ends_with('\n')) s.text.pop_back();
                s.end = cells[next].end;
            } else if (picture_line(line(at), &pic)) {
                s.kind = NoteSaid::kPicture;
                s.text = pic.name, s.width = pic.width;
                s.end = s.line + 1;
                if (r.said.empty()) r.run = pic.name.substr(5, 8);
            } else {
                break;
            }
            r.end = s.end;
            at = s.end;
            r.said.push_back(std::move(s));
        }
        r.now = hex8(k.hash);
        r.stale = !r.said.empty() && r.run != r.now;
        out.push_back(std::move(r));
    }
    return out;
}

bool note_said_put(std::string_view text, const NoteRunCell& cell, const std::vector<NoteSaid>& said, const std::string& run,
                   const std::function<std::string(const std::string& name, u32 width)>& picture, NoteEdit* out) {
    const std::vector<std::pair<size_t, size_t>> lines = lines_of(text);
    if (!cell.cell.closed || cell.cell.end == 0 || cell.cell.end > lines.size()) return false;
    const auto line = [&](size_t k) { return text.substr(lines[k].first, lines[k].second - lines[k].first); };
    // What is in front of the closing fence is in front of each line.
    const std::string_view fence_line = line(cell.cell.end - 1);
    const std::string prefix(fence_line.substr(0, std::min(fence_line.find_first_of("`~"), fence_line.size())));
    const std::string bare(str_trim_right(prefix));
    std::string put;
    const auto add = [&](std::string_view l) { put += "\n" + (l.empty() ? bare : prefix + std::string(l)); };
    size_t pictures = 0;
    bool after_picture = false, any = false;
    for (const NoteSaid& s : said) {
        if (s.kind == NoteSaid::kPicture) {
            // (A width someone gave the picture that was there stays.)
            u32 width = s.width;
            size_t n = 0;
            for (const NoteSaid& was : cell.said)
                if (was.kind == NoteSaid::kPicture && n++ == pictures && !width) width = was.width;
            ++pictures;
            if (after_picture) add("");
            add(picture(s.text, width));
            after_picture = any = true;
            continue;
        }
        size_t most = 2, ticks = 0;
        for (const char c : s.text) ticks = c == '`' ? ticks + 1 : 0, most = std::max(most, ticks);
        const std::string fence(most + 1, '`');
        add(fence + "output" + (s.kind == NoteSaid::kError ? " error" : s.kind == NoteSaid::kMarkdown ? " md" : "") + (any ? "" : " run:" + run));
        for (const std::string_view l : str_split(s.text, '\n')) add(l);
        add(fence);
        after_picture = false, any = true;
    }
    // From the end of the closing fence's line to that of the last line there is now.
    size_t from = lines[cell.cell.end - 1].second;
    size_t to = lines[std::min<size_t>(std::max(cell.end, cell.cell.end), lines.size()) - 1].second;
    if (after_picture && std::max(cell.end, cell.cell.end) < lines.size() && !inside(line(std::max(cell.end, cell.cell.end))).empty()) add("");
    std::string_view was = text.substr(from, to - from), now = put;
    if (was == now) return false;
    size_t head = 0;
    while (head < std::min(was.size(), now.size()) && was[head] == now[head]) ++head;
    while (head && head < was.size() && is_cont(static_cast<u8>(was[head]))) --head;
    while (head && head < now.size() && is_cont(static_cast<u8>(now[head]))) --head;
    was.remove_prefix(head), now.remove_prefix(head);
    size_t tail = 0;
    while (tail < std::min(was.size(), now.size()) && was[was.size() - 1 - tail] == now[now.size() - 1 - tail]) ++tail;
    while (tail && is_cont(static_cast<u8>(was[was.size() - tail]))) --tail;
    out->from = from + head, out->to = to - tail;
    out->text = std::string(now.substr(0, now.size() - tail));
    return true;
}

std::string note_outputs_marked(std::string_view text) {
    std::string out(text);
    if (text.find("run:") == kNone && text.find("cell-") == kNone) return out;
    const std::vector<std::pair<size_t, size_t>> lines = lines_of(text);
    const std::vector<NoteRunCell> cells = note_run_cells(text);
    for (size_t c = cells.size(); c-- > 0;) {  // (from the end, so that the places before stay)
        if (!cells[c].stale) continue;
        for (size_t k = cells[c].said.size(); k-- > 0;) {
            const NoteSaid& s = cells[c].said[k];
            const auto& [a, b] = lines[s.line];
            PictureLine pic;
            if (s.kind != NoteSaid::kPicture) out.insert(b, " stale");
            else if (picture_line(text.substr(a, b - a), &pic))
                out.replace(a + pic.alt, pic.alt_end - pic.alt, (pic.wiki ? "|" : "") + std::string(kStalePicture) + (pic.wiki && pic.width ? "|" + std::to_string(pic.width) : ""));
        }
    }
    return out;
}

}  // namespace blit
