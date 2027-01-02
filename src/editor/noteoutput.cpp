#include "noteoutput.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <utility>

#include "diagramlang.hpp"
#include "fnv.hpp"
#include "noteblocks.hpp"
#include "sqltext.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

std::string hex8(u32 h) {
    char b[12];
    std::snprintf(b, sizeof b, "%08x", h);
    return b;
}

// The hash of cells one after another, each a step from the one before.
u32 run_step(u32 h, std::string_view code) {
    return fnv1a32("\x1e", fnv1a32(str_trim_right(code), h));
}

// Two hashes in one of the same length: the code's, and the files'.
std::string hex4(u32 h) {
    char b[8];
    std::snprintf(b, sizeof b, "%04x", (h >> 16) ^ (h & 0xffff));
    return b;
}
constexpr std::string_view kNotKnown = "????";
bool same_run(std::string_view run, std::string_view now) {
    return now.ends_with(kNotKnown) ? run.size() == now.size() && run.substr(0, 4) == now.substr(0, 4) : run == now;
}

// Whether what a cell leaves behind is there for those of `kernel` below it.
bool reaches(const NoteRunCell& c, std::string_view kernel) {
    if (note_database(c.kernel)) return c.kernel == kernel && std::ranges::any_of(sql_statements(c.code), [&](const SqlStatement& s) { return sql_writes(std::string_view(c.code).substr(s.from, s.to - s.from)); });
    if (c.kernel == kernel) return true;
    if (!note_frames(kernel)) return false;
    if (kernel == "sql") return note_frames(c.kernel);
    std::string name, why;
    return c.kernel == "sql" && sql_result_name(c.code, &name, &why) && !name.empty();
}

// What each cell depends on, hashed. A cell that uses another one, which may
// be below it, is worked out from that one's; going round in a circle, by
// its code alone.
class Runs {
public:
    using Code = std::function<const std::string&(size_t)>;
    Runs(const std::vector<NoteRunCell>& cells, const Code& code) : cells_(cells), code_(code), uses_(cells.size()) {}
    struct Of {
        u32 hash = kFnv32Start;
        std::set<std::string> files;
    };
    // `by_itself`: with no thought for the cells above it.
    Of run(size_t k, bool by_itself = false) {
        const NoteRunCell& c = cells_[k];
        Of out;
        if (!c.says_uses && !by_itself) out = before(chain(c.kernel), k);
        add(out, k);
        return out;
    }
    std::string said(size_t k, const NoteUsedFiles& files, std::vector<std::string>* names) {
        const Of of = run(k);
        if (names) names->assign(of.files.begin(), of.files.end());
        if (of.files.empty()) return hex8(of.hash);
        u32 h = kFnv32Start;
        for (const std::string& f : of.files) {
            const std::string is = files ? files(f) : std::string();
            if (is.empty()) return hex4(of.hash) + std::string(kNotKnown);
            h = run_step(run_step(h, f), is);
        }
        return hex4(of.hash) + hex4(h);
    }

private:
    struct Chain {
        std::vector<size_t> cells;
        std::vector<Of> after;  // after each of them, as far as asked for
    };
    // All that is there for cells of a kernel, in order (note_run_above).
    Chain& chain(const std::string& kernel) {
        const auto [it, fresh] = chains_.try_emplace(kernel);
        for (size_t k = 0; fresh && k < cells_.size(); ++k)
            if (!cells_[k].apart && reaches(cells_[k], kernel)) it->second.cells.push_back(k);
        return it->second;
    }
    struct Uses {
        enum : u8 { kNo, kNow, kDone } known = kNo;
        Of of;
    };
    const Of& uses(size_t k) {
        Uses& u = uses_[k];
        if (u.known != Uses::kNo) return u.of;
        u.known = Uses::kNow;
        Of of;
        for (const NoteRunUse& use : cells_[k].uses) {
            if (!use.file.empty()) {
                of.files.insert(use.file);
            } else if (use.cell == NoteRunUse::kNone) {
                of.hash = run_step(of.hash, use.code_hash);
            } else {
                const Of other = run(use.cell, cells_[use.cell].apart);
                of.hash = run_step(of.hash, hex8(other.hash));
                of.files.insert(other.files.begin(), other.files.end());
            }
        }
        u.of = std::move(of), u.known = Uses::kDone;
        return u.of;
    }
    void add(Of& to, size_t k) {
        to.hash = run_step(to.hash, code_(k));
        if (cells_[k].uses.empty()) return;
        const Of& of = uses(k);
        to.hash = run_step(to.hash, hex8(of.hash));
        to.files.insert(of.files.begin(), of.files.end());
    }
    // After those of the chain above cell k.
    Of before(Chain& c, size_t k) {
        const size_t n = static_cast<size_t>(std::ranges::lower_bound(c.cells, k) - c.cells.begin());
        while (c.after.size() < n) {
            const size_t at = c.after.size();
            Of next = at ? c.after[at - 1] : Of();
            add(next, c.cells[at]);
            if (c.after.size() == at) c.after.push_back(std::move(next));  // (else what it uses has gone further already)
        }
        return n ? c.after[n - 1] : Of();
    }
    const std::vector<NoteRunCell>& cells_;
    const Code& code_;
    std::vector<Uses> uses_;
    std::map<std::string, Chain> chains_;
};

