#include "accepted.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <set>

#include "finder.hpp"
#include "fsio.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kSpaces = " \t\r";
constexpr std::string_view kVersion = "# blit accepted findings, version ";
constexpr const char* kNoReason = "This waiver has no reason, so it waives nothing: write one after a colon";
constexpr const char* kHead =
    "# blit accepted findings, version 1\n"
    "# What this project accepts of its checkers' findings, a line each, with the reason:\n"
    "#   rule RULE PATH: reason\n"
    "#   crossing FROM -> TO: reason\n"
    "#   reset NAME in CLOCK: reason\n"
    "#   message ID \"WORDS\": reason\n"
    "#   secret RULE PATH HASH: reason (the secret's hash, never the secret)\n"
    "#   advisory ID PACKAGE until 2027-06-30: reason\n"
    "# In a path, * is any run of characters in a name, ** any number of folders.\n"
    "# \"until 2027-06-30\" before the colon ends one after that day.\n";
// (The comments blit began the older files with, which say nothing of their lines.)
constexpr std::string_view kOlderHeads[] = {
    "# Findings of the rule checks that this project accepts, a line each, with the reason:",
    "#   RULE PATH: reason",
    "# A * in a path is any run of characters in a name, ** any number of folders.",
    "# Clock-domain problems this project accepts, a line each, with the reason:",
    "#   crossing FROM -> TO: reason",
    "#   reset NAME in CLOCK: reason",
    "# Messages hidden from this project's builds' problems: an ID a line, or an ID: words its message has.",
};

std::string_view trimmed(std::string_view s) { return str_trim(s, kSpaces); }

bool next_line(std::string_view* text, std::string_view* line) {
    if (text->empty()) return false;
    const size_t e = text->find('\n');
    *line = text->substr(0, e);
    *text = e == std::string_view::npos ? std::string_view() : text->substr(e + 1);
    return true;
}

std::string one_line(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c == '\n' || c == '\r') c = ' ';
    return out;
}

}  // namespace

bool accepted_day(std::string_view s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    const auto num = [&](size_t at, size_t n) {
        int v = 0;
        for (size_t i = at; i < at + n; ++i) {
            if (s[i] < '0' || s[i] > '9') return -1;
            v = v * 10 + (s[i] - '0');
        }
        return v;
    };
    const int y = num(0, 4), m = num(5, 2), d = num(8, 2);
    return y >= 0 && m > 0 && d > 0 &&
           std::chrono::year_month_day(std::chrono::year(y), std::chrono::month(static_cast<unsigned>(m)), std::chrono::day(static_cast<unsigned>(d))).ok();
}

