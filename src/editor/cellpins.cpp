#include "cellpins.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <utility>

#include "git.hpp"
#include "json.hpp"
#include "markdown.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr const char* kKinds[] = {"text", "error", "markdown", "picture"};

// What tells a picture from another in its name ("cell-RUN-51d0e7aa.png": from "51").
std::string_view content(std::string_view name) { return note_said_picture(name) ? name.substr(14) : name; }

bool same(const NoteSaid& a, const NoteSaid& b) { return a.kind == b.kind && (a.kind == NoteSaid::kPicture ? content(a.text) == content(b.text) : a.text == b.text); }

// A text between fences longer than any in it.
std::string fenced(std::string_view info, std::string_view text) {
    size_t most = 2, ticks = 0;
    for (const char c : text) ticks = c == '`' ? ticks + 1 : 0, most = std::max(most, ticks);
    const std::string fence(most + 1, '`');
    return fence + std::string(info) + "\n" + std::string(text) + (text.ends_with('\n') ? "" : "\n") + fence + "\n\n";
}

// The lines that differ, three around each run of them, as a ```diff block
// (the pinned one's -, the one's now +).
std::string differing(const std::string& was, const std::string& now) {
    constexpr size_t kAround = 3, kMost = 400;
    const std::vector<std::string_view> a = str_split(was, '\n'), b = str_split(now, '\n');
    const std::vector<GitHunk> hunks = diff_lines(line_hashes(was + "\n"), line_hashes(now + "\n"));
    std::string out;
    size_t shown = 0, left = 0, at = 0;  // (at: the lines of `now` said so far)
    const auto say = [&](char mark, std::string_view line) {
        if (shown++ >= kMost) return static_cast<void>(++left);
        out += std::string(1, mark) + std::string(line) + "\n";
    };
    for (size_t h = 0; h < hunks.size(); ++h) {
        const size_t from = hunks[h].line, to = from + hunks[h].count, old = hunks[h].old_line;
        const size_t lead = std::max(at, from > kAround ? from - kAround : 0);
        if (lead > at) say('@', "@ line " + std::to_string(lead + 1) + " @@");
        for (size_t k = lead; k < from && k < b.size(); ++k) say(' ', b[k]);
        for (size_t k = old; k < old + hunks[h].removed && k < a.size(); ++k) say('-', a[k]);
        for (size_t k = from; k < to && k < b.size(); ++k) say('+', b[k]);
        at = to;
        const size_t next = h + 1 < hunks.size() ? hunks[h + 1].line : b.size();
        for (size_t k = to; k < std::min({to + kAround, next, b.size()}); ++k) say(' ', b[k]), at = k + 1;
    }
    if (left) out += "@@ " + std::to_string(left) + " more lines @@\n";
    return fenced("diff", out);
}

std::string one(const NoteSaid& s, const PinPage& p, bool pinned) {
    switch (s.kind) {
        case NoteSaid::kText: return fenced("output", s.text);
        case NoteSaid::kError: return fenced("output error", s.text);
        case NoteSaid::kMarkdown: return s.text + "\n\n";
        case NoteSaid::kPicture: return "![" + std::string(pinned ? "pinned" : "now") + "](<" + p.picture(s.text, pinned) + ">)\n\n";
    }
    return {};
}

}  // namespace

std::string cell_pins_write(const CellPins& pins) {
    json::Writer w;
    w.begin_object().member("path", pins.path).key("pins").begin_array();
    for (const CellPin& p : pins.pins) {
        w.begin_object().member("kind", p.kind).member("code", p.code).member("seen", p.seen).member("nth", p.nth).member("when", p.when).key("said").begin_array();
        for (const NoteSaid& s : p.said) {
            w.begin_object().member(kKinds[s.kind], s.text);
            if (s.width) w.member("width", s.width);
            w.end_object();
        }
        w.end_array().end_object();
    }
    w.end_array().end_object();
    return w.out + "\n";
}

