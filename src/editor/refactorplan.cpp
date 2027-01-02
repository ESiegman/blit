// A change to many files, looked over before it is made: see refactorplan.hpp.
#include "refactorplan.hpp"

#include <algorithm>
#include <map>

#include "editorder.hpp"
#include "lsp.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kAround = 2;          // lines shown on each side of a change
constexpr u32 kOfDeleted = 20;  // the lines shown of a file deleted, at most
constexpr size_t kLongest = 2000;   // a line longer than this is shown cut

std::vector<u64> starts_of(std::string_view text) {
    std::vector<u64> out = {0};
    for (size_t nl = text.find('\n'); nl != std::string_view::npos; nl = text.find('\n', nl + 1)) out.push_back(nl + 1);
    return out;
}

u32 line_at(const std::vector<u64>& starts, u64 off) {
    return static_cast<u32>(std::ranges::upper_bound(starts, off) - starts.begin()) - 1;
}

// A stretch of whole lines cut into them (each without its line end; the
// last one's end, if it has one, starts no line after it).
std::vector<std::string> cut_lines(std::string_view text) { return str_owned(str_lines(text, true)); }

// The lines an edit touches: from the first, and how many (0: whole lines
// put in between two).
struct Touched {
    u32 line = 0, count = 0;
};
Touched touched(const std::vector<u64>& starts, const PlanEdit& e) {
    const u32 a = line_at(starts, e.start), b = line_at(starts, e.end);
    const bool whole = e.start == starts[a] && e.end == starts[b] && (e.text.empty() || e.text.back() == '\n');
    return {a, whole ? b - a : b - a + 1};
}

// A text's edits as changes, those on the same lines together; one that
// leaves its lines as they were is none.
std::vector<PlanChange> changes_of(std::string_view text, const std::vector<PlanEdit>& edits) {
    std::vector<PlanChange> out;
    const std::vector<u64> starts = starts_of(text);
    auto start_of = [&](u32 line) { return line < starts.size() ? starts[line] : static_cast<u64>(text.size()); };
    for (size_t i = 0; i < edits.size();) {
        Touched t = touched(starts, edits[i]);
        size_t j = i + 1;
        for (; j < edits.size(); ++j) {
            const Touched n = touched(starts, edits[j]);
            const bool same = n.line < t.line + t.count || (t.count == 0 && n.count == 0 && n.line == t.line);
            if (!same) break;
            t.count = std::max(t.count, n.line + n.count - t.line);
        }
        PlanChange c;
        const u64 from = start_of(t.line), to = start_of(t.line + t.count);
        std::vector<PlanEdit> own(edits.begin() + static_cast<std::ptrdiff_t>(i), edits.begin() + static_cast<std::ptrdiff_t>(j));
        for (PlanEdit& e : own) c.edits.push_back(e.from), e.start -= from, e.end -= from;
        const std::string_view was = text.substr(from, to - from);
        const std::string now = plan_made(was, own);
        i = j;
        if (was == now) continue;
        c.was = cut_lines(was), c.now = cut_lines(now);
        c.line = t.line;
        // (Its first and last lines that stay as they are: not part of it.)
        size_t head = 0, tail = 0;
        const size_t most = std::min(c.was.size(), c.now.size());
        while (head < most && c.was[head] == c.now[head]) ++head;
        while (tail < most - head && c.was[c.was.size() - 1 - tail] == c.now[c.now.size() - 1 - tail]) ++tail;
        if (head + tail < std::max(c.was.size(), c.now.size())) {  // (else only a line end at the end of the file differs)
            for (std::vector<std::string>* v : {&c.was, &c.now}) {
                v->erase(v->end() - static_cast<std::ptrdiff_t>(tail), v->end());
                v->erase(v->begin(), v->begin() + static_cast<std::ptrdiff_t>(head));
            }
            c.line += static_cast<u32>(head);
        }
        out.push_back(std::move(c));
    }
    return out;
}

