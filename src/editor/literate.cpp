#include "literate.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

#include "git.hpp"
#include "statedb.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kNone = NoteCodeOut::kNone;
constexpr u64 kPairsMost = 1'000'000;  // (lines of a change set against those they replace, one by one, at most)

bool blank(std::string_view s) { return s.find_first_not_of(" \t") == std::string_view::npos; }

// A number for each line, the same for lines that say the same.
std::vector<u64> numbers(const std::vector<std::string>& lines) {
    std::vector<u64> out;
    out.reserve(lines.size());
    for (const std::string& l : lines) {
        u64 h = 1469598103934665603ull;
        if (!blank(l))
            for (const char c : l) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
        out.push_back(h);
    }
    return out;
}
std::vector<GitHunk> differences(const std::vector<std::string>& was, const std::vector<std::string>& now) { return diff_lines(numbers(was), numbers(now)); }

std::string joined(const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& l : lines) out += blank(l) ? std::string_view() : std::string_view(l), out += '\n';
    return out;
}

// "src/lexer.cpp" of "./src//x/../lexer.cpp".
std::string tidied(std::string_view path) {
    const bool whole = path.starts_with('/');
    std::vector<std::string_view> parts;
    for (const std::string_view p : str_split(path, '/')) {
        if (p.empty() || p == ".") continue;
        if (p == ".." && !parts.empty() && parts.back() != ".." && parts.back() != "~") parts.pop_back();
        else if (p != ".." || !whole) parts.push_back(p);
    }
    std::string out = whole ? "/" : "";
    for (size_t k = 0; k < parts.size(); ++k) out += (k ? "/" : "") + std::string(parts[k]);
    return out;
}

// Which line of `now` each of `was` is (or would be), and the other way.
u32 led(const std::vector<GitHunk>& hunks, u32 line, bool back, bool* same) {
    i64 shift = 0;
    *same = true;
    for (const GitHunk& h : hunks) {
        const u32 from = back ? h.line : h.old_line, n = back ? h.count : h.removed;
        const u32 to = back ? h.old_line : h.line, m = back ? h.removed : h.count;
        if (line < from) break;
        if (line < from + n) {
            *same = false;
            return m ? to + std::min(line - from, m - 1) : to ? to - 1 : 0;
        }
        shift = static_cast<i64>(to) + m - from - n;
    }
    return static_cast<u32>(line + shift);
}