// The cells' blocks put together, what each says it uses, and which are a
// part of something else.
void put_together(std::string_view text, const Note& note, std::vector<NoteRunCell>& cells) {
    const NoteCode code(text, note);
    const std::vector<NoteCodeBlock>& blocks = code.blocks();
    std::map<u32, u32> cell_at;  // (by its fence's line)
    for (u32 k = 0; k < cells.size(); ++k) cell_at[cells[k].cell.line] = k;
    for (u32 b = 0; b < blocks.size(); ++b) {
        const auto it = cell_at.find(blocks[b].cell.line);
        if (it == cell_at.end()) continue;
        NoteRunCell& c = cells[it->second];
        c.name = blocks[b].says.name;
        c.apart = !blocks[b].says.file.empty() || code.included(b);
        c.says_uses = blocks[b].says.says_uses;
        std::set<u32> seen{b};
        std::set<std::string> files;
        const auto uses = [&](const auto& self, u32 of) -> void {
            for (const std::string& u : blocks[of].says.uses) {
                const std::vector<u32> named = code.named(u);
                if (named.empty() && files.insert(u).second) c.uses.push_back({NoteRunUse::kNone, u, {}});
                for (const u32 n : named) {
                    if (!seen.insert(n).second) continue;
                    if (const auto cell = cell_at.find(blocks[n].cell.line); cell != cell_at.end()) {
                        c.uses.push_back({cell->second, {}, {}});
                        continue;
                    }
                    c.uses.push_back({NoteRunUse::kNone, {}, hex8(run_step(kFnv32Start, code.put_together({n}).text()))});
                    self(self, n);  // (what it uses itself)
                }
            }
        };
        uses(uses, b);
        if (std::ranges::none_of(blocks[b].lines, [](const std::string& l) { return l.find("<<") != std::string::npos; })) continue;
        NoteCodeOut out = code.put_together({b});
        c.code = out.text();
        if (c.code.ends_with('\n')) c.code.pop_back();
        for (const NoteCodeOut::From& f : out.from) c.lines.push_back(f.line);
        if (!out.wrong.empty()) c.wrong = "line " + std::to_string(out.wrong.front().line + 1) + ": " + out.wrong.front().what;
        for (const NoteCodeOut::Part& p : out.parts)
            if (seen.insert(p.block).second) uses(uses, p.block);
    }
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

bool note_frames(std::string_view kernel) { return !note_database(kernel) && kernel != "bash" && kernel != "zsh" && kernel != "c" && kernel != "cpp" && kernel != "lua" && kernel != "matlab"; }

std::vector<size_t> note_run_above(const std::vector<NoteRunCell>& cells, size_t k) {
    std::vector<size_t> out;
    for (size_t c = 0; k < cells.size() && c < k; ++c)
        if (!cells[c].apart && reaches(cells[c], cells[k].kernel)) out.push_back(c);
    return out;
}

std::string note_said_picture(std::string_view run, std::string_view bytes, std::string_view ending) {
    return "cell-" + std::string(run) + "-" + hex8(fnv1a32(ending, fnv1a32(bytes))) + "." + std::string(ending);
}

bool note_said_picture(std::string_view name) {
    const auto hex = [&](size_t from) {
        return std::ranges::all_of(name.substr(from, 8), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
    };
    return name.size() > 23 && name.starts_with("cell-") && hex(5) && name[13] == '-' && hex(14) && name[22] == '.' && name.find('.', 23) == kNone;
}

std::string note_run_hash(const std::vector<NoteRunCell>& cells, size_t of, const std::function<const std::string&(size_t)>& code, const NoteUsedFiles& files) {
    return Runs(cells, code).said(of, files, nullptr);
}

u32 NoteRunCell::note_line(size_t of) const {
    if (lines.empty()) return static_cast<u32>(std::min<size_t>(cell.line + 1 + of, cell.end - 1));
    return lines[std::min(of, lines.size() - 1)];
}

std::vector<NoteRunCell> note_run_cells(std::string_view text, const NoteUsedFiles& files) {
    std::vector<NoteRunCell> out;
    if (text.find("```") == kNone && text.find("~~~") == kNone) return out;
    const Note note = note_read(text);
    const std::vector<NoteCell>& cells = note.cells;
    const std::vector<std::pair<size_t, size_t>> lines = lines_of(text);
    const auto line = [&](size_t k) { return text.substr(lines[k].first, lines[k].second - lines[k].first); };
    for (size_t c = 0; c < cells.size(); ++c) {
        const NoteCell& cell = cells[c];
        std::string kernel = cell.output() || !cell.closed ? std::string() : note_kernel(cell.lang);
        if (kernel.empty()) continue;
        NoteRunCell r;
        r.cell = cell;
        r.kernel = std::move(kernel);
        r.code = note_cell_code(text, cell);
        if (r.code.ends_with('\n')) r.code.pop_back();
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
        out.push_back(std::move(r));
    }
    if (text.find("<<") != kNone || std::ranges::any_of(cells, [](const NoteCell& c) { return c.info.find('=') != std::string::npos; })) put_together(text, note, out);
    std::map<std::string, u32> kernels;
    for (NoteRunCell& r : out) {
        if (r.kernel == "sql")
            if (const std::string database = sql_cell_database(r.code); !database.empty()) r.kernel += " " + database;
        r.nth = ++kernels[r.kernel];
    }
    const std::function<const std::string&(size_t)> code = [&](size_t k) -> const std::string& { return out[k].code; };
    Runs runs(out, code);
    for (size_t k = 0; k < out.size(); ++k) {
        out[k].now = runs.said(k, files, &out[k].files);
        out[k].stale = !out[k].said.empty() && !same_run(out[k].run, out[k].now);
    }
    return out;
}

std::vector<size_t> note_cells_due(const std::vector<NoteRunCell>& cells, const std::vector<bool>& done, const std::vector<bool>& live) {
    std::vector<bool> due(cells.size());
    std::vector<size_t> look, out;
    const auto add = [&](size_t k) {
        if (cells[k].apart || due[k]) return;
        due[k] = true;
        look.push_back(k);
    };
    for (size_t k = 0; k < cells.size(); ++k)
        if (!done[k]) add(k);
    while (!look.empty()) {
        const size_t k = look.back();
        look.pop_back();
        const auto need = [&](size_t other) {
            if (other != k && reaches(cells[other], cells[k].kernel) && !live[other]) add(other);
        };
        if (!cells[k].says_uses)
            for (const size_t above : note_run_above(cells, k)) need(above);
        for (const NoteRunUse& u : cells[k].uses)
            if (u.cell != NoteRunUse::kNone) need(u.cell);
    }
    for (size_t k = 0; k < cells.size(); ++k)
        if (due[k]) out.push_back(k);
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