namespace {

// "... until 2027-06-30" at a text's end taken off it. False: what follows
// "until" is written as a day and is none.
bool take_until(std::string_view* s, std::string* until) {
    constexpr std::string_view kWord = "until ";
    const size_t at = s->rfind(kWord);
    if (at == std::string_view::npos || (at > 0 && kSpaces.find((*s)[at - 1]) == std::string_view::npos)) return true;
    const std::string_view day = trimmed(s->substr(at + kWord.size()));
    if (!accepted_day(day)) return day.size() != 10 || day.find_first_not_of("0123456789-") != std::string_view::npos;
    *until = day;
    *s = trimmed(s->substr(0, at));
    return true;
}

// Each reads an entry's words up to its reason: why it is none ("": it is one).
constexpr const char* kNoDay = "There is no such day: an end date is \"until 2027-06-30\", before the colon";

std::string read_rule(std::string_view line, bool older, Accepted* a) {
    const std::string form = older ? "Not a waiver: \"RULE PATH: reason\"" : "A rule's entry is \"rule RULE PATH: reason\"";
    const size_t gap = line.find_first_of(" \t");
    if (gap == std::string_view::npos || line.find(':') < gap) return form;
    const std::string_view rest = trimmed(line.substr(gap));
    const size_t colon = rest.find(':');
    std::string_view path = trimmed(rest.substr(0, colon));
    if (!take_until(&path, &a->until)) return kNoDay;
    a->what = line.substr(0, gap), a->where = path;
    if (colon != std::string_view::npos) a->reason = trimmed(rest.substr(colon + 1));
    return path.empty() ? form : std::string();
}

std::string read_domain(std::string_view rest, Accepted* a) {
    const bool reset = a->kind == Accepted::kReset;
    const std::string_view between = reset ? " in " : "->";
    const size_t mid = rest.find(between), colon = rest.find(':', mid == std::string_view::npos ? 0 : mid);
    if (mid == std::string_view::npos || (colon != std::string_view::npos && colon < mid))
        return reset ? "A reset's waiver is \"reset NAME in CLOCK: reason\"" : "A crossing's waiver is \"crossing FROM -> TO: reason\"";
    const size_t to = mid + between.size();
    std::string_view end = trimmed(rest.substr(to, colon == std::string_view::npos ? colon : colon - to));
    if (!take_until(&end, &a->until)) return kNoDay;
    a->what = trimmed(rest.substr(0, mid)), a->where = end;
    if (colon != std::string_view::npos) a->reason = trimmed(rest.substr(colon + 1));
    return a->what.empty() || a->where.empty() ? "A waiver names both ends" : "";
}

// message ID "WORDS" until DAY: reason
std::string read_message(std::string_view rest, Accepted* a) {
    constexpr const char* kForm = "A message's entry is \"message ID: reason\", or \"message ID \"WORDS\": reason\"";
    const size_t quote = rest.find('"');
    if (quote != std::string_view::npos && quote < rest.find(':')) {
        a->what = trimmed(rest.substr(0, quote));
        size_t i = quote + 1;
        for (; i < rest.size() && rest[i] != '"'; ++i) {
            if (rest[i] == '\\' && i + 1 < rest.size()) ++i;
            a->words += rest[i];
        }
        if (i >= rest.size()) return kForm;
        rest = rest.substr(i + 1);
    }
    const size_t colon = rest.find(':');
    std::string_view id = trimmed(rest.substr(0, colon));
    if (!take_until(&id, &a->until)) return kNoDay;
    if (a->what.empty()) a->what = id;
    else if (!id.empty()) return kForm;
    if (colon != std::string_view::npos) a->reason = trimmed(rest.substr(colon + 1));
    return a->what.empty() ? kForm : "";
}

// secret RULE PATH HASH until DAY: reason
std::string read_secret(std::string_view rest, Accepted* a) {
    constexpr const char* kForm = "A secret's entry is \"secret RULE PATH HASH: reason\", its hash as blit writes it, never the secret itself";
    std::string why = read_rule(rest, false, a);
    const size_t gap = a->where.find_last_of(" \t");
    if (!why.empty()) return why == kNoDay ? why : kForm;
    if (gap == std::string::npos) return kForm;
    a->words = a->where.substr(gap + 1);
    a->where = trimmed(std::string_view(a->where).substr(0, gap));
    return a->words.size() == 32 && a->words.find_first_not_of("0123456789abcdef") == std::string::npos ? "" : kForm;
}

// advisory ID PACKAGE until DAY: reason. (A package's name may have a colon
// in it, Maven's "group:artifact": the reason's has a space after it.)
std::string read_advisory(std::string_view rest, Accepted* a) {
    constexpr const char* kForm = "An advisory's entry is \"advisory ID PACKAGE until 2027-06-30: reason\"";
    const size_t gap = rest.find_first_of(" \t");
    if (gap == std::string_view::npos || rest.find(':') < gap) return kForm;
    a->what = rest.substr(0, gap), rest = trimmed(rest.substr(gap));
    size_t colon = 0;
    while ((colon = rest.find(':', colon)) != std::string_view::npos && colon + 1 < rest.size() && kSpaces.find(rest[colon + 1]) == std::string_view::npos) ++colon;
    if (colon == std::string_view::npos) colon = rest.find(':');
    std::string_view package = trimmed(rest.substr(0, colon));
    if (!take_until(&package, &a->until)) return kNoDay;
    if (colon != std::string_view::npos) a->reason = trimmed(rest.substr(colon + 1));
    a->where = package;
    if (package.empty() || package.find_first_of(" \t") != std::string_view::npos) return kForm;
    return a->until.empty() ? "An advisory is accepted until a day, so this accepts nothing: write \"until 2027-06-30\" before the colon" : "";
}

// .blit/messages.txt's: `Synth 8-7080`, `Synth 8-3331: u_debug`, or as
// Vivado writes it, `[Synth 8-3331] u_debug`; what follows a # is why.
bool read_older_message(std::string_view line, Accepted* a) {
    if (const size_t hash = line.find('#'); hash != std::string_view::npos) a->reason = trimmed(line.substr(hash + 1)), line = trimmed(line.substr(0, hash));
    if (line.starts_with('[') && line.find(']') != std::string_view::npos) {
        a->what = trimmed(line.substr(1, line.find(']') - 1));
        std::string_view rest = trimmed(line.substr(line.find(']') + 1));
        if (rest.starts_with(':')) rest = trimmed(rest.substr(1));
        a->words = rest;
    } else {
        const size_t colon = line.find(':');
        a->what = trimmed(line.substr(0, colon));
        if (colon != std::string_view::npos) a->words = trimmed(line.substr(colon + 1));
    }
    return !a->what.empty();
}

// One line that is no comment: why it is no entry ("": it is).
std::string read_entry(std::string_view line, AcceptedForm form, Accepted* a) {
    std::string why;
    if (form == AcceptedForm::kMessages) {
        a->kind = Accepted::kMessage;
        return read_older_message(line, a) ? "" : "Not a message's ID";  // (one with no reason hides, as it always has)
    }
    if (form == AcceptedForm::kRules) {
        why = read_rule(line, true, a);
    } else {
        const size_t gap = std::min(line.find_first_of(" \t"), line.size());
        const std::string_view word = line.substr(0, gap), rest = trimmed(line.substr(gap));
        const bool all = form == AcceptedForm::kAll;
        if (word == "crossing" && gap < line.size()) a->kind = Accepted::kCrossing, why = read_domain(rest, a);
        else if (word == "reset" && gap < line.size()) a->kind = Accepted::kReset, why = read_domain(rest, a);
        else if (all && word == "rule") a->kind = Accepted::kRule, why = read_rule(rest, false, a);
        else if (all && word == "message") a->kind = Accepted::kMessage, why = read_message(rest, a);
        else if (all && word == "secret") a->kind = Accepted::kSecret, why = read_secret(rest, a);
        else if (all && word == "advisory") a->kind = Accepted::kAdvisory, why = read_advisory(rest, a);
        else if (all) why = "Not an entry: it begins with rule, crossing, reset, message, secret or advisory, as the file's first lines show";
        else why = "Not a waiver: \"crossing FROM -> TO: reason\" or \"reset NAME in CLOCK: reason\"";
    }
    if (why.empty() && a->reason.empty()) why = kNoReason;
    return why;
}

std::string quoted(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) out += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
    return out + "\"";
}

