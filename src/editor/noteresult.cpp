// A live result in a note: its block, what is kept of it, how it is shown (noteresult.hpp).
#include "noteresult.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include "json.hpp"
#include "markdown.hpp"
#include "noteembed.hpp"
#include "notemd.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr const char* kWords[NoteResultAsk::kKinds] = {"build", "test", "timing", "plot", "waves"};
constexpr size_t kMostSignals = 64;

bool runs(NoteResultAsk::Kind k) { return k == NoteResultAsk::kBuild || k == NoteResultAsk::kTest || k == NoteResultAsk::kTiming; }

std::string day_text(i64 at) {
    char b[48];
    const std::time_t t = at;
    std::tm tm{};
    ::localtime_r(&t, &tm);
    return std::string(b, std::strftime(b, sizeof b, "%b %e %Y, %H:%M", &tm));
}

// The block's lines in a note: the cell a line is in.
const NoteCell* cell_at(const Note& note, u32 line) {
    for (const NoteCell& c : note.cells)
        if (c.lang == "result" && line >= c.line && line < c.end) return &c;
    return nullptr;
}

}  // namespace

const char* note_result_word(NoteResultAsk::Kind k) { return kWords[k]; }

bool note_result_ask(std::string_view block, NoteResultAsk* out, std::string* why) {
    *out = {};
    bool first = true;
    u32 no = 0;
    const auto wrong = [&](const std::string& what) { return *why = "line " + std::to_string(no) + ": " + what, false; };
    for (const std::string_view line : str_split(block, '\n')) {
        ++no;
        const std::string_view l = str_trim(line);
        if (l.empty()) continue;
        const size_t colon = l.find(':');
        const std::string key = str_lower(str_trim(l.substr(0, colon)));
        const std::string value(colon == kNone ? std::string_view() : str_trim(l.substr(colon + 1)));
        if (first) {
            first = false;
            const auto* const k = std::ranges::find_if(kWords, [&](const char* w) { return key == w; });
            if (k == std::end(kWords)) return wrong("a result begins with build:, test:, timing:, plot: or waves:");
            out->kind = static_cast<NoteResultAsk::Kind>(k - std::begin(kWords));
            if (value.empty()) return wrong(runs(out->kind) ? "the project's folder goes after " + key + ":" : "the file goes after " + key + ":");
            out->target = value;
            while (out->target.size() > 1 && out->target.back() == '/') out->target.pop_back();
            continue;
        }
        if (colon == kNone) return wrong("a line is a word, a colon and what it is");
        const bool plot = out->kind == NoteResultAsk::kPlot, waves = out->kind == NoteResultAsk::kWaves;
        if (key == "run") {
            out->run = note_result_time_read(value);
            if (!out->run) return wrong("run: takes a time, as 2026-12-23 14:05:10");
        } else if (value.empty()) {
            return wrong("nothing after " + key + ":");
        } else if (key == "task" && runs(out->kind)) {
            out->task = value;
        } else if (key == "x" && plot) {
            out->x = value;
        } else if (key == "y" && plot) {
            if (out->y.size() < kMostSignals) out->y.push_back(value);
        } else if (key == "as" && plot) {
            if (value != "points" && value != "line") return wrong("as: takes points or line");
            out->points = value == "points";
        } else if (key == "signal" && waves) {
            if (out->signals.size() < kMostSignals) out->signals.push_back(value);
        } else if (key == "from" && waves) {
            out->from = value;
        } else if (key == "to" && waves) {
            out->to = value;
        } else {
            return wrong("a " + std::string(kWords[out->kind]) + " result has no " + key + ":");
        }
    }
    if (first) return no = 1, wrong("a result begins with build:, test:, timing:, plot: or waves:");
    return true;
}

std::string note_result_block(const NoteResultAsk& a) {
    std::string s = "```result\n";
    const auto line = [&](const char* key, const std::string& value) {
        if (!value.empty()) s += std::string(key) + ": " + value + "\n";
    };
    line(kWords[a.kind], a.target);
    line("task", a.task);
    line("x", a.x);
    for (const std::string& y : a.y) line("y", y);
    if (a.points) line("as", "points");
    for (const std::string& n : a.signals) line("signal", n);
    line("from", a.from), line("to", a.to);
    if (a.run) line("run", note_result_time(a.run));
    return s + "```\n";
}