// A path in a folder (or that folder) moved: where it was. "" when it is not.
std::string moved_from(const std::string& path, const std::string& from, const std::string& to) {
    if (path == to) return from;
    return path.starts_with(to + "/") ? from + path.substr(to.size()) : std::string();
}

size_t columns(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

std::string number(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

std::vector<PlanEdit> plan_edits(std::string_view text, const std::vector<LspTextEdit>& edits, bool utf16) {
    const std::vector<u64> starts = starts_of(text);
    auto at = [&](u32 line, u32 col) {  // (each line found by its number, not by counting to it again for each edit)
        if (line >= starts.size()) return static_cast<u64>(text.size());
        const u64 end = line + 1 < starts.size() ? starts[line + 1] - 1 : text.size();
        return starts[line] + Lsp::offset_in(text.substr(starts[line], end - starts[line]), 0, col, utf16);
    };
    std::vector<PlanEdit> out;
    for (size_t i = 0; i < edits.size(); ++i) {
        const LspTextEdit& t = edits[i];
        const u64 a = at(t.l0, t.c0), b = at(t.l1, t.c1);
        if (b >= a) out.push_back({a, b, t.text, i});
    }
    edits_in_order(&out);
    return out;
}

std::string plan_made(std::string_view text, const std::vector<PlanEdit>& edits) {
    std::string out;
    u64 from = 0;
    for (const PlanEdit& e : edits) {
        out += text.substr(from, e.start - from);
        out += e.text;
        from = e.end;
    }
    out += text.substr(from);
    return out;
}

std::vector<LspTextEdit> plan_places(std::string_view text, const std::vector<PlanEdit>& edits) {
    const std::vector<u64> starts = starts_of(text);
    std::vector<LspTextEdit> out;
    for (const PlanEdit& e : edits) {
        const u32 a = line_at(starts, e.start), b = line_at(starts, e.end);
        out.push_back({a, static_cast<u32>(e.start - starts[a]), b, static_cast<u32>(e.end - starts[b]), e.text});
    }
    return out;
}

RefactorPlan refactor_plan(const LspWorkspaceEdit& e, const std::string& title, const PlanReader& read) {
    RefactorPlan plan;
    plan.title = title;
    std::vector<std::pair<std::string, std::string>> moves;  // (made so far, in order)
    std::map<std::string, size_t> made;                      // (a file made: which of the plan's)
    size_t op = 0;
    for (size_t k = 0; k <= e.files.size(); ++k) {
        for (; op < e.ops.size() && e.ops[op].at <= k; ++op) {
            const LspFileOp& o = e.ops[op];
            PlanFile f;
            f.kind = o.kind == LspFileOp::kCreate ? PlanFile::kMake : o.kind == LspFileOp::kRename ? PlanFile::kMove : PlanFile::kDelete;
            f.path = o.path, f.to = o.to, f.from = op;
            if (f.kind == PlanFile::kMove) moves.emplace_back(o.path, o.to);
            if (f.kind == PlanFile::kMake) made[o.path] = plan.files.size();
            if (std::string why; f.kind == PlanFile::kDelete && (!read(o.path, &f.before, &why) || f.before.find('\0') != std::string::npos)) f.before = {};
            plan.files.push_back(std::move(f));
        }
        if (k == e.files.size()) break;
        const LspFileEdit& x = e.files[k];
        if (const auto it = made.find(x.path); it != made.end()) {  // (a file made: its text)
            PlanFile& f = plan.files[it->second];
            f.text_from = k;
            f.changes = changes_of({}, plan_edits({}, x.edits, e.utf16));
            continue;
        }
        PlanFile f;
        f.path = x.path, f.from = k;
        std::string now = x.path;
        for (auto m = moves.rbegin(); m != moves.rend(); ++m)
            if (std::string was = moved_from(now, m->first, m->second); !was.empty()) now = std::move(was);
        if (!read(now, &f.before, &f.cannot)) {
            f.before.clear();
            if (f.cannot.empty()) f.cannot = "cannot be read";
        }
        f.at = std::move(now);
        if (f.cannot.empty()) f.changes = changes_of(f.before, plan_edits(f.before, x.edits, e.utf16));
        if (!f.changes.empty() || !f.cannot.empty()) plan.files.push_back(std::move(f));
    }
    return plan;
}

LspWorkspaceEdit refactor_ticked(const LspWorkspaceEdit& e, const RefactorPlan& plan) {
    LspWorkspaceEdit out;
    out.utf16 = e.utf16;
    out.unsupported = e.unsupported;
    std::vector<const PlanFile*> op_of(e.ops.size()), file_of(e.files.size());
    for (const PlanFile& f : plan.files) {
        if (f.kind == PlanFile::kText) file_of[f.from] = &f;
        else op_of[f.from] = &f;
        if (f.text_from < file_of.size()) file_of[f.text_from] = &f;
    }
    std::vector<std::pair<std::string, std::string>> stays;  // (moves not made)
    size_t op = 0;
    for (size_t k = 0; k <= e.files.size(); ++k) {
        for (; op < e.ops.size() && e.ops[op].at <= k; ++op) {
            LspFileOp o = e.ops[op];
            if (op_of[op] && !op_of[op]->on) {
                if (o.kind == LspFileOp::kRename) stays.emplace_back(o.path, o.to);
                continue;
            }
            o.at = out.files.size();
            out.ops.push_back(std::move(o));
        }
        if (k == e.files.size() || !file_of[k]) continue;
        const PlanFile& f = *file_of[k];
        if (f.kind == PlanFile::kMake && !f.on) continue;
        LspFileEdit x{e.files[k].path, {}};
        for (auto m = stays.rbegin(); m != stays.rend(); ++m)
            if (std::string was = moved_from(x.path, m->first, m->second); !was.empty()) x.path = std::move(was);
        std::vector<size_t> keep;
        for (const PlanChange& c : f.changes)
            if (c.on) keep.insert(keep.end(), c.edits.begin(), c.edits.end());
        std::ranges::sort(keep);  // (as the server gave them)
        for (const size_t i : keep) x.edits.push_back(e.files[k].edits[i]);
        if (!x.edits.empty()) out.files.push_back(std::move(x));
    }
    return out;
}

int plan_file_state(const PlanFile& f) {
    if (f.kind != PlanFile::kText) return f.on ? 1 : 0;
    const size_t on = static_cast<size_t>(std::ranges::count(f.changes, true, &PlanChange::on));
    return on == 0 ? 0 : on == f.changes.size() ? 1 : 2;
}

PlanCount refactor_count(const RefactorPlan& plan) {
    PlanCount n;
    n.of_files = plan.files.size();
    for (const PlanFile& f : plan.files) {
        const bool text = f.kind == PlanFile::kText;
        n.of_changes += text ? f.changes.size() : 1;
        n.changes += text ? static_cast<size_t>(std::ranges::count(f.changes, true, &PlanChange::on)) : f.on ? 1 : 0;
        if (plan_file_state(f) != 0) ++n.files;
    }
    return n;
}

void refactor_toggle(RefactorPlan& plan, i32 file, i32 change) {
    auto set = [](PlanFile& f, bool on) {
        f.on = on;
        for (PlanChange& c : f.changes) c.on = on;
    };
    if (file < 0) {
        const bool all = std::ranges::all_of(plan.files, [](const PlanFile& f) { return !f.cannot.empty() || plan_file_state(f) == 1; });
        for (PlanFile& f : plan.files) set(f, !all);
        return;
    }
    if (static_cast<size_t>(file) >= plan.files.size()) return;
    PlanFile& f = plan.files[static_cast<size_t>(file)];
    if (change < 0 || f.kind != PlanFile::kText) return set(f, plan_file_state(f) != 1);
    if (static_cast<size_t>(change) < f.changes.size()) f.changes[static_cast<size_t>(change)].on ^= true;
}

RefactorText refactor_lay(const RefactorPlan& plan, const std::string& keys, const std::function<std::string(const std::string&)>& shown) {
    RefactorText t;
    auto style = [&](u8 st) {
        const u32 at = static_cast<u32>(t.text.size());
        if (!t.off.empty() && t.off.back() == at) t.style.back() = st;
        else if (t.style.empty() || t.style.back() != st) t.off.push_back(at), t.style.push_back(st);
    };
    auto line = [&](const RefactorRow& row, u8 st, std::string_view head, std::string_view rest = {}) {
        style(st);
        t.text += head;
        if (!rest.empty() && rest.back() == '\r') rest.remove_suffix(1);
        size_t cut = std::min(rest.size(), kLongest);
        while (cut < rest.size() && cut > 0 && (static_cast<unsigned char>(rest[cut]) & 0xC0) == 0x80) --cut;  // (not inside a character)
        t.text += rest.substr(0, cut);
        if (cut < rest.size()) t.text += "\xE2\x80\xA6";
        t.text += '\n';
        t.rows.push_back(row);
    };
    auto box = [](int state) { return state == 1 ? "[x] " : state == 0 ? "[ ] " : "[-] "; };
    const PlanCount n = refactor_count(plan);
    const std::string of_c = n.changes == n.of_changes ? "" : std::to_string(n.changes) + " of ", of_f = n.files == n.of_files ? "" : std::to_string(n.files) + " of ";
    line({}, 3, plan.title + "  \xC2\xB7 " + of_c + number(n.of_changes, "change", "changes") + " in " + of_f + number(n.of_files, "file", "files"));
    line({}, 4, keys);
    if (plan.files.size() > 1) {
        constexpr size_t kWidest = 80;  // (a longer name has its count right after it)
        std::vector<std::string> names;
        size_t wide = 0, most = 0;
        for (const PlanFile& f : plan.files) {
            names.push_back(shown(f.path) + (f.kind == PlanFile::kMove ? " \xE2\x86\x92 " + shown(f.to) : ""));
            if (const size_t w = columns(names.back()); w <= kWidest) wide = std::max(wide, w);
            if (f.kind == PlanFile::kText) most = std::max(most, std::to_string(f.changes.size()).size());
        }
        line({}, 4, "");
        for (size_t fi = 0; fi < plan.files.size(); ++fi) {
            const PlanFile& f = plan.files[fi];
            RefactorRow row;
            row.file = static_cast<i32>(fi), row.listed = true;
            const int state = plan_file_state(f);
            std::string text = std::string(f.cannot.empty() ? box(state) : "    ") + names[fi];
            text += std::string(wide - std::min(wide, columns(names[fi])) + 2, ' ');
            if (!f.cannot.empty()) {
                text += "left out: " + f.cannot;
            } else if (f.kind == PlanFile::kText) {
                text += std::string(most - std::to_string(f.changes.size()).size(), ' ') + number(f.changes.size(), "change", "changes");
                if (state == 2) text += ", " + std::to_string(std::ranges::count(f.changes, true, &PlanChange::on)) + " ticked";
            } else {
                text += f.kind == PlanFile::kMake ? "new file" : f.kind == PlanFile::kMove ? "renamed" : "deleted";
            }
            if (f.cannot.empty()) row.box = 0;
            line(row, f.cannot.empty() && state ? 0 : 4, text);
        }
    }
    for (size_t fi = 0; fi < plan.files.size(); ++fi) {
        const PlanFile& f = plan.files[fi];
        line({}, 4, "");
        RefactorRow row;
        row.file = static_cast<i32>(fi);
        const int state = plan_file_state(f);
        if (!f.cannot.empty()) {
            line(row, 4, "    " + shown(f.path) + "  (left out: " + f.cannot + ")");
            continue;
        }
        row.box = 0;
        std::string head = box(state) + shown(f.path);
        if (f.kind == PlanFile::kText) head += "  (" + number(f.changes.size(), "change", "changes") + ")";
        else if (f.kind == PlanFile::kMove) head += " \xE2\x86\x92 " + shown(f.to) + "  (renamed)";
        else head += f.kind == PlanFile::kMake ? "  (new file)" : "  (deleted)";
        line(row, state ? 3 : 4, head);
        const std::vector<u64> starts = starts_of(f.before);
        // (A last line end starts no line of its own.)
        const u32 lines = static_cast<u32>(starts.size()) - (f.before.empty() || f.before.back() == '\n' ? 1 : 0);
        const size_t width = std::to_string(lines + 1).size();
        const std::string pad(width, ' ');
        auto text_of = [&](u32 l) {
            const u64 end = l + 1 < starts.size() ? starts[l + 1] - 1 : f.before.size();
            return std::string_view(f.before).substr(starts[l], end - starts[l]);
        };
        auto num = [&](u32 l) {
            const std::string s = std::to_string(l + 1);
            return std::string(width - std::min(width, s.size()), ' ') + s;
        };
        u32 next = 0;  // (the first line not shown yet)
        bool any = false;
        auto around = [&](u32 from, u32 to) {
            for (u32 l = std::max(from, next); l < to && l < lines; ++l) {
                RefactorRow r;
                r.file = static_cast<i32>(fi), r.line = l;
                line(r, 0, "      " + num(l) + "   ", text_of(l));
                next = l + 1;
            }
        };
        for (size_t ci = 0; ci < f.changes.size(); ++ci) {
            const PlanChange& c = f.changes[ci];
            const u32 took = static_cast<u32>(c.was.size());
            const u32 from = c.line > kAround ? c.line - kAround : 0;
            if (any) around(next, std::min(next + kAround, c.line));  // (what follows the change before)
            if (any && from > next) line({}, 4, "      " + pad + "   \xE2\x8B\xAF");  // ⋯
            around(from, c.line);
            RefactorRow r;
            r.file = static_cast<i32>(fi), r.change = static_cast<i32>(ci);
            bool first = true;
            auto side = [&](u32 l, const std::string& nr, char sign, const std::string& s) {
                r.line = l;
                r.box = first ? 2 : ~0u;
                line(r, c.on ? (sign == '+' ? 1 : 2) : 4, (first ? "  " + std::string(box(c.on)) : std::string(6, ' ')) + nr + " " + sign + " ", s);
                first = false;
            };
            for (u32 i = 0; i < took; ++i) side(c.line + i, num(c.line + i), '-', c.was[i]);
            for (const std::string& s : c.now) side(c.line, pad, '+', s);
            next = std::max(next, c.line + took);
            any = true;
        }
        if (any && f.kind == PlanFile::kText) around(next, next + kAround);
        // (What goes with a file deleted: its start.)
        for (u32 l = 0; f.kind == PlanFile::kDelete && l < std::min(lines, kOfDeleted + 1); ++l) {
            RefactorRow r;
            r.file = static_cast<i32>(fi), r.line = l;
            if (l < kOfDeleted) line(r, f.on ? 2 : 4, "      " + num(l) + " - ", text_of(l));
            else line({}, 4, "      " + pad + "   \xE2\x8B\xAF " + number(lines - l, "more line", "more lines"));
        }
    }
    if (!t.text.empty()) t.text.pop_back();
    return t;
}

i64 refactor_file_row(const std::vector<RefactorRow>& rows, size_t at, bool next) {
    if (at >= rows.size()) return -1;
    if (next) {
        const i32 own = rows[at].listed ? rows[at].file : -1;
        for (size_t r = at + 1; r < rows.size(); ++r)
            if (rows[r].heading() && (own < 0 || rows[r].file == own)) return static_cast<i64>(r);
        return -1;
    }
    if (rows[at].listed) return -1;
    for (size_t r = at; r-- > 0;)
        if (rows[r].heading()) return static_cast<i64>(r);
    const auto list = std::ranges::find(rows, true, &RefactorRow::listed);
    return list != rows.end() && static_cast<size_t>(list - rows.begin()) < at ? list - rows.begin() : -1;
}

}  // namespace blit