// Whether two names are one package's: case and -_. alike, as PyPI has them
// (osv-scanner and pip-audit write one's name differently).
bool same_package(std::string_view a, std::string_view b) {
    const auto plain = [](char c) { return c == '_' || c == '.' ? '-' : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    return std::ranges::equal(a, b, {}, plain, plain);
}

}  // namespace

// ---------------------------------------------------------------- what matches

bool accepted_name(std::string_view pat, std::string_view name, bool one_any) {
    size_t p = 0, n = 0, star = std::string_view::npos, from = 0;
    while (n < name.size()) {
        if (p < pat.size() && pat[p] == '*') star = p++, from = n;
        else if (p < pat.size() && (pat[p] == name[n] || (one_any && pat[p] == '?'))) ++p, ++n;
        else if (star != std::string_view::npos) p = star + 1, n = ++from;
        else return false;
    }
    while (p < pat.size() && pat[p] == '*') ++p;
    return p == pat.size();
}

std::string accepted_path(std::string_view path) {
    std::string out;
    for (const char c : path) {
        if (std::string_view("*?[\\").find(c) != std::string_view::npos) out += '\\';
        out += c;
    }
    return out;
}

bool accepted_matches(const Accepted& a, const AcceptedFinding& f) {
    if (a.kind != f.kind) return false;
    switch (a.kind) {
        case Accepted::kRule: return a.what == f.what && Finder::glob(a.where, f.where);
        case Accepted::kCrossing:
        case Accepted::kReset: return accepted_name(a.what, f.what) && accepted_name(a.where, f.where);
        case Accepted::kMessage: return !f.what.empty() && a.what == f.what && f.words.find(a.words) != std::string::npos;
        case Accepted::kSecret: return !f.words.empty() && a.words == f.words && a.what == f.what && Finder::glob(a.where, f.where);
        case Accepted::kAdvisory: return (a.what == f.what || std::ranges::find(f.aka, a.what) != f.aka.end()) && same_package(a.where, f.where);
        default: break;
    }
    // A tool's own mark, as the tool has it.
    const bool group = a.kind == Accepted::kVerilator && (a.what == "WIDTH" || a.what == "UNUSED");  // (Verilator's names for several)
    return (a.what.empty() || a.what == "*" || a.what == f.what || (group && f.what.starts_with(a.what)) || (a.kind == Accepted::kCppcheck && accepted_name(a.what, f.what, true))) &&
           (a.where.empty() || accepted_name(a.where, f.where, true)) && (!a.first || (f.line >= a.first && f.line <= a.last)) &&
           (a.words.empty() || accepted_name(a.words, f.words, true));
}

