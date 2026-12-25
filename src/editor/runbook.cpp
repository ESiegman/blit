#include "runbook.hpp"

#include <algorithm>

#include "frontput.hpp"
#include "noteoutput.hpp"
#include "notemd.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kNo = std::string_view::npos;
constexpr std::string_view kWords[] = {"begun", "done", "failed", "skipped"};
constexpr size_t kMostSaid = 300;  // (bytes of what a program said kept in a record)

// "2026-12-24 18:32" at the start of s.
bool moment(std::string_view s) {
    if (s.size() < 16 || !note_date(s.substr(0, 10)) || s[10] != ' ' || s[13] != ':') return false;
    return std::ranges::all_of(std::string{s[11], s[12], s[14], s[15]}, [](char c) { return c >= '0' && c <= '9'; });
}

// A line that is a record ("- done 2026-12-24 18:32 (3 s) by Eren: ok").
bool record_read(std::string_view line, RunbookRecord* out) {
    line = str_trim(line, " \t\r\n>");
    if (!line.starts_with("- ")) return false;
    line.remove_prefix(2);
    for (size_t k = 0; k < std::size(kWords); ++k) {
        if (!line.starts_with(kWords[k]) || !line.substr(kWords[k].size()).starts_with(' ')) continue;
        std::string_view s = line.substr(kWords[k].size() + 1);
        if (!moment(s)) return false;
        *out = {};
        out->kind = static_cast<RunbookRecord::Kind>(k);
        out->when = s.substr(0, 16);
        s.remove_prefix(16);
        if (s.starts_with(" (")) {
            const size_t close = s.find(')');
            if (close == kNo) return false;
            out->took = s.substr(2, close - 2);
            s.remove_prefix(close + 1);
        }
        if (s.starts_with(" by ")) {
            const size_t colon = std::min(s.find(':'), s.size());
            out->who = s.substr(4, colon - 4);
            s.remove_prefix(colon);
        }
        if (s.starts_with(':')) out->said = str_trim(s.substr(1));
        else if (!s.empty()) return false;
        return true;
    }
    return false;
}

std::string in_a_line(std::string_view s) {
    std::string out(str_trim(s));
    for (char& c : out)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return out;
}

std::string record_text(const RunbookRecord& r) {
    std::string who = in_a_line(r.who);
    std::erase(who, ':');
    std::string out = "- " + std::string(kWords[r.kind]) + " " + r.when;
    if (!r.took.empty()) out += " (" + r.took + ")";
    if (!who.empty()) out += " by " + who;
    if (const std::string said = in_a_line(r.said); !said.empty()) out += ": " + said;
    return out;
}

// Where each line starts, and the text's end.
std::vector<size_t> starts_of(std::string_view text) {
    std::vector<size_t> out{0};
    for (size_t nl = text.find('\n'); nl != kNo; nl = text.find('\n', nl + 1)) out.push_back(nl + 1);
    out.push_back(text.size());
    return out;
}

std::string front_said(std::string_view front, std::string_view key) {
    for (const std::string_view l : str_split(front, '\n')) {
        const size_t colon = l.find(':');
        if (colon == kNo || str_lower(str_trim_right(l.substr(0, colon))) != key) continue;
        std::string_view v = str_trim(l.substr(colon + 1));
        if (v.size() >= 2 && (v[0] == '"' || v[0] == '\'') && v.back() == v[0]) v = v.substr(1, v.size() - 2);
        return std::string(v);
    }
    return {};
}

std::string_view stem(std::string_view file) {
    file = path_base(file);
    const size_t dot = file.rfind('.');
    return dot == kNo || dot == 0 ? file : file.substr(0, dot);
}

}  // namespace

size_t Runbook::next() const {
    const auto it = std::ranges::find_if(steps, [](const RunbookStep& s) { return !s.group && !s.ticked; });
    return it == steps.end() ? kNone : static_cast<size_t>(it - steps.begin());
}

Runbook runbook_read(std::string_view text) {
    Runbook out;
    size_t body = 0;
    if (const std::string_view front = front_lines(text, &body); body) {
        out.of = front_said(front, "runbook");
        out.started = out.of.empty() ? std::string() : front_said(front, "started");
        out.finished = out.started.empty() ? std::string() : front_said(front, "finished");
    }
    const Note note = note_read(text);
    if (note.tasks.empty()) return out;
    const std::vector<NoteLine> lines = note_lines(text, nullptr);
    const std::vector<size_t> starts = starts_of(text);
    const u32 count = static_cast<u32>(lines.size());
    std::vector<u32> cuts;  // (where a step's part of the text ends)
    for (const NoteTask& t : note.tasks) cuts.push_back(t.line);
    for (const NoteHeading& h : note.headings) cuts.push_back(h.line);
    std::ranges::sort(cuts);
    for (size_t k = 0; k < note.tasks.size(); ++k) {
        const NoteTask& t = note.tasks[k];
        if (t.line >= count) continue;
        RunbookStep s;
        s.text = t.text, s.line = t.line, s.indent = t.indent, s.mark = t.mark, s.ticked = t.done;
        const auto cut = std::ranges::upper_bound(cuts, t.line);
        s.end = cut == cuts.end() ? count : *cut;
        const NoteLine& at = lines[t.line];
        s.own = t.line + 1;
        for (u32 l = t.line + 1; l < s.end; ++l) {
            const NoteLine& in = lines[l];
            if (in.kind == NoteLine::kBlank) continue;
            if (in.quote != at.quote || in.depth < at.depth || (in.item && in.depth <= at.depth)) break;
            s.own = l + 1;
            RunbookRecord r;
            if (in.item && record_read(text.substr(starts[l], starts[l + 1] - starts[l]), &r)) r.line = l, s.records.push_back(std::move(r));
        }
        s.group = k + 1 < note.tasks.size() && note.tasks[k + 1].indent > t.indent && s.end == note.tasks[k + 1].line;
        out.steps.push_back(std::move(s));
    }
    for (const NoteRunCell& c : note_run_cells(text))
        for (RunbookStep& s : out.steps)
            if (!c.apart && c.cell.line >= s.line && c.cell.line < s.end) s.cells.emplace_back(c.cell.line, c.cell.end), s.group = false;  // (what it runs itself comes before those under it; a block that is a part of a file or of another is not run)
    for (RunbookStep& s : out.steps) {
        if (s.group) continue;
        s.number = ++out.count;
        if (!s.ticked) continue;
        ++out.done;
        if (!s.records.empty() && s.records.back().kind == RunbookRecord::kSkipped) ++out.skipped;
    }
    return out;
}

