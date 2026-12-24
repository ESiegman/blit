#include "notefiles.hpp"

#include <algorithm>
#include <ctime>

#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

std::string_view no_md(std::string_view path) { return note_file(path) ? path.substr(0, path.size() - 3) : path; }

}  // namespace

std::string note_new_file(std::string_view typed, std::string* why) {
    why->clear();
    std::string_view rest = no_md(trimmed(typed));
    while (rest.starts_with('/')) rest.remove_prefix(1);
    std::string out;
    while (!rest.empty()) {
        const size_t slash = rest.find('/');
        const std::string_view part = trimmed(rest.substr(0, slash));
        rest = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash + 1);
        if (part.empty()) continue;
        if (part.starts_with('.')) return *why = "A note's name, and its folders', cannot start with a dot: those are left out of the notes", std::string();
        if (std::ranges::any_of(part, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; })) return *why = "A note's name is one line of text", std::string();
        // (Characters a link to it could not have in it.)
        if (part.find_first_of("[]|#\\:") != std::string_view::npos) return *why = "A note's name cannot have any of [ ] | # \\ : in it: a link to it could not say it", std::string();
        if (!out.empty()) out += '/';
        out += part;
    }
    return out.empty() ? out : out + ".md";
}

std::string note_new_place(std::string_view typed, std::string_view in, const NoteFolders& folders, std::string* why) {
    const NoteFolders::Target t = folders.target(str_trim(typed), in);
    const std::string file = note_new_file(t.rest, why);
    return file.empty() ? file : folders.key(t.folder) + file;
}

std::string note_new_text(std::string_view file) { return "# " + std::string(note_title(file)) + "\n\n"; }

std::string note_day_file(std::string_view day) { return "daily/" + std::string(day) + ".md"; }

std::string note_today() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    char out[16] = "";
#if defined(_WIN32)
    localtime_s(&tm, &now);
#else
    ::localtime_r(&now, &tm);
#endif
    std::strftime(out, sizeof out, "%Y-%m-%d", &tm);
    return out;
}

std::string note_captured(std::string_view text, std::string_view path, u64 line) {
    std::string said;
    for (const char c : trimmed(text)) said += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
    if (said.empty()) return {};
    if (path.empty()) return "- " + said + "\n";
    const std::string number = std::to_string(line + 1);
    std::string name;
    for (const char c : path.substr(path.find_last_of('/') + 1)) {
        if (c == '[' || c == ']' || c == '\\' || c == '*' || c == '_' || c == '`') name += '\\';
        name += c;
    }
    std::string to = std::string(path) + "#L" + number;
    if (to.find_first_of(" ()") != std::string::npos) to = "<" + to + ">";
    return "- " + said + " ([" + name + ":" + number + "](" + to + "))\n";
}

std::string note_line_after(std::string_view have, std::string_view line) { return (have.empty() || have.ends_with('\n') ? "" : "\n") + std::string(line); }

std::string note_part_after(std::string_view have, std::string_view part) {
    return (have.empty() || have == "\n" || have.ends_with("\n\n") || have.ends_with("\n\r\n") ? "" : have.ends_with('\n') ? "\n" : "\n\n") + std::string(part);
}

std::vector<NoteChoice> note_choices(const NoteNames& names, std::string_view in) {
    const NoteFolders& folders = names.folders();
    const size_t own = folders.of(in);
    std::vector<NoteChoice> out;
    for (const bool mine : {true, false})
        for (u32 i = 0; i < names.notes().size(); ++i) {
            const NoteNames::One& n = names.notes()[i];
            if ((n.folder == own) != mine || !folders.sees(own, n.folder)) continue;
            const std::string from = folders.from(n.path, in), path(no_md(from));
            std::string link = names.link_name(i, in);
            if (link.empty()) link = path;
            out.push_back({path, link, n.path});
            for (const std::string& other : n.aliases)
                if (!other.empty()) out.push_back({other + "   " + path, link + "|" + other, n.path});
        }
    return out;
}

std::string note_link(std::string_view link, std::string_view shown) {
    shown = trimmed(shown);
    if (shown.empty() || shown.find_first_of("[]|\n\r") != std::string_view::npos || shown == link) return "[[" + std::string(link) + "]]";
    return "[[" + std::string(link.substr(0, link.find('|'))) + "|" + std::string(shown) + "]]";
}

std::string note_archive_file(std::string_view path, const NoteFolders& folders) { return folders.key(folders.of(path)) + "archive/" + std::string(no_md(folders.inner(path))) + " archive.md"; }
bool note_is_archived(std::string_view path, const NoteFolders& folders) { return folders.inner(path).starts_with("archive/"); }

std::vector<NoteTaskRow> note_task_rows(const std::vector<NoteTodo>& tasks, std::string_view today, const NoteFolders& folders) {
    std::vector<std::string> due;
    size_t wide = 0;
    for (const NoteTodo& t : tasks) {
        const std::string& d = t.task.due;  // (days compare as text)
        due.push_back(d.empty() ? "" : d == today ? "today" : d < today ? "overdue " + d : d);
        wide = std::max(wide, due.back().size());
    }
    std::vector<NoteTaskRow> out;
    for (size_t i = 0; i < tasks.size(); ++i) out.push_back({(wide ? due[i] + std::string(wide - due[i].size() + 3, ' ') : std::string()) + tasks[i].task.text + (tasks[i].why.empty() ? "" : "   (" + tasks[i].why + ")"), folders.shown(tasks[i].path)});
    return out;
}

}  // namespace blit