// ---------------------------------------------------------------- blit's own files

std::string accepted_begun() { return kHead; }

AcceptedText accepted_read(std::string_view text, AcceptedForm form) {
    AcceptedText r;
    std::string_view line;
    for (u32 n = 1; next_line(&text, &line); ++n) {
        line = trimmed(line);
        if (form == AcceptedForm::kAll && line.starts_with(kVersion) && trimmed(line.substr(kVersion.size())) != "1") {
            r.newer = true;
            r.wrong.push_back({n, "A later blit wrote this file: what this one does not know in it is not applied, and it adds nothing here"});
        }
        if (line.empty() || line.front() == '#') continue;
        Accepted a;
        a.line = n;
        if (std::string why = read_entry(line, form, &a); why.empty()) r.list.push_back(std::move(a));
        else if (!r.newer) r.wrong.push_back({n, std::move(why)});
    }
    return r;
}

std::string accepted_line(const Accepted& a) {
    std::string s;
    switch (a.kind) {
        case Accepted::kCrossing: s = "crossing " + a.what + " -> " + a.where; break;
        case Accepted::kReset: s = "reset " + a.what + " in " + a.where; break;
        case Accepted::kMessage: s = "message " + a.what + (a.words.empty() ? "" : " " + quoted(a.words)); break;
        case Accepted::kSecret: s = "secret " + a.what + " " + a.where + " " + a.words; break;
        case Accepted::kAdvisory: s = "advisory " + a.what + " " + a.where; break;
        default: s = "rule " + a.what + " " + a.where; break;
    }
    return one_line(s + (a.until.empty() ? "" : " until " + a.until) + ": " + a.reason);
}

std::string accepted_added(std::string_view text, const Accepted& a, std::string* why) {
    const auto no = [&](const char* said) {
        *why = said;
        return std::string();
    };
    if (trimmed(one_line(a.reason)).empty()) return no("a waiver needs its reason");
    if (accepted_read(text, AcceptedForm::kAll).newer) return no("a later blit wrote .blit/accepted.txt, and this one could spoil it");
    const std::string line = accepted_line(a);
    // (Read again as it would be: a path with a colon, say, is another entry there.)
    const AcceptedText back = accepted_read(line, AcceptedForm::kAll);
    if (a.kind == Accepted::kAdvisory && a.until.empty()) return no("an advisory is accepted until a day");
    if (back.list.size() != 1 || back.list[0].kind != a.kind || back.list[0].what != a.what || back.list[0].where != a.where || back.list[0].words != a.words)
        return no("its names cannot be written in .blit/accepted.txt");
    std::string out(text);
    if (trimmed(out).empty()) out = accepted_begun();
    if (!out.ends_with('\n')) out += '\n';
    return out + line + "\n";
}

std::string accepted_reason(std::string_view typed, std::string* until, std::string* why) {
    const std::string line = one_line(typed);
    std::string_view s = trimmed(line);
    if (!take_until(&s, until)) return *why = "there is no such day: an end date is \"until 2027-06-30\"", std::string();
    while (s.ends_with('\\') || s.ends_with(' ') || s.ends_with(',')) s.remove_suffix(1);  // (a \ would carry a comment on over the next line)
    if (s.empty()) *why = "a waiver needs its reason";
    return std::string(s);
}