bool cell_pins_read(std::string_view text, CellPins* out) {
    *out = {};
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root()["pins"].is_array()) return false;
    out->path = std::string(doc.root()["path"].str());
    for (const json::Value v : doc.root()["pins"]) {
        CellPin p;
        p.kind = std::string(v["kind"].str()), p.code = std::string(v["code"].str()), p.seen = std::string(v["seen"].str());
        p.nth = static_cast<u32>(std::clamp<i64>(v["nth"].integer(), 0, 1'000'000)), p.when = v["when"].integer();
        for (const json::Value s : v["said"])
            for (size_t k = 0; k < std::size(kKinds); ++k)
                if (const json::Value t = s[std::string(kKinds[k])]; t.exists()) {
                    std::string said(t.str());
                    if (k == NoteSaid::kPicture && said.find('/') != std::string::npos) continue;  // (a name, never a path)
                    p.said.push_back({static_cast<NoteSaid::Kind>(k), std::move(said), static_cast<u32>(std::clamp<i64>(s["width"].integer(), 0, 100'000)), 0, 0});
                }
        out->pins.push_back(std::move(p));
    }
    return true;
}

std::vector<int> cell_pins_placed(const std::vector<CellPin>& pins, const std::vector<PinnedCell>& cells) {
    std::vector<int> out(pins.size(), -1);
    std::vector<bool> known(cells.size());
    for (size_t k = 0; k < pins.size(); ++k) {
        for (size_t c = 0; c < cells.size(); ++c) {
            if (cells[c].kind != pins[k].kind || cells[c].code != pins[k].seen) continue;
            const auto away = [&](size_t i) { return std::abs(static_cast<i64>(cells[i].nth) - static_cast<i64>(pins[k].nth)); };
            if (out[k] < 0 || away(c) < away(static_cast<size_t>(out[k]))) out[k] = static_cast<int>(c);
        }
        if (out[k] >= 0) known[static_cast<size_t>(out[k])] = true;
    }
    for (size_t k = 0; k < pins.size(); ++k)
        for (size_t c = 0; c < cells.size() && out[k] < 0; ++c)
            if (!known[c] && cells[c].kind == pins[k].kind && cells[c].nth == pins[k].nth) out[k] = static_cast<int>(c);
    return out;
}

std::vector<PinnedCell> cell_pins_note(const std::vector<NoteRunCell>& cells) {
    std::vector<PinnedCell> out;
    for (const NoteRunCell& c : cells) out.push_back({c.kernel, c.code, c.nth, c.cell.line, c.cell.line + 1, c.cell.end});
    return out;
}

bool cell_said_same(const std::vector<NoteSaid>& a, const std::vector<NoteSaid>& b) {
    return std::ranges::equal(a, b, [](const NoteSaid& x, const NoteSaid& y) { return same(x, y); });
}

std::string cell_pin_page(const PinPage& p) {
    const CellPin& pin = *p.pin;
    std::string out = "# " + std::string(p.cell ? "Cell " + std::to_string(p.cell->nth) : "A cell since deleted") + " of " + md_escape(p.file) + "\n\n";
    const bool alike = p.now && cell_said_same(pin.said, *p.now);
    out += !p.now ? "It has given nothing since it was opened. Pinned " + p.when + ":" : (alike ? "**The same** as pinned " : "**Not the same** as pinned ") + p.when + ".";
    out += "\n\n";
    if (p.cell && p.cell->code != pin.code) out += "## Its code since\n\n" + differing(pin.code, p.cell->code);
    if (!p.now || alike) {
        if (p.now) out += "## Now, and pinned\n\n";
        for (const NoteSaid& s : pin.said) out += one(s, p, true);
    } else {
        // Each beside the one of its kind at its place: text line by line, pictures side by side.
        std::map<int, size_t> next;
        std::vector<bool> paired(pin.said.size());
        std::string pairs, fresh, gone;
        const bool pictures = std::ranges::any_of(*p.now, [](const NoteSaid& s) { return s.kind == NoteSaid::kPicture; });
        for (const NoteSaid& s : *p.now) {
            size_t& at = next[s.kind];
            while (at < pin.said.size() && pin.said[at].kind != s.kind) ++at;
            if (at == pin.said.size()) {
                fresh += one(s, p, false);
                continue;
            }
            const NoteSaid& was = pin.said[at];
            paired[at++] = true;
            if (same(s, was)) pairs += one(s, p, false);
            else if (s.kind == NoteSaid::kPicture) pairs += "![now](<" + p.picture(s.text, false) + ">) ![pinned](<" + p.picture(was.text, true) + ">)\n\n";
            else if (s.kind == NoteSaid::kMarkdown) pairs += "**Now**\n\n" + one(s, p, false) + "**Pinned**\n\n" + one(was, p, true);
            else pairs += differing(was.text, s.text);
        }
        for (size_t k = 0; k < pin.said.size(); ++k)
            if (!paired[k]) gone += one(pin.said[k], p, true);
        if (!pairs.empty()) out += (pictures ? "## Now (+, first), and pinned (-, second)\n\n" : "## Now (+), and pinned (-)\n\n") + pairs;
        if (!fresh.empty()) out += "## Only now\n\n" + fresh;
        if (!gone.empty()) out += "## Only pinned\n\n" + gone;
    }
    out += "---\n\n*";
    if (p.count > 1) out += "Pin " + std::to_string(p.which + 1) + " of " + std::to_string(p.count) + ": Left and Right for the others. ";
    out += "Return goes to the cell, X unpins this.*\n";
    return out;
}

}  // namespace blit