// How alike two lines are, from 0 to 1.
double alike(std::string_view a, std::string_view b) {
    a = str_trim(a), b = str_trim(b);
    if (a.empty() || b.empty()) return a.empty() && b.empty() ? 1 : 0;
    const size_t least = std::min(a.size(), b.size());
    size_t head = 0, tail = 0;
    while (head < least && a[head] == b[head]) ++head;
    while (tail < least - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;
    return static_cast<double>(head + tail) / static_cast<double>(std::max(a.size(), b.size()));
}

// Changes to a file, given to the parts its lines came from.
class Bringer {
public:
    Bringer(const NoteCodeOut& code, const std::vector<std::string>& wanted) : code_(code), wanted_(wanted), first_(code.parts.size(), kNone), last_(code.parts.size(), kNone) {
        for (u32 k = 0; k < code.lines.size(); ++k)
            for (u32 p = code.from[k].part; p != kNone; p = code.parts[p].parent) {
                if (first_[p] == kNone) first_[p] = k;
                last_[p] = k;
            }
    }
    // What becomes of a part's lines, by their line of the note.
    struct Ops {
        std::map<u32, std::vector<std::string>> before;   // put in before it
        std::map<u32, std::optional<std::string>> made;   // it is this now (nothing: it is gone)
        bool operator==(const Ops&) const = default;
    };
    std::map<u32, Ops> ops;  // by the part
    std::string why;
    u32 line = 0;

    bool go() {
        for (const GitHunk& h : differences(code_.lines, wanted_))
            if (!hunk(h)) return false;
        return true;
    }

private:
    struct Spot {
        u32 part = 0, before = 0;
        bool gone = false;  // it is beside a line these take the place of
    };
    bool holds(u32 part, u32 w) const { return blank(wanted_[w]) || wanted_[w].starts_with(code_.parts[part].lead); }
    std::string of(u32 part, u32 w) const {
        const size_t lead = code_.parts[part].lead.size();
        return blank(wanted_[w]) && lead ? std::string() : note_code_escaped(std::string_view(wanted_[w]).substr(lead));
    }

    bool hunk(const GitHunk& h) {
        const u32 n = h.removed, m = h.count;
        std::vector<u32> pair(m, kNone);  // which old line each new one is
        if (n && m && static_cast<u64>(n) * m <= kPairsMost) {
            // The cheapest way from the old lines to the new ones, a line made another costing how unalike they are.
            constexpr double kGone = 0.45, kNew = 0.45, kNever = 1e9;
            std::vector<double> cost(static_cast<size_t>(n + 1) * (m + 1));
            const auto at = [&](u32 i, u32 j) -> double& { return cost[static_cast<size_t>(i) * (m + 1) + j]; };
            const auto turned = [&](u32 i, u32 j) { return holds(code_.from[h.old_line + i].part, h.line + j) ? 0.89 * (1 - alike(code_.lines[h.old_line + i], wanted_[h.line + j])) : kNever; };
            for (u32 i = 0; i <= n; ++i)
                for (u32 j = 0; j <= m; ++j) {
                    if (!i && !j) continue;
                    double c = kNever;
                    if (i) c = std::min(c, at(i - 1, j) + kGone);
                    if (j) c = std::min(c, at(i, j - 1) + kNew);
                    if (i && j) c = std::min(c, at(i - 1, j - 1) + turned(i - 1, j - 1));
                    at(i, j) = c;
                }
            for (u32 i = n, j = m; i && j;) {
                if (at(i, j) == at(i - 1, j - 1) + turned(i - 1, j - 1)) --i, --j, pair[j] = i;
                else if (at(i, j) == at(i - 1, j) + kGone) --i;
                else --j;
            }
        } else if (n == m) {
            for (u32 j = 0; j < m; ++j)
                if (holds(code_.from[h.old_line + j].part, h.line + j)) pair[j] = j;
        }
        for (u32 i = 0; i < n; ++i) ops[code_.from[h.old_line + i].part].made[code_.from[h.old_line + i].line] = std::nullopt;
        u32 next = 0;  // (the old line after those taken so far)
        for (u32 j = 0; j < m;) {
            if (pair[j] != kNone) {
                const NoteCodeOut::From& f = code_.from[h.old_line + pair[j]];
                ops[f.part].made[f.line] = of(f.part, h.line + j);
                next = pair[j] + 1, ++j;
                continue;
            }
            u32 end = j;
            while (end < m && pair[end] == kNone) ++end;
            // (With no old line kept after them, they are where those gone were: after the last of them.)
            const u32 upto = end < m ? pair[end] : n;
            if (!put_in(h.old_line + upto, h.line + j, h.line + end, next < upto ? h.old_line + next : h.old_line + upto)) return false;
            j = end;
        }
        return true;
    }

    // New lines [from, to) put in the file before its old line `at`, or
    // before one from `first` on that is gone: in a part that ends or starts
    // there and can hold them, the innermost first.
    bool put_in(u32 at, u32 from, u32 to, u32 first) {
        std::vector<Spot> spots;  // in the order they are in the file
        const u32 count = static_cast<u32>(code_.lines.size());
        const auto after = [&](u32 k) {
            const bool gone = k >= first;
            u32 p = code_.from[k].part;
            spots.push_back({p, code_.from[k].line + 1, gone});
            for (; last_[p] == k && code_.parts[p].parent != kNone; p = code_.parts[p].parent) spots.push_back({code_.parts[p].parent, code_.parts[p].at + 1, gone});
        };
        const auto before = [&](u32 k) {
            const bool gone = k < at;
            std::vector<Spot> in;
            u32 p = code_.from[k].part;
            in.push_back({p, code_.from[k].line, gone});
            for (; first_[p] == k && code_.parts[p].parent != kNone; p = code_.parts[p].parent) in.push_back({code_.parts[p].parent, code_.parts[p].at, gone});
            spots.insert(spots.end(), in.rbegin(), in.rend());
        };
        if (first) after(first - 1);
        for (u32 k = first; k < at; ++k) {
            before(k);
            after(k);
        }
        if (at < count) before(at);
        if (spots.empty()) spots.push_back({0, code_.parts.empty() ? 0 : first_line_, false});  // (a file with nothing in it)
        const auto better = [&](const Spot& a, const Spot& b) {
            const size_t in = code_.parts[a.part].lead.size(), was = code_.parts[b.part].lead.size();
            return in != was ? in > was : a.gone && !b.gone;
        };
        size_t least = 0;
        while (from < to) {
            size_t best = spots.size();
            u32 upto = to;
            for (; upto > from && best == spots.size(); --upto)
                for (size_t s = least; s < spots.size(); ++s) {
                    bool all = true;
                    for (u32 w = from; w < upto && all; ++w) all = holds(spots[s].part, w);
                    if (all && (best == spots.size() || better(spots[s], spots[best]))) best = s;
                }
            if (best == spots.size()) {
                line = from;
                why = "it is indented less than the block it is in, which the note has further in";
                return false;
            }
            ++upto;  // (the loop's last step)
            std::vector<std::string>& into = ops[spots[best].part].before[spots[best].before];
            for (; from < upto; ++from) into.push_back(of(spots[best].part, from));
            least = best;
        }
        return true;
    }

public:
    u32 first_line_ = 0;

private:
    const NoteCodeOut& code_;
    const std::vector<std::string>& wanted_;
    std::vector<u32> first_, last_;  // each part's lines in the file, those of the parts in it too
};

// What is in front of each line of a cell's code, and of an empty one.
struct Front {
    std::string line, empty;
};
Front front_of(const std::vector<std::string>& note, std::string_view text, const NoteCell& cell) {
    Front out;
    const std::vector<u32> cuts = note_cell_cuts(text, cell);
    for (size_t k = 0; k < cuts.size(); ++k) {
        const std::string& l = note[cell.line + 1 + k];
        if (cuts[k] > out.line.size() && l.size() > cuts[k]) out.line = l.substr(0, cuts[k]);
    }
    if (out.line.empty()) {
        const std::string& fence = note[cell.end - 1];
        out.line = fence.substr(0, std::min(fence.find_first_of("`~"), fence.size()));
    }
    if (!blank(out.line)) out.empty = str_trim_right(out.line);
    return out;
}

// The run of a fence's own characters in a line: where, and how many.
std::pair<size_t, size_t> fence_in(std::string_view line) {
    size_t at = std::min(line.find("```"), line.find("~~~"));
    if (at == std::string_view::npos) return {0, 0};
    size_t n = 0;
    while (at + n < line.size() && line[at + n] == line[at]) ++n;
    return {at, n};
}

}  // namespace