std::string accepted_comment(const std::string& reason, const std::string& until) { return "Waived" + (until.empty() ? "" : " until " + until) + ": " + reason; }

std::string accepted_comment_read(std::string_view s, std::string* until) {
    s = trimmed(s);
    if (!s.starts_with("Waived")) return std::string(s);
    const size_t colon = s.find(':');
    if (colon == std::string_view::npos) return std::string(s);
    std::string_view head = s.substr(6, colon - 6);
    std::string day;
    if (!take_until(&head, &day) || !trimmed(head).empty()) return std::string(s);
    *until = day;
    return std::string(trimmed(s.substr(colon + 1)));
}

AcceptedMove accepted_move(std::string_view store, std::string_view older, AcceptedForm form) {
    AcceptedMove m;
    m.store = store;
    std::string comments, entries;
    std::string_view line;
    while (next_line(&older, &line)) {
        const std::string_view said = trimmed(line);
        if (said.empty() || said.front() == '#') {
            if (!said.empty() && std::ranges::find(kOlderHeads, said) == std::end(kOlderHeads)) comments += std::string(said) + "\n";
            continue;
        }
        Accepted a;
        std::string why = read_entry(said, form, &a);
        std::string now = why.empty() ? accepted_added(m.store, a, &why) : std::string();
        if (now.empty()) {
            m.left += comments + std::string(line) + "\n", ++m.stay;
        } else {
            // (Its comments go between what was there and its own line.)
            if (!comments.empty()) now.insert(now.size() - accepted_line(a).size() - 1, comments);
            m.store = std::move(now), ++m.moved;
        }
        comments.clear();
    }
    if (!comments.empty()) {
        if (m.stay || !m.moved) m.left += comments;
        else m.store += comments;
    }
    return m;
}

// ---------------------------------------------------------------- a project's

bool accepted_file(std::string_view path) {
    return path.ends_with(kAcceptedFile) || std::ranges::any_of(kAcceptedOlder, [&](const AcceptedOlder& o) { return path.ends_with(o.file); });
}

std::string accepted_mine(const std::string& root) {
    const std::string dir = project_state_here(is_remote(root) ? root : real_path(root), "accepted");  // (one file, whichever name the folder is opened by)
    return dir.empty() ? dir : dir + "/mine.txt";
}

std::string accepted_today() { return accepted_in_days(0); }

std::string accepted_in_days(int days) {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    tm.tm_mday += days, tm.tm_hour = 12, tm.tm_isdst = -1;
    if (std::mktime(&tm) == -1) return {};
    char s[32] = "";
    return std::strftime(s, sizeof s, "%Y-%m-%d", &tm) ? s : "";
}

bool accepted_ended(const Accepted& a, std::string_view today) { return !a.until.empty() && today > a.until; }

AcceptedStore accepted_load(const std::string& root) {
    AcceptedStore s;
    s.today = accepted_today();
    const auto take = [&](const std::string& file, AcceptedForm form, bool mine) {
        std::string text;
        if (file.empty() || !fs_read(file, &text, 4u << 20)) return;
        AcceptedText t = accepted_read(text, form);
        for (Accepted& a : t.list) {
            a.file = file, a.mine = mine;
            s.list.push_back(std::move(a));
        }
        for (auto& [line, why] : t.wrong) s.wrong.push_back({file, std::move(why), line});
    };
    take(root + kAcceptedFile, AcceptedForm::kAll, false);
    for (const AcceptedOlder& o : kAcceptedOlder) take(root + o.file, o.form, false);
    take(accepted_mine(root), AcceptedForm::kAll, true);
    return s;
}

const Accepted* AcceptedStore::find(const AcceptedFinding& f) const {
    for (const Accepted& a : list)
        if (!accepted_ended(a, today) && accepted_matches(a, f)) return &a;
    return nullptr;
}

// ---------------------------------------------------------------- whether each still matches

bool accepted_same_root(const std::string& a, const std::string& b) { return a == b || (!is_remote(a) && !is_remote(b) && real_path(a) == real_path(b)); }