std::string runbook_begin(std::string_view text, std::string_view of, std::string_view when, std::string_view who) {
    std::string out(text);
    const std::vector<NoteRunCell> cells = note_run_cells(out);
    for (size_t k = cells.size(); k-- > 0;) {  // (from the end: the places before stay)
        NoteEdit e;
        if (note_said_put(text, cells[k], {}, {}, {}, &e)) out.replace(e.from, e.to - e.from, e.text);
    }
    const Runbook was = runbook_read(out);
    const std::vector<size_t> starts = starts_of(out);
    for (size_t k = was.steps.size(); k-- > 0;) {
        const RunbookStep& s = was.steps[k];
        for (size_t r = s.records.size(); r-- > 0;) out.erase(starts[s.records[r].line], starts[s.records[r].line + 1] - starts[s.records[r].line]);
        if (s.ticked) out[s.mark] = ' ';
    }
    // (Its other names stay the runbook's own: links by them go there.)
    for (const char* key : {"aliases", "finished"}) out = front_put(out, key, "");
    out = front_put(out, "runbook", "runbook: " + front_value(of) + "\n");
    out = front_put(out, "started", "started: " + std::string(when) + "\n");
    return front_put(out, "by", who.empty() ? std::string() : "by: " + front_value(who) + "\n");
}

std::string runbook_put(std::string_view text, size_t step, const RunbookRecord& r) {
    std::string out(text);
    const Runbook book = runbook_read(text);
    if (step >= book.steps.size()) return out;
    const RunbookStep& s = book.steps[step];
    const std::vector<size_t> starts = starts_of(text);
    // What is in front of the item's own lines: the quote's marks, and blanks up to its text.
    const std::string_view line = text.substr(starts[s.line], starts[s.line + 1] - starts[s.line]);
    std::string lead(line.substr(0, s.mark - 1 - starts[s.line]));
    for (char& c : lead)
        if (c != '>' && c != '\t') c = ' ';
    std::string put = lead + record_text(r);
    if (s.begun()) {
        const u32 l = s.records.back().line;
        const size_t end = starts[l + 1] - (text.substr(starts[l], starts[l + 1] - starts[l]).ends_with('\n') ? 1 : 0);
        out.replace(starts[l], end - starts[l], put);
    } else if (starts[s.own] > 0 && text[starts[s.own] - 1] != '\n') {  // (the text ends in the item)
        out.insert(starts[s.own], "\n" + put);
    } else {
        out.insert(starts[s.own], put + "\n");
    }
    const bool over = r.kind == RunbookRecord::kDone || r.kind == RunbookRecord::kSkipped;
    out[s.mark] = over ? 'x' : ' ';
    // The groups it is in: done once all in them is. (Those are above it: their places are as they were.)
    u32 indent = s.indent;
    for (size_t k = step; k-- > 0 && indent > 0;) {
        const RunbookStep& up = book.steps[k];
        if (up.indent >= indent) continue;
        indent = up.indent;
        if (!up.group) continue;
        bool all = over;
        for (size_t n = k + 1; n < book.steps.size() && book.steps[n].indent > up.indent; ++n) all = all && (n == step || book.steps[n].group || book.steps[n].ticked);
        out[up.mark] = all ? 'x' : ' ';
    }
    if (!book.run()) return out;
    const bool finished = runbook_read(out).next() == Runbook::kNone;
    if (finished == !book.finished.empty()) return out;
    return front_put(out, "finished", finished ? "finished: " + r.when + "\n" : std::string());
}

std::string runbook_file(std::string_view runbook, std::string_view when) {
    std::string at(when);
    std::ranges::replace(at, ':', '.');
    return std::string(stem(runbook)) + " run " + at + ".md";
}

bool runbook_file_of(std::string_view name, std::string_view runbook) {
    const std::string start = std::string(stem(runbook)) + " run ";
    if (!name.starts_with(start) || !name.ends_with(".md")) return false;
    std::string at(name.substr(start.size(), 16));
    if (at.size() == 16 && at[13] == '.') at[13] = ':';
    return moment(at);
}

std::string runbook_said(std::string_view output) {
    std::string last, status;
    for (const std::string_view l : str_split(output, '\n'))
        if (const std::string_view t = str_trim(l); t.starts_with("exit status ") && !last.empty()) status = " (" + std::string(t) + ")";  // (a shell's: what was said before it says why)
        else if (!t.empty()) last = t, status.clear();
    if (last.empty()) return {};
    if (last.size() > kMostSaid) {
        size_t cut = kMostSaid;
        while (cut > 0 && is_cont(static_cast<u8>(last[cut]))) --cut;
        last = last.substr(0, cut) + "\xE2\x80\xA6";
    }
    std::ranges::replace(last, '`', '\'');
    return "`" + in_a_line(last) + "`" + status;
}

}  // namespace blit