// ---------------------------------------------------------------- read

const LitFile* Literate::file(std::string_view name) const {
    const auto it = std::ranges::find(files, name, &LitFile::name);
    return it == files.end() ? nullptr : &*it;
}

Literate literate_read(std::string_view note) {
    Literate out;
    const Note read = note_read(note);
    out.code = NoteCode(note, read);
    for (const std::string& c : read.front.code)
        if (out.base.empty() && (c.starts_with('/') || c.starts_with("~/"))) out.base = c;
    const std::vector<NoteCodeBlock>& blocks = out.code.blocks();
    for (u32 k = 0; k < blocks.size(); ++k) {
        if (blocks[k].says.file.empty()) continue;
        const std::string name = tidied(blocks[k].says.file);
        const auto it = std::ranges::find(out.files, name, &LitFile::name);
        if (it != out.files.end()) it->blocks.push_back(k);
        else out.files.push_back({name, blocks[k].cell.line, {k}, {}});
    }
    for (LitFile& f : out.files) {
        f.code = out.code.put_together(f.blocks);
        const std::string& said = blocks[f.blocks[0]].says.file;
        if (f.name.empty() || said.ends_with('/') || f.name.ends_with("..") || f.name == "~") f.code.wrong.push_back({f.line, "\"" + said + "\" is no file's name"});
    }
    return out;
}

std::string literate_path(const std::string& name, const std::string& note_folder, const std::string& base, const std::string& home) {
    // (A note on another machine: "ssh://host/folder", whose home is not known here.)
    std::string host, folder = note_folder;
    if (const size_t scheme = folder.find("://"); scheme != std::string::npos) {
        const size_t slash = folder.find('/', scheme + 3);
        host = folder.substr(0, slash);
        folder = slash == std::string::npos ? "/" : folder.substr(slash);
    }
    const auto from = [&](const std::string& p, const std::string& in) -> std::string {
        if (p.starts_with('/')) return p;
        if (p == "~" || p.starts_with("~/")) return home.empty() || !host.empty() ? std::string() : home + p.substr(1);
        return in.empty() ? std::string() : in + "/" + p;
    };
    const std::string whole = from(name, base.empty() ? folder : from(base, folder));
    return whole.empty() ? std::string() : host + tidied(whole);
}