AcceptedUse AcceptedLooks::use(const std::string& root, const Accepted& a) const {
    AcceptedUse best;
    for (const auto& [who, look] : looks_) {
        if (!look.use || !accepted_same_root(look.root, root)) continue;
        if (AcceptedUse u = look.use(a); u.count > best.count) best = std::move(u);
    }
    return best;
}

void AcceptedLooks::marks(const std::string& root, const std::string& file, std::vector<Accepted> list) { marks_[root][file] = std::move(list); }

void AcceptedLooks::every_mark(const std::string& root, std::vector<Accepted> list) {
    auto& by = marks_[root];
    by.clear();
    for (Accepted& a : list) {
        std::vector<Accepted>& of = by[a.file];
        of.push_back(std::move(a));
    }
}

std::vector<Accepted> AcceptedLooks::marks(const std::string& root) const {
    std::vector<Accepted> out;
    for (const auto& [of, by] : marks_)
        if (of == root || (!marks_.contains(root) && accepted_same_root(of, root)))
            for (const auto& [file, list] : by) out.insert(out.end(), list.begin(), list.end());
    return out;
}

std::vector<std::string> AcceptedLooks::roots() const {
    std::set<std::string> all;
    for (const auto& [root, by] : marks_) all.insert(root);
    for (const auto& [who, look] : looks_) all.insert(look.root);
    std::vector<std::string> out;
    for (const std::string& root : all)
        if (std::ranges::none_of(out, [&](const std::string& o) { return accepted_same_root(o, root); })) out.push_back(root);
    return out;
}

void AcceptedLooks::changed(const std::string& root) const {
    std::vector<std::function<void()>> again;  // (each may put its look anew)
    for (const auto& [who, look] : looks_)
        if (look.again && accepted_same_root(look.root, root)) again.push_back(look.again);
    for (const std::function<void()>& f : again) f();
}

void AcceptedLooks::over(const std::string& who, bool well) const {
    const auto at = looks_.find(who);
    if (at == looks_.end() || !at->second.over) return;
    const std::function<void(bool)> f = at->second.over;
    f(well);
}

std::vector<BuildProblem> AcceptedLooks::problems(const std::string& root, const AcceptedStore& store) const {
    std::vector<BuildProblem> found;
    const auto say = [&](const std::string& file, u32 line, u8 severity, std::string message) {
        BuildProblem b;
        b.path = file, b.line = line, b.col = 1, b.severity = severity, b.message = std::move(message), b.code = "waiver";
        found.push_back(std::move(b));
    };
    for (const AcceptedStore::Wrong& w : store.wrong) say(w.file, w.line, 2, w.why);
    const auto look = [&](const Accepted& a, bool own) {
        if (accepted_ended(a, store.today))
            return say(a.file, a.line, 2, own ? "Ended on " + a.until + ", so it waives nothing now: take it out, or give it another day"
                                              : "Ended on " + a.until + ", and " + accepted_checker(a) + " still goes by it: take it out, or give it another day");
        if (const AcceptedUse u = use(root, a); u.count == 0) say(a.file, a.line, 3, "This waives nothing: " + u.why);
    };
    for (const Accepted& a : store.list) look(a, true);
    for (const Accepted& a : marks(root)) look(a, false);
    std::ranges::stable_sort(found, [](const BuildProblem& a, const BuildProblem& b) { return a.path != b.path ? a.path < b.path : a.line < b.line; });
    return found;
}

AcceptedLooks& accepted_looks() {
    static AcceptedLooks looks;
    return looks;
}

const char* accepted_checker(const Accepted& a) {
    switch (a.kind) {
        case Accepted::kRule: return "Rule checks";
        case Accepted::kCrossing:
        case Accepted::kReset: return "Clock domain";
        case Accepted::kMessage: return "Vivado";
        case Accepted::kSecret: return "Secrets";
        case Accepted::kAdvisory: return "Packages";
        case Accepted::kVerilator: return "Verilator";
        case Accepted::kCppcheck: return "cppcheck";
        case Accepted::kTidy: return "clang-tidy";
        case Accepted::kSemgrep: return "semgrep";
        case Accepted::kAstGrep: return "ast-grep";
    }
    return "";
}

}  // namespace blit