std::string note_result_time(i64 at) {
    char b[48];
    const std::time_t t = at;
    std::tm tm{};
    ::localtime_r(&t, &tm);
    return std::string(b, std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S %z", &tm));
}

i64 note_result_time_read(std::string_view s) {
    std::tm tm{};
    int hours = 0, minutes = 0, used = 0;
    char sign = 0;
    const std::string text(str_trim(s));
    if (std::sscanf(text.c_str(), "%4d-%2d-%2d %2d:%2d:%2d%n", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec, &used) != 6) return 0;
    if (tm.tm_year < 1970 || tm.tm_mon < 1 || tm.tm_mon > 12 || tm.tm_mday < 1 || tm.tm_mday > 31 || tm.tm_hour > 23 || tm.tm_min > 59 || tm.tm_sec > 60) return 0;
    tm.tm_year -= 1900, --tm.tm_mon;
    const std::string rest(str_trim(std::string_view(text).substr(static_cast<size_t>(used))));
    if (rest.empty()) {  // (typed by hand: this machine's own)
        tm.tm_isdst = -1;
        return std::max<i64>(0, static_cast<i64>(std::mktime(&tm)));
    }
    if (rest.size() != 5 || std::sscanf(rest.c_str(), "%c%2d%2d", &sign, &hours, &minutes) != 3 || (sign != '+' && sign != '-')) return 0;
    const i64 zone = static_cast<i64>(hours * 60 + minutes) * 60;
    return std::max<i64>(0, static_cast<i64>(::timegm(&tm)) - (sign == '-' ? -zone : zone));
}

std::string note_result_key(const NoteResultAsk& a) {
    NoteResultAsk all = a;
    all.run = 0;
    u64 h = 0xcbf29ce484222325ull;  // (FNV-1a: the same name on every machine)
    for (const char c : note_result_block(all)) h = (h ^ static_cast<u8>(c)) * 0x100000001b3ull;
    std::string s = kWords[a.kind];
    std::string of(path_base(a.target));
    if (!a.task.empty()) of += "-" + a.task;
    for (const char c : of.substr(0, 40)) s += (s.size() == std::string_view(kWords[a.kind]).size() ? "-" : ""), s += std::isalnum(static_cast<unsigned char>(c)) ? c : '-';
    s += "-" + hex_u64(h, 16).substr(2, 12);
    if (a.run) {
        char b[32];
        const std::time_t t = a.run;
        std::tm tm{};
        ::gmtime_r(&t, &tm);
        s += std::string(b, std::strftime(b, sizeof b, "-%Y%m%dT%H%M%SZ", &tm));
    }
    return s;
}

std::optional<std::string> note_result_at(std::string_view text, u32 line) {
    const Note note = note_read(text);
    const NoteCell* const c = cell_at(note, line);
    if (!c) return std::nullopt;
    return note_cell_code(text, *c);
}

std::optional<NoteResultEdit> note_result_freeze(std::string_view text, u32 line, i64 run) {
    const Note note = note_read(text);
    const NoteCell* const c = cell_at(note, line);
    if (!c || c->from >= c->to) return std::nullopt;
    const std::string put = run ? "run: " + note_result_time(run) : std::string();
    size_t lead = 0, last = c->from;  // (what is in front of the last line's text: a quote's >, a list's spaces)
    for (size_t s = c->from; s < c->to;) {
        const size_t e = std::min<size_t>(text.find('\n', s), c->to);
        const std::string_view l = text.substr(s, e - s);
        const size_t in = std::min(l.find_first_not_of(" \t>"), l.size());
        if (str_lower(l.substr(in, 4)) == "run:") {
            if (!run) return NoteResultEdit{static_cast<u32>(s), static_cast<u32>(std::min<size_t>(e + 1, text.size())), {}};
            const size_t end = l.ends_with('\r') ? e - 1 : e;
            if (text.substr(s + in, end - s - in) == put) return std::nullopt;
            return NoteResultEdit{static_cast<u32>(s + in), static_cast<u32>(end), put};
        }
        if (in < l.size()) last = s, lead = in;
        s = e + 1;
    }
    if (!run) return std::nullopt;
    const std::string before(text.substr(last, lead));
    if (c->to > 0 && text[c->to - 1] != '\n') return NoteResultEdit{c->to, c->to, "\n" + before + put};  // (a block with no end yet)
    return NoteResultEdit{c->to, c->to, before + put + "\n"};
}

std::string note_result_json(const NoteResult& r) {
    json::Writer w;
    w.begin_object();
    w.member("title", r.title).member("how", std::string(1, r.how)).member("said", r.said);
    w.member("at", r.at).member("commit", r.commit).member("branch", r.branch).member("made_by", r.made_by).member("stamp", r.stamp);
    w.key("facts").begin_array();
    for (const auto& [name, value] : r.facts) w.begin_array().value(name).value(value).end_array();
    w.end_array();
    w.key("list").begin_array();
    for (const std::string& s : r.list) w.value(s);
    w.end_array();
    w.member("file", r.file).member("picture", r.picture);
    w.end_object();
    return w.out + "\n";
}

bool note_result_parse(const std::string& text, NoteResult* out) {
    json::Doc doc;
    *out = {};
    if (!doc.parse(text) || !doc.root().is_object()) return false;
    const json::Value v = doc.root();
    const auto str = [&](const char* k) { return std::string(v[k].str()); };
    out->title = str("title"), out->said = str("said"), out->commit = str("commit"), out->branch = str("branch");
    out->made_by = str("made_by"), out->stamp = str("stamp"), out->picture = str("picture"), out->file = str("file");
    if (const std::string how = str("how"); how == "+" || how == "-") out->how = how[0];
    out->at = v["at"].integer();
    if (out->file.contains('/') || out->file.starts_with('.')) return false;  // (a name beside it, never a path)
    for (const json::Value f : v["facts"]) out->facts.emplace_back(std::string(f.at(0).str()), std::string(f.at(1).str()));
    for (const json::Value s : v["list"]) out->list.emplace_back(s.str());
    return !out->title.empty() && out->at > 0;
}

std::string note_result_markdown(const NoteResultShown& s, i64 line) {
    const NoteResult& r = s.result;
    const auto plain = [](std::string_view t) { return md_escape(t); };  // (what a run or a file said is text, never Markdown of the note's)
    const std::string of = plain(s.ask.target);
    std::string md;
    if (s.how == NoteResultShown::kReading || s.how == NoteResultShown::kWrong || s.how == NoteResultShown::kNone) {
        md = "**" + std::string(s.how == NoteResultShown::kWrong ? "This result cannot be read" : "Result: " + std::string(kWords[s.ask.kind]) + " of " + of) + "**\n\n";
        return md + (s.how == NoteResultShown::kReading ? std::string("*Reading\xE2\x80\xA6*") : "*" + plain(s.why) + "*");
    }
    md = "**" + plain(r.title) + "**";
    if (!r.said.empty()) md += " " + std::string(r.how == '+' ? "\xE2\x9C\x93 " : r.how == '-' ? "\xE2\x9C\x97 " : "\xC2\xB7 ") + plain(r.said);
    md += "\n\n";
    for (const auto& [name, value] : r.facts) md += "- " + plain(name) + ": **" + plain(value) + "**\n";
    if (!r.facts.empty()) md += "\n";
    constexpr size_t kListed = 10;
    for (size_t k = 0; k < r.list.size() && k < kListed; ++k) md += "- " + plain(r.list[k]) + "\n";
    if (r.list.size() > kListed) md += "- and " + std::to_string(r.list.size() - kListed) + " more\n";
    if (!r.list.empty()) md += "\n";
    if (!r.picture.empty()) md += "```noteresult\n" + r.picture + (r.picture.ends_with('\n') ? "" : "\n") + "```\n\n";
    if (!s.picture.empty()) md += "<img src=\"" + note_file_address(s.picture) + "\" alt=\"" + of + "\">\n\n";
    // Where it is from, and what is shown of it.
    std::string from = plain(day_text(r.at));
    if (!r.commit.empty()) from += ", commit " + plain(r.commit.substr(0, 10)) + (r.branch.empty() ? "" : " on " + plain(r.branch));
    if (!r.made_by.empty()) from += ", by " + plain(r.made_by);
    md += "*" + from + " \xC2\xB7 " + of + "*\\\n";
    const auto link = [&](const char* said, i64 run) {
        if (line >= 0) md += std::string(" \xC2\xB7 [") + said + "](result:freeze:" + std::to_string(line) + ":" + std::to_string(run) + ")";
    };
    if (s.how == NoteResultShown::kFrozen) {
        md += std::string(runs(s.ask.kind) ? "**Frozen** at this run" : "**Frozen** as the file was then") + (s.newer ? "; there is a newer one, of " + plain(day_text(s.newer)) : std::string());
        link("Follow the newest", 0);
    } else if (s.how == NoteResultShown::kSaved) {
        md += "**Saved copy**: " + plain(s.why);
        link("Freeze", r.at);
    } else {
        md += runs(s.ask.kind) ? "The newest run" : "The file as it is now";
        link("Freeze", r.at);
    }
    return md;
}

bool note_result_link(std::string_view url, u32* line, i64* run) {
    unsigned long at = 0;
    long long when = 0;
    int used = 0;
    const std::string s(url);
    if (std::sscanf(s.c_str(), "result:freeze:%9lu:%18lld%n", &at, &when, &used) != 2 || static_cast<size_t>(used) != s.size() || when < 0) return false;
    *line = static_cast<u32>(at), *run = when;
    return true;
}

}  // namespace blit