bool literate_inside(std::string_view path, std::string_view folder) {
    while (folder.size() > 1 && folder.ends_with('/')) folder.remove_suffix(1);
    return folder == "/" || (path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/');
}

// ---------------------------------------------------------------- compared

std::vector<std::string> lit_lines(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view l = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        if (l.ends_with('\r')) l.remove_suffix(1);
        out.emplace_back(l);
    }
    return out;
}

bool lit_same(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    return a.size() == b.size() && std::ranges::equal(a, b, [](const std::string& x, const std::string& y) { return x == y || (blank(x) && blank(y)); });
}

LitState literate_state(const std::vector<std::string>& note, const std::string* file, const std::string* kept) {
    if (!file) return LitState::kMissing;
    const std::vector<std::string> now = lit_lines(*file);
    if (lit_same(note, now)) return LitState::kSame;
    if (!kept) return LitState::kBoth;
    const std::vector<std::string> was = lit_lines(*kept);
    return lit_same(was, now) ? LitState::kNote : lit_same(was, note) ? LitState::kFile : LitState::kBoth;
}

std::vector<std::string> literate_merge(const std::string* kept, const std::vector<std::string>& note, const std::vector<std::string>& file, bool take_file, u32* conflicts) {
    *conflicts = 0;
    if (!kept) return *conflicts = 1, take_file ? file : note;
    GitMerge m = merge3(joined(lit_lines(*kept)), joined(note), joined(file));
    for (GitMerge::Chunk& c : m.chunks) {
        if (c.kind != GitMerge::Chunk::kConflict) continue;
        if (c.simple) {  // (their changes only touch: each)
            c.take = GitMerge::Chunk::kTakeEach;
            continue;
        }
        c.take = take_file ? GitMerge::Chunk::kTakeTheirs : GitMerge::Chunk::kTakeYours;
        ++*conflicts;
    }
    return lit_lines(m.result());
}

std::vector<LitEdit> lit_edits(const std::vector<std::string>& was, const std::vector<std::string>& now) {
    std::vector<LitEdit> out;
    for (const GitHunk& h : differences(was, now)) out.push_back({h.old_line, h.old_line + h.removed, {now.begin() + h.line, now.begin() + h.line + h.count}});
    return out;
}

std::string lit_edited(std::string_view text, const std::vector<LitEdit>& edits) {
    const size_t first = text.find('\n');
    const std::string_view end = first != std::string_view::npos && first && text[first - 1] == '\r' ? "\r\n" : "\n";
    std::string out;
    u32 line = 0;
    size_t at = 0;
    const auto upto = [&](u32 to, bool keep) {
        for (; line < to && at < text.size(); ++line) {
            const size_t nl = text.find('\n', at), next = nl == std::string_view::npos ? text.size() : nl + 1;
            if (keep) out += text.substr(at, next - at);
            at = next;
        }
    };
    for (const LitEdit& e : edits) {
        upto(e.from, true);
        if (!e.lines.empty() && !out.empty() && !out.ends_with('\n')) out += end;  // (after a last line with no end)
        for (const std::string& l : e.lines) out += l, out += end;
        upto(e.to, false);
    }
    upto(~0u, true);
    return out;
}

// ---------------------------------------------------------------- back

LitBack literate_back(std::string_view note, const std::string& name, const std::vector<std::string>& wanted) {
    LitBack out;
    const Literate lit = literate_read(note);
    const LitFile* const file = lit.file(name);
    if (!file) return out.why = "the note writes no such file", out;
    const NoteCodeOut& code = file->code;
    if (!code.wrong.empty()) return out.why = "line " + std::to_string(code.wrong[0].line + 1) + " of the note: " + code.wrong[0].what, out;
    const std::vector<NoteCodeBlock>& blocks = lit.code.blocks();
    Bringer b(code, wanted);
    b.first_line_ = blocks[file->blocks[0]].cell.line + 1;
    if (!b.go()) return out.why = b.why, out.line = b.line, out;

    // Each block's changes: those of its one part, or of several alike.
    std::map<u32, const Bringer::Ops*> of;
    for (const auto& [part, ops] : b.ops) {
        const auto [it, fresh] = of.try_emplace(code.parts[part].block, &ops);
        if (fresh || *it->second == ops) continue;
        const u32 at = blocks[it->first].cell.line;
        for (u32 k = 0; k < code.from.size(); ++k)
            if (code.from[k].part == part) {
                bool same = false;
                out.line = led(differences(code.lines, wanted), k, false, &same);
                break;
            }
        return out.why = "the block " + (blocks[it->first].says.name.empty() ? "at line " + std::to_string(at + 1) + " of the note" : blocks[it->first].says.name) + " is in it more than once, and was changed in two ways", out;
    }
    const std::vector<std::string> lines = lit_lines(note);
    for (const auto& [block, changed] : of) {
        const Bringer::Ops& ops = *changed;
        const NoteCell& cell = blocks[block].cell;
        const Front front = front_of(lines, note, cell);
        const auto add = [&](LitEdit& e, const std::string& l) { e.lines.push_back(l.empty() ? front.empty : front.line + l); };
        size_t most = 0;  // (the longest line that would end the block, now that it is there)
        const auto fence = fence_in(lines[cell.end - 1]);
        const auto look = [&](std::string_view l) {
            const size_t in = std::min(l.find_first_not_of(' '), l.size());
            const auto [at, n] = fence_in(l);
            if (n && at == in && l[at] == lines[cell.end - 1][fence.first] && blank(l.substr(at + n))) most = std::max(most, n);
        };
        for (const auto& [at, put] : ops.before) std::ranges::for_each(put, look);
        for (const auto& [at, made] : ops.made)
            if (made) look(*made);
        const auto [open_at, open_n] = fence_in(lines[cell.line]);
        const bool longer = most >= open_n;
        const auto fenced = [&](u32 line, std::pair<size_t, size_t> run) {
            std::string l = lines[line];
            l.replace(run.first, run.second, std::string(most + 1, l[run.first]));
            out.note.push_back({line, line + 1, {l}});
        };
        if (longer) fenced(cell.line, {open_at, open_n});
        for (u32 line = cell.line + 1; line < cell.end; ++line) {
            LitEdit e{line, line, {}};
            if (const auto put = ops.before.find(line); put != ops.before.end())
                for (const std::string& l : put->second) add(e, l);
            if (const auto made = ops.made.find(line); made != ops.made.end()) {
                e.to = line + 1;
                if (made->second) add(e, *made->second);
            }
            if (e.lines.empty() && e.from == e.to) continue;
            if (!out.note.empty() && out.note.back().to == e.from) {
                out.note.back().to = e.to;
                out.note.back().lines.insert(out.note.back().lines.end(), e.lines.begin(), e.lines.end());
            } else {
                out.note.push_back(std::move(e));
            }
        }
        if (longer) {
            // (The closing fence's own line may have had lines put in before it.)
            std::string l = lines[cell.end - 1];
            l.replace(fence.first, fence.second, std::string(most + 1, l[fence.first]));
            if (out.note.back().to == cell.end - 1) out.note.back().to = cell.end, out.note.back().lines.push_back(l);
            else out.note.push_back({cell.end - 1, cell.end, {l}});
        }
    }
    std::ranges::sort(out.note, {}, &LitEdit::from);

    // Written out again: what was wanted, or that with the same change where the block is again.
    const Literate then = literate_read(lit_edited(note, out.note));
    const LitFile* const made = then.file(name);
    if (made && made->code.wrong.empty()) {
        out.file = made->code.lines;
        if (lit_same(out.file, wanted)) return out;
        std::set<u32> touched;
        for (const auto& [block, ops] : of)
            if (std::ranges::count(code.parts, block, &NoteCodeOut::Part::block) > 1) touched.insert(block);
        bool only = !touched.empty() && then.code.blocks().size() == blocks.size();
        for (const GitHunk& h : differences(wanted, out.file)) {
            for (u32 k = 0; k < h.count && only; ++k)
                for (u32 p = made->code.from[h.line + k].part; (only = p != kNone) && !touched.contains(made->code.parts[p].block);) p = made->code.parts[p].parent;
            if (!only) {
                out.line = h.line;
                break;
            }
        }
        if (only) return out;
        for (const GitHunk& h : differences(wanted, out.file)) {
            out.line = h.old_line;
            break;
        }
    }
    out.note.clear(), out.file.clear();
    out.why = "the note's blocks cannot say it exactly";
    return out;
}

// ---------------------------------------------------------------- places

std::optional<LitPlace> literate_place(std::string_view note, const LitFile& file, const std::vector<std::string>& now, u32 line) {
    if (file.code.lines.empty()) return std::nullopt;
    bool same = false;
    const u32 at = std::min(led(differences(file.code.lines, now), line, true, &same), static_cast<u32>(file.code.lines.size() - 1));
    const NoteCodeOut::From& f = file.code.from[at];
    LitPlace out{f.line, 0};
    for (const NoteCell& c : note_read(note).cells) {
        if (f.line <= c.line || f.line >= c.end) continue;
        const std::vector<u32> cuts = note_cell_cuts(note, c);
        const u32 k = f.line - c.line - 1;
        out.shift = (k < cuts.size() ? static_cast<i32>(cuts[k]) : 0) - static_cast<i32>(file.code.parts[f.part].lead.size());
    }
    return out;
}

std::optional<u32> literate_line(const LitFile& file, const std::vector<std::string>& now, u32 note_line) {
    // (The line itself; else what it includes; else the first of its block's after it, as from a fence.)
    std::optional<u32> at;
    for (u32 k = 0; k < file.code.lines.size() && !at; ++k)
        if (file.code.from[k].line == note_line) at = k;
    for (u32 k = 0; k < file.code.lines.size() && !at; ++k)
        for (u32 p = file.code.from[k].part; p != kNone && !at; p = file.code.parts[p].parent)
            if (file.code.parts[p].parent != kNone && file.code.parts[p].at == note_line) at = k;
    u32 nearest = ~0u;
    for (u32 k = 0; k < file.code.lines.size() && !at; ++k)
        if (file.code.from[k].line > note_line) nearest = std::min(nearest, file.code.from[k].line);
    for (u32 k = 0; k < file.code.lines.size() && !at; ++k)
        if (file.code.from[k].line == nearest) at = k;
    if (!at) return std::nullopt;
    bool same = false;
    return led(differences(file.code.lines, now), *at, false, &same);
}

// ---------------------------------------------------------------- kept

const std::string& LitKept::agreed(const std::vector<std::string>& note_lines) const { return !before.empty() && lit_same(lit_lines(before), note_lines) ? before : text; }

std::optional<LitKept> literate_kept(StateDb& db, const std::string& file) {
    std::optional<LitKept> out;
    db.query("SELECT note, text, before FROM literate WHERE file = ?", {file}, [&](const StateRow& r) {
        out = LitKept{r[0].text(), r[1].text(), r[2].text()};
        return false;
    });
    return out;
}

std::string literate_note(StateDb& db, const std::string& file) {
    std::string out;
    db.query("SELECT note FROM literate WHERE file = ?", {file}, [&](const StateRow& r) {
        out = r[0].text();
        return false;
    });
    return out;
}

void literate_keep(StateDb& db, const std::string& file, const LitKept& kept) {
    db.exec("INSERT OR REPLACE INTO literate(file, note, text, before, at) VALUES (?, ?, ?, ?, CAST(strftime('%s', 'now') AS INTEGER))", {file, kept.note, StateValue::blob(kept.text), StateValue::blob(kept.before)});
}

std::vector<std::string> note_ran(StateDb& db, const std::string& note) {
    std::vector<std::string> out;
    db.query("SELECT run FROM note_ran WHERE note = ?", {note}, [&](const StateRow& r) {
        out.push_back(r[0].text());
        return true;
    });
    return out;
}

void note_ran_keep(StateDb& db, const std::string& note, const std::string& run) {
    db.exec("INSERT OR REPLACE INTO note_ran(note, run, at) VALUES (?, ?, CAST(strftime('%s', 'now') AS INTEGER))", {note, run});
}

void literate_moved(StateDb& db, const std::string& from, const std::string& to) {
    for (const auto& [table, what] : {std::pair<std::string, std::string>{"literate", "file"}, {"literate", "note"}, {"note_ran", "note"}})
        db.exec("UPDATE OR REPLACE " + table + " SET " + what + " = ? || substr(" + what + ", length(?) + 1) WHERE (" + what + " = ? OR substr(" + what + ", 1, length(?) + 1) = ? || '/')", {to, from, from, from, from});
}

}  // namespace blit
