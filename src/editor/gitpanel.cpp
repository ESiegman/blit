// The side panel's Git tab (gitpanel.hpp): what git says of the folder
// worked in, the tab's rows and keys, and what each action asks of git
// (git.hpp runs it, on a thread of its own). The diff, merge and rebase
// tabs, and the marks in the text, are the app's (appgit.cpp); what the
// tab asks of the rest of blit is GitPanel::Host.
#include "gitpanel.hpp"
#include "jj.hpp"
#include "netlog.hpp"
#include "vcs.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "font.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "wake.hpp"

namespace blit {

using namespace gitui;

namespace {

constexpr size_t kMessageMost = 10000;      // bytes a commit message may have
constexpr u32 kFieldMost = 8;               // rows the message field grows to (then it scrolls)

// The Git tab's rows: the message field, a row for each thing to do, how the
// last command went, and the sections of files, stashes, branches, tags and
// commits.
enum : u8 { kRowMessage, kRowAction, kRowNote, kRowHeader, kRowEntry, kRowBranch, kRowCommit, kRowBlank, kRowStash, kRowTag, kRowTree, kRowModule };
enum : u32 { kSecConflicts, kSecStaged, kSecChanges, kSecStashes, kSecBranches, kSecTags, kSecTrees, kSecModules, kSecHistory, kSecCount };
const char* const kSections[] = {"Conflicts", "Staged", "Changes", "Stashes", "Branches", "Tags", "Worktrees", "Submodules", "History"};
constexpr u32 kStagedBit = 0x80000000u;  // an entry row: the file's staged side
constexpr u32 kFieldTone = 1;            // the panel's tone for a field typed into (see panel_layout)

// Rows Up and Down go to (the message field is reached with Tab).
bool pickable(u8 kind) {
    return kind == kRowAction || kind == kRowEntry || kind == kRowBranch || kind == kRowCommit || kind == kRowStash || kind == kRowTag || kind == kRowTree ||
           kind == kRowModule;
}

// A row that is picked: lit as selected while the list has the keyboard,
// in the quieter tone of the mouse's while it does not.
void light_row(TextBox& box, u32 row, bool focused) {
    if (focused) return box.select_row(row);
    if (row >= box.rows) return;
    for (u32 c = 0; c < box.cols; ++c) box.cells[static_cast<size_t>(row) * box.cols + c] |= kCellHover;
}

// Text in lines of at most `cols` columns, broken between words.
std::vector<std::string> wrapped(std::string_view text, u32 cols) {
    std::vector<std::string> out(1);
    while (!text.empty()) {
        const size_t space = text.find(' ');
        const std::string_view word = text.substr(0, space);
        text = space == std::string_view::npos ? std::string_view{} : text.substr(space + 1);
        if (!out.back().empty() && width_of(out.back()) + 1 + width_of(word) > cols) out.emplace_back();
        if (!out.back().empty()) out.back() += ' ';
        out.back() += fit_text(word, cols);
    }
    return out;
}




// A row of the commit message as the field shows it: its bytes of the
// message, the line of the message it is part of, and the column of that
// line it starts at.
struct MsgRow {
    u32 b0 = 0, b1 = 0;
    u32 line = 0, col = 0;
};

// The message's rows: each of its lines broken, between words where it
// can be, into rows of at most `room` columns. An empty line is a row.
void wrap_message(const std::string& m, u32 room, std::vector<MsgRow>* out) {
    out->clear();
    room = std::max<u32>(room, 1);
    const u8* p = reinterpret_cast<const u8*>(m.data());
    u32 line = 0;
    for (size_t at = 0;;) {
        size_t end = m.find('\n', at);
        if (end == std::string::npos) end = m.size();
        size_t b0 = at;
        u32 col = 0;
        do {
            size_t i = b0, gap = std::string::npos;
            u32 w = 0;
            while (i < end) {
                const Decoded d = decode_utf8(p + i, end - i);
                const u32 cw = cp_width(d.cp);
                if (w + cw > room && i > b0) break;
                w += cw;
                i += d.len;
                if (d.cp == ' ') gap = i;
            }
            if (i < end && gap != std::string::npos && gap > b0) i = gap;  // (after the last space that fits)
            out->push_back({static_cast<u32>(b0), static_cast<u32>(i), line, col});
            col += width_of(std::string_view(m).substr(b0, i - b0));
            b0 = i;
        } while (b0 < end);
        if (end >= m.size()) break;
        at = end + 1;
        ++line;
    }
}

// The row the caret is on: the last that starts at or before it (so at the
// place a line is broken, the row after).
u32 caret_row(const std::vector<MsgRow>& rows, size_t caret) {
    u32 r = 0;
    for (u32 i = 0; i < rows.size(); ++i)
        if (rows[i].b0 <= caret) r = i;
    return r;
}

// A character as UTF-8 (the graph's are all below U+10000).
std::string utf8_of(char32_t c) {
    std::string out;
    if (c < 0x80) out += static_cast<char>(c);
    else if (c < 0x800) out += static_cast<char>(0xC0 | c >> 6), out += static_cast<char>(0x80 | (c & 0x3F));
    else out += static_cast<char>(0xE0 | c >> 12), out += static_cast<char>(0x80 | (c >> 6 & 0x3F)), out += static_cast<char>(0x80 | (c & 0x3F));
    return out;
}

}  // namespace

struct GitPanel::State : GitModel {
    // The Git tab.
    struct Row {
        u8 kind = kRowBlank;
        u32 index = 0;
    };
    struct Word {  // a word in the panel that does something when clicked
        u32 row, c0, c1, action;
    };
    std::vector<Row> rows;
    u64 rows_gen = 0;
    std::vector<Word> words;
    // The row that is picked, and what it is a row of: when git reports
    // again the rows are made again, and the same thing is picked in them.
    // (The message field to start with: it has the keyboard, see `input`.)
    int sel = -1;
    u8 sel_kind = kRowMessage;
    bool sel_staged = false;
    std::string sel_name;
    std::string name_of_row(const Row& r) const {
        const u32 i = r.index & ~kStagedBit;
        if (r.kind == kRowEntry) return i < status.entries.size() ? status.entries[i].path : std::string();
        if (r.kind == kRowBranch) return i < branches.size() ? branches[i].name : std::string();
        if (r.kind == kRowCommit) return i < log.size() ? log[i].hash : std::string();
        if (r.kind == kRowStash) return i < stashes.size() ? stashes[i].name : std::string();
        if (r.kind == kRowTag) return i < tags.size() ? tags[i] : std::string();
        if (r.kind == kRowTree) return i < worktrees.size() ? worktrees[i].path : std::string();
        if (r.kind == kRowModule) return i < submodules.size() ? submodules[i].path : std::string();
        if (r.kind == kRowAction) return std::to_string(r.index);
        return {};
    }
    void pick(int i) {
        sel = i;
        sel_kind = kRowBlank;
        sel_name.clear();
        if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
        sel_kind = rows[static_cast<size_t>(i)].kind;
        sel_staged = rows[static_cast<size_t>(i)].index & kStagedBit;
        sel_name = name_of_row(rows[static_cast<size_t>(i)]);
    }
    // The first row of this kind (and index: an action's, a section's), or -1.
    int first(u8 kind, u32 index) const {
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].kind == kind && rows[i].index == index) return static_cast<int>(i);
        return -1;
    }
    u32 top = 0, body_rows = 0;
    u32 foot_row = 0;  // the panel's row the keys for what is picked are on (the last)
    // Sections folded away. Tags to start with: a repository may have hundreds.
    bool fold[kSecCount] = {false, false, false, false, false, true, false, false, false};
    // What has the keyboard while the tab does: 0 the list, 1 the commit
    // message (to start with), 2 a new branch's name, 3 a new tag's.
    u8 input = 1;
    std::string message, branch_name, tag_name;
    // The message git wrote that the field was given while a merge, a
    // cherry-pick or a rebase stopped ("": none): taken away again with
    // the field still as it was given when they end without a commit.
    std::string given;
    std::string noticed;  // what the last status had to say of how it was read (said once)
    // The message: where the next letter goes, its rows as the field shows
    // them (broken at `wrap` columns), and which of them are on show.
    size_t caret = 0;
    std::vector<MsgRow> segs;
    u32 wrap = 0, field_most = kFieldMost, field_top = 0, field_rows = 1;
    std::string pushed_to;            // the remote the last push of a branch that followed none went to
    std::vector<std::string> forced;  // the last force push's arguments (again without --force-if-includes, for a git without it)
    size_t more_asked = ~size_t{0};   // History's length when more of it was last asked for (once for each)
};

namespace {

// The remote a branch that follows none is pushed to: remote.pushDefault,
// the only remote, or origin; "" when there are several and none of those
// (which, is asked), or none at all.
std::string push_remote(const GitStatus& st) {
    const auto has = [&](const std::string& r) { return std::ranges::find(st.remotes, r) != st.remotes.end(); };
    if (!st.push_default.empty() && has(st.push_default)) return st.push_default;
    if (st.remotes.size() == 1) return st.remotes[0];
    if (has("origin") || (st.remotes.empty() && !st.origin.empty())) return "origin";
    return {};
}

// A push the server turned down because its branch has commits this one
// has not (not fast-forward), as git says it.
bool pushed_rejected(const std::string& text) {
    if (text.find("(stale info)") != std::string::npos) return false;  // (a lease that failed: not offered again)
    return text.find("[rejected]") != std::string::npos && (text.find("non-fast-forward") != std::string::npos || text.find("fetch first") != std::string::npos);
}

// What git said, without the blank lines and spaces around it.
std::string git_trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

// A commit's sign in History's lanes.
const char* commit_sign(VcsKind kind, u8 marks) {
    if (kind == VcsKind::kGit) return "\xE2\x97\x8F";  // ●
    return marks & GitCommit::kWorking ? "@" : marks & GitCommit::kImmutable ? "\xE2\x97\x86" : "\xE2\x97\x8B";  // ◆ ○
}

// How the last git command went, on the Git tab's rows: wrapped to its
// width, four rows at most; where git said more than that, the last says
// how to see all of it.
std::vector<std::string> note_lines(const std::string& note, const std::string& said, u32 wrap) {
    if (note.empty()) return {};
    const u32 cols = wrap ? wrap : 40;
    std::vector<std::string> lines = wrap_words(note, cols);
    const bool more = lines.size() > 4 || !said.empty();
    if (lines.size() > 4) lines.resize(4);
    if (more) {
        const std::string tail = "\xE2\x80\xA6 Enter: all git said";
        if (width_of(lines.back()) + width_of(tail) + 1 <= cols) lines.back() += " " + tail;
        else lines.push_back(tail.substr(4));
    }
    return lines;
}

}  // namespace

GitPanel::GitPanel(Host& host, Git& git, u64& gen) : host_(host), git_(git), gen_(gen), s_(std::make_unique<State>()) {}
GitPanel::~GitPanel() = default;

GitModel& GitPanel::model() { return *s_; }
const GitModel& GitPanel::model() const { return *s_; }

// A status git has finished: the model, and the History's lanes. Whether
// its HEAD or its root moved (another commit to compare with).
bool GitPanel::take_status(Git::Result& r) {
    State& g = *s_;
    if (!r.ok) {
        g.note = first_line(r.text);
        g.note_bad = true;
        g.said = git_trim(r.text) != g.note ? git_trim(r.text) : std::string();
        return false;
    }
    g.known = true;
    const bool moved = r.status.head != g.status.head || r.status.root != g.status.root || r.status.change.parents != g.status.change.parents;
    // (Another repository: the message typed for the last one, and what it
    // said, are not this one's.)
    if (!g.status.root.empty() && r.status.root != g.status.root) {
        g.message.clear();
        g.given.clear();
        g.caret = 0;
        g.field_top = 0;
        g.note.clear();
        g.note_bad = false;
        g.said.clear();
        wrap_message(g.message, g.wrap ? g.wrap : 40, &g.segs);
    }
    g.status = std::move(r.status);
    // (How it was read, where there is something to say of it: once.)
    if (g.status.notice != g.noticed) {
        g.noticed = g.status.notice;
        if (!g.noticed.empty()) g.note = first_line(g.noticed), g.note_bad = false, g.said = g.noticed != g.note ? g.noticed : std::string();
    }
    // A merge, a cherry-pick, a revert or a rebase that stopped: the message git
    // wrote for its commit in the field, if the field is empty; when it is
    // over without a commit (abandoned), out again if it was not changed.
    // Jujutsu's change has its message all along: the field has it, until
    // something else is typed there.
    const bool stopped = g.status.halfway();
    if (g.status.kind == VcsKind::kJj) {
        const std::string& has = g.status.change.description;
        const bool untouched = g.message == g.given || g.message == has;
        if (has != g.given && (untouched || g.message.empty())) set_message(has);
        if (untouched || g.message == has) g.given = has;
    } else if (stopped && g.message == g.given && g.status.merge_msg != g.given && !g.status.merge_msg.empty()) {  // (or it went on, and stopped at another commit)
        g.message = g.given = g.status.merge_msg;
        g.caret = g.message.size();
        g.field_top = 0;
        wrap_message(g.message, g.wrap ? g.wrap : 40, &g.segs);
    } else if (!stopped && !g.given.empty()) {
        if (g.message == g.given) {
            g.message.clear();
            g.caret = 0;
            g.field_top = 0;
            wrap_message(g.message, g.wrap ? g.wrap : 40, &g.segs);
        }
        g.given.clear();
    }
    g.branches = std::move(r.branches);
    // A branch with no commit yet (a new repository's) is none git lists,
    // but it is where you are: shown, as checked out.
    if (!g.status.branch.empty() && g.status.head.empty() && std::ranges::none_of(g.branches, [](const GitBranch& b) { return b.current; }))
        g.branches.insert(g.branches.begin(), GitBranch{g.status.branch, true, false});
    g.log = std::move(r.log);
    g.log_more = r.log_more;
    g.log_of = std::move(r.log_of);
    g.log_find = std::move(r.log_find);
    g.graph = g.log_find.empty() ? graph_lanes(g.log) : std::vector<GitGraphRow>{};
    g.tags = std::move(r.tags);
    g.stashes = std::move(r.stashes);
    g.worktrees = std::move(r.worktrees);
    g.submodules = std::move(r.submodules);
    // (A file Ignore added to .gitignore that git still lists: the line did not leave it out, said.)
    if (!g.ignoring.empty()) {
        const std::string name = std::exchange(g.ignoring, {});
        if (std::ranges::any_of(g.status.entries, [&](const GitEntry& e) { return e.path == name && e.index == '?'; })) {
            g.note = name + " is in .gitignore, but git still lists it (a line of .gitignore, or of .git/info/exclude, with ! puts it back)";
            g.note_bad = true;
        }
    }
    return moved;
}

// An action git has finished: how it went, said; a commit's message
// cleared. The worktree New worktree made, to open ("": none).
std::string GitPanel::take_action(Git::Result& r) {
    State& g = *s_;
    g.note = r.ok ? r.label + ": done" : r.label + ": " + why_failed(r.text);
    if (r.ok && !r.text.empty() && r.text.size() < 120 && r.text.find('\n') == std::string::npos) g.note = r.label == "Undo" || r.label == "Redo" ? r.text : r.label + ": " + first_line(r.text);
    // (jj finishes a rebase or a squash whatever conflicts it made: said.)
    if (const size_t at = r.text.find("New conflicts appeared in "); r.ok && at != std::string::npos) {
        std::string line = first_line(r.text.substr(at));
        while (line.ends_with(':')) line.pop_back();
        g.note = r.label + ": done. " + line + " (Undo takes it back)";
    }
    g.note_bad = !r.ok;
    g.said.clear();
    if (!r.ok) {
        std::fprintf(stderr, "blit: git %s: %s\n", r.label.c_str(), r.text.c_str());
        // (Why, in full on the note's rows; and where git said more than
        // that, all of it a click or Enter away.)
        const std::string all = git_trim(r.text);
        if (!all.empty() && r.label + ": " + all != g.note) g.said = r.label + ": " + all;
    }
    // What git turned down, offered again the way that does it (in this repository).
    auto offer = [this](const std::string& question, const char* how, std::vector<std::string> args, const char* label) {
        host_.choose_item(question, {how, "Leave it"}, [this, root = s_->status.root, args = std::move(args), label](int i) {
            if (i != 0 || s_->status.root != root) return;
            s_->busy = label;
            s_->note.clear();
            git_.run(args, label);
        });
    };
    // A push the server turned down because the branch there has commits
    // this one does not (after an amend, a fixup or a rebase here, which
    // made them again): said in words, and a force push offered, with a
    // lease (it stops if the server has commits not fetched here) and
    // only if what was fetched of it is in this branch's history
    // (--force-if-includes). An older git without that option: with the lease alone.
    if (!r.ok && r.label == "Push" && pushed_rejected(r.text)) {
        const std::string there = g.status.upstream.empty() ? (g.pushed_to.empty() ? std::string("the server") : g.pushed_to) : g.status.upstream;
        g.note = "Push: " + there + " has commits this branch does not (it was amended or rebased here, or someone pushed)";
        g.note_bad = true;
        host_.choose_item("Push turned down: " + there + " has commits this branch does not",
                          {"Force push (with lease): replace " + there + " with this branch", "Pull first (their commits into this branch)", "Leave it"}, [this](int i) {
                              if (i == 0) git_do(kActForcePush, "asked");
                              else if (i == 1) git_do(kActPull);
                          });
    }
    if (!r.ok && r.label == "Force push" && r.text.find("force-if-includes") != std::string::npos) {
        s_->busy = "Force push";
        s_->note.clear();
        std::vector<std::string> args = s_->forced;
        std::erase(args, std::string("--force-if-includes"));
        git_.run(std::move(args), "Force push");
    }
    // A merge stopped by changes not committed in the files it changes: said
    // in words, and offered again with git's --autostash (the changes
    // stashed, the merge made, the changes put back), in place of git's
    // "Please commit your changes or stash them before you merge".
    if (!r.ok && r.label == "Merge" && !g.merging.empty() &&
        (r.text.find("would be overwritten by merge") != std::string::npos || r.text.find("commit your changes or stash them") != std::string::npos)) {
        g.note = "Merge: changes not committed are in the way of " + g.merging + "'s";
        g.note_bad = true;
        offer("Uncommitted changes in the way", "Stash them, merge, then put them back", {"merge", "--no-edit", "--autostash", g.merging}, "Merge");
    }
    // (The same for a rebase: "error: cannot rebase: You have unstaged changes.")
    const std::string onto = r.label == "Rebase" ? std::exchange(g.rebasing, {}) : std::string();
    if (!r.ok && !onto.empty() && r.text.find("cannot rebase: ") != std::string::npos &&
        (r.text.find("You have unstaged changes") != std::string::npos || r.text.find("index contains uncommitted changes") != std::string::npos)) {
        g.note = "Rebase: changes not committed are in the way";
        g.note_bad = true;
        offer("Uncommitted changes in the way", "Stash them, rebase, then put them back", {"rebase", "--autostash", onto}, "Rebase");
    }
    // A merge's commit, which has two sides: offered again, keeping the branch it was made on.
    const std::string merge = r.label == "Revert" ? std::exchange(g.reverted, {}) : std::string();
    if (!r.ok && !merge.empty() && r.text.find("is a merge but no -m option was given") != std::string::npos) {
        g.note = "Revert: " + vcs_short(merge) + " is a merge";
        g.note_bad = true;
        offer("A merge: " + vcs_short(merge), "Take back what it merged into the branch it was made on", {"revert", "--no-edit", "-m", "1", merge}, "Revert");
    }
    // A branch git would not delete, as its commits are not merged: offered again with -D.
    const std::string gone = r.label == "Delete branch" ? std::exchange(g.deleting, {}) : std::string();
    if (!r.ok && !gone.empty() && r.text.find("not fully merged") != std::string::npos) {
        g.note = "Delete branch: " + gone + " has commits that are not merged";
        g.note_bad = true;
        offer("Not merged: " + gone, "Delete it anyway: no branch here has its commits then", {"branch", "-D", gone}, "Delete branch");
    }
    if (r.label == "Bisect" || r.label == "Good" || r.label == "Bad" || r.label == "Skip" || r.label == "Bisect run") {
        // What git said of the bisect: what is left; and once the first bad
        // commit is found, it, in its commit's tab.
        // ("HASH is the first bad commit"; newer gits quote the word, "'bad'".)
        size_t found = r.text.find(" is the first bad commit");
        if (found == std::string::npos) found = r.text.find(" is the first 'bad' commit");
        if (found != std::string::npos) {
            const size_t start = r.text.rfind('\n', found) + 1;  // (npos + 1: from the start)
            const std::string hash = r.text.substr(start, found - start);
            const std::string short_hash = hash.substr(0, std::max<size_t>(7, g.status.head.size()));
            g.note = "First bad commit: " + short_hash;
            g.note_bad = false;
            if (!hash.empty()) host_.open_view({"show", "--stat", "--patch", "--no-ext-diff", hash}, "First bad: " + short_hash, kViewOther, {});
        } else if (r.ok && !r.text.empty()) {
            std::string line;
            for (size_t at = 0; at < r.text.size() && line.empty();) {  // (git bisect run: the last thing it said)
                size_t nl = r.text.find('\n', at);
                if (nl == std::string::npos) nl = r.text.size();
                if (r.text.compare(at, 10, "Bisecting:") == 0) line = r.text.substr(at, nl - at);
                at = nl + 1;
            }
            g.note = line.empty() ? r.label + ": " + first_line(r.text) : line;
        }
    }
    if (r.ok && (r.label == "Commit" || r.label == "Amend" || r.label == "Stash with the message")) {
        g.given.clear();
        set_message({});
        g.caret = 0;
        g.field_rows = 1;
    }
    if (r.ok && r.label == "Describe") g.given = g.message;  // (what the change has now: another's takes its place)
    if (r.label == "New worktree" && !g.new_tree.empty()) {  // made: opened as another tree is (kActOpenTree)
        const std::string tree = std::exchange(g.new_tree, {});
        if (r.ok) return tree;
    }
    return {};
}

bool GitPanel::scanning() const { return s_->scanning; }

bool GitPanel::take_busy(const std::string& busy) {
    if (busy == s_->busy) return false;
    s_->busy = busy;
    return true;
}

const Vcs& GitPanel::vcs() const { return vcs_of(s_->status.kind); }

// The message field's words, and the caret after them.
void GitPanel::set_message(const std::string& text) {
    State& g = *s_;
    g.message = text;
    g.caret = g.message.size();
    g.field_top = 0;
    wrap_message(g.message, g.wrap ? g.wrap : 40, &g.segs);
}

void GitPanel::ask_message(const std::string& note) {
    State& g = *s_;
    host_.show_git();
    g.input = 1;
    g.pick(g.first(kRowMessage, 0));
    g.top = 0;
    g.note = note;
    g.note_bad = false;
}

VcsAsk GitPanel::asked(u32 action, const std::string& arg) const {
    const State& g = *s_;
    VcsAsk ask;
    ask.message = g.message;
    // Where tags go: the server the branch follows, or else origin.
    const std::string& up = g.status.upstream;
    ask.server = g.status.kind == VcsKind::kJj ? (up.find('@') != std::string::npos ? up.substr(up.rfind('@') + 1) : push_remote(g.status))
                 : up.find('/') != std::string::npos ? up.substr(0, up.find('/')) : "origin";
    if (!arg.empty()) {
        ask.of = VcsAsk::kNamed;
        ask.name = arg;
        for (const GitEntry& e : g.status.entries)
            if (e.path == arg) ask.entry = &e;
        for (const GitBranch& b : g.branches)
            if (b.name == arg) ask.remote_branch = b.remote;
        return ask;
    }
    const State::Row* row = g.sel >= 0 && static_cast<size_t>(g.sel) < g.rows.size() ? &g.rows[static_cast<size_t>(g.sel)] : nullptr;
    const u32 i = row ? row->index & ~kStagedBit : 0;
    switch (row ? row->kind : static_cast<u8>(kRowBlank)) {
        case kRowEntry: ask.of = VcsAsk::kFile, ask.entry = &g.status.entries[i]; break;
        case kRowBranch: ask.of = VcsAsk::kBranch, ask.remote_branch = g.branches[i].remote; break;
        case kRowCommit: ask.of = VcsAsk::kCommit, ask.commit = &g.log[i]; break;
        case kRowStash: ask.of = VcsAsk::kStash; break;
        case kRowTag: ask.of = VcsAsk::kTag; break;
        case kRowTree: ask.of = VcsAsk::kTree; break;
        case kRowModule: ask.of = VcsAsk::kModule; break;
        default: break;
    }
    if (ask.of != VcsAsk::kNothing) ask.name = g.name_of_row(*row);
    // (Of a stash: the one named, the one picked, or the latest.)
    if ((action == kActPop || action == kActApply || action == kActDrop || action == kActShowStash) && ask.of != VcsAsk::kStash) {
        ask.of = VcsAsk::kStash;
        ask.name = g.stashes.empty() ? std::string() : g.stashes[0].name;
    }
    return ask;
}

bool GitPanel::take_step(u32 action, VcsStep step) {
    State& g = *s_;
    if (!step.handled) return false;
    if (!step.note.empty()) {
        g.note = step.note;
        g.note_bad = step.bad;
        g.said.clear();
    }
    if (step.args.empty() || (!step.ask.empty() && !host_.confirm(step.ask, step.yes.c_str()))) return true;
    if (!step.net.empty()) net_log(step.net, g.status.root);
    if (step.switches) g.switching_ns = now_ns();  // (the working set of the branch comes back without asking: appworkset.cpp)
    if (action == kActNewBranch || action == kActNewTag) g.input = 0;
    g.busy = step.label;
    g.note.clear();
    git_.run(std::move(step.args), step.label, std::move(step.input));
    return true;
}

// The changes are read and looked at on a worker (a lockfile or a minified
// bundle is megabytes of them), and the commit made, or asked about, when
// they have been (git.secret_scan).
void GitPanel::secrets_then(bool staged, const std::string& not_done, std::function<void()> go) {
    State& g = *s_;
    if (g.scanning) {
        g.note = "Still looking for secrets in the last commit's changes";
        g.note_bad = false;
        return;
    }
    const std::string root = g.status.root;
    const bool looking = host_.secret_in_commit(root, vcs(), staged, [this, root, not_done, go](const std::string& secret, const std::string& unread) {
        State& h = *s_;
        h.scanning = false;
        if (h.note.starts_with("Looking for secrets")) h.note.clear();
        ++gen_;
        host_.redraw();
        if (h.status.root != root) return;  // (another repository since: this commit is not its)
        if (!unread.empty() && !host_.confirm("The changes could not be looked at for secrets: " + unread + ". Commit them anyway?", "Commit")) {
            h.note = not_done + ": the changes could not be looked at for secrets (" + unread + ")";
            h.note_bad = true;
            return;
        }
        if (!secret.empty() && !host_.confirm("This commit has what looks like a secret: " + secret + ". Commit it anyway?", "Commit")) {
            h.note = not_done + ": " + secret + (vcs().staging() ? " (unstage it, or move it out of the code)" : " (move it out of the code)");
            h.note_bad = true;
            return;
        }
        go();
    });
    if (!looking) return go();
    g.scanning = true;
    g.note = "Looking for secrets in the changes\xE2\x80\xA6";
    g.note_bad = false;
    host_.redraw();
}

void GitPanel::git_do(u32 action, const std::string& arg) {
    State& g = *s_;
    if (!host_.git_on()) return;
    if (action == kActInit && !g.status.repo && g.known && !g.dir.empty()) {
        // As a new project's is made: in the build's output terminal, after
        // which the folder is looked at again (build_ended).
        host_.init_repo(g.dir);
        return;
    }
    if (action == kActLook) {
        if (g.status.repo) {
            git_.refresh(Git::kRefreshAll);
        } else if (!g.dir.empty()) {  // (the same folder: pointed away and back, so that it is looked at afresh)
            git_.open({});
            git_.open(g.dir);
        }
        ++gen_;
        host_.redraw();
        return;
    }
    if (!g.status.repo) return;
    // What the action is about: its argument, or the row picked in the Git
    // tab (when that is a row of the kind the action is for).
    const State::Row* row = g.sel >= 0 && static_cast<size_t>(g.sel) < g.rows.size() ? &g.rows[static_cast<size_t>(g.sel)] : nullptr;
    const u8 kind = row ? row->kind : static_cast<u8>(kRowBlank);
    const GitEntry* entry = nullptr;
    bool staged_side = false;
    std::string name = arg;
    if (!arg.empty()) {
        for (const GitEntry& e : g.status.entries)
            if (e.path == arg) entry = &e;
    } else if (row && row->kind == kRowEntry) {
        entry = &g.status.entries[row->index & ~kStagedBit];
        staged_side = row->index & kStagedBit;
        name = entry->path;
    } else if (row && (row->kind == kRowBranch || row->kind == kRowCommit || row->kind == kRowStash || row->kind == kRowTag || row->kind == kRowTree ||
                       row->kind == kRowModule)) {
        name = g.name_of_row(*row);
    }
    auto run = [&](std::vector<std::string> args, const char* label, std::string input = {}) {
        g.busy = label;
        g.note.clear();
        git_.run(std::move(args), label, std::move(input));
    };
    // What the version control program does by itself, in its own words
    // (vcs.hpp); the rest, here.
    const VcsAsk ask = asked(action, arg);
    if (action == kActMerge) g.merging = ask.name;
    if (action == kActRebase) g.rebasing = ask.name;
    if (action == kActRevert) g.reverted = ask.name;
    if (action == kActDeleteBranch) g.deleting = ask.name;
    if (take_step(action, vcs().step(action, ask, g.status))) {
        ++gen_;
        host_.redraw();
        return;
    }
    // The stash an action is about: the one named, the one picked, or the latest.
    auto stash = [&] { return !arg.empty() ? arg : kind == kRowStash ? name : g.stashes.empty() ? std::string() : g.stashes[0].name; };
    auto of_kind = [&](u8 k) { return !arg.empty() || kind == k ? name : std::string(); };
    const std::string full = g.status.root + "/" + name;
    switch (action) {
        case kActCommit: {
            std::string text = arg.empty() ? g.message : arg;
            while (!text.empty() && (text.back() == ' ' || text.back() == '\n' || text.back() == '\t' || text.back() == '\r')) text.pop_back();
            if (text.empty()) {  // it needs saying what the commit is: the message field, in view
                ask_message("Type a message for the commit, then " + key_words("Cmd+Enter"));
                break;
            }
            VcsStep commit = vcs().commit(text, g.status);
            if (commit.args.empty()) {
                take_step(action, std::move(commit));
                break;
            }
            // (The keyboard stays where it was: in the field, for the next message.)
            const bool any_staged = std::ranges::any_of(g.status.entries, [](const GitEntry& e) { return e.staged(); });
            secrets_then(any_staged, "Not committed", [this, commit]() mutable { take_step(kActCommit, std::move(commit)); });
            break;
        }
        case kActCopyName: {
            const std::string what = of_kind(kind == kRowBranch ? kRowBranch : kRowCommit);
            if (what.empty()) break;
            // (A commit of Git's by its whole hash; a change by the id its row has.)
            const auto c = std::ranges::find_if(g.log, [&](const GitCommit& x) { return x.hash == what; });
            const bool whole = (!arg.empty() || kind == kRowCommit) && g.status.kind == VcsKind::kGit && c != g.log.end() && !c->full.empty();
            const std::string text = whole ? c->full : what;
            host_.copy(text);
            g.note = "Copied " + text;
            g.note_bad = false;
            g.said.clear();
            break;
        }
        case kActDescribe: ask_message("Type what the change does, then Describe the change"); break;
        case kActAmend: {
            // The last commit made again: with what is staged, and the
            // field's words as its message, or its own if the field is
            // empty. Nothing staged and no words: the last message put in
            // the field to change first. A commit already on the branch it
            // follows is asked about (pushing it again takes --force).
            if (g.status.head.empty()) {
                g.note = "No commit yet to amend";
                g.note_bad = true;
                break;
            }
            std::string text = arg.empty() ? g.message : arg;
            while (!text.empty() && (text.back() == ' ' || text.back() == '\n' || text.back() == '\t' || text.back() == '\r')) text.pop_back();
            bool any_staged = false;
            for (const GitEntry& e : g.status.entries) any_staged |= e.staged();
            if (text.empty() && !any_staged) {
                set_message(g.status.head_message);
                ask_message("The last commit's message: change it, then Amend again");
                break;
            }
            if (!g.status.upstream.empty() && g.status.ahead == 0 &&
                !host_.confirm("The last commit is on " + g.status.upstream + " already. Amend it anyway? (Pushing it again then needs --force: Push offers a force push with a lease.)", "Amend"))
                break;
            auto amend = [this, text] {
                s_->busy = "Amend";
                s_->note.clear();
                if (text.empty()) git_.run({"commit", "-q", "--amend", "--no-edit"}, "Amend");
                else git_.run({"commit", "-q", "--amend", "-F", "-"}, "Amend", text + "\n");
            };
            if (any_staged) secrets_then(true, "Not amended", std::move(amend));
            else amend();  // (the message alone)
            break;
        }
        // A bisect: started (with the commits named, the bad one first),
        // the commit picked in History marked (else the one checked out,
        // which git moves on to the next to try), run by a command, ended.
        case kActBisectStart: {
            std::vector<std::string> args = {"bisect", "start"};
            for (size_t at = 0; at < arg.size();) {
                size_t sp = arg.find(' ', at);
                if (sp == std::string::npos) sp = arg.size();
                if (sp > at) args.push_back(arg.substr(at, sp - at));
                at = sp + 1;
            }
            run(std::move(args), "Bisect");
            break;
        }
        case kActBisectGood:
        case kActBisectBad:
        case kActBisectSkip: {
            const char* verb = action == kActBisectGood ? "good" : action == kActBisectBad ? "bad" : "skip";
            const char* label = action == kActBisectGood ? "Good" : action == kActBisectBad ? "Bad" : "Skip";
            if (!g.status.bisect.on) {  // (not started: started with it; good, against what is checked out)
                const std::string commit = of_kind(kRowCommit);
                if (action == kActBisectSkip || commit.empty()) break;
                if (commit == "HEAD" && action == kActBisectGood) {  // (good, of the one checked out, with no bad one yet: against what?)
                    g.note = "Mark the bad commit first: b on it in History, or this command on one that is bad";
                    g.note_bad = false;
                    break;
                }
                run(action == kActBisectBad ? std::vector<std::string>{"bisect", "start", commit} : std::vector<std::string>{"bisect", "start", "HEAD", commit}, "Bisect");
                break;
            }
            std::vector<std::string> args = {"bisect", verb};
            if (const std::string commit = of_kind(kRowCommit); !commit.empty()) args.push_back(commit);
            run(std::move(args), label);
            break;
        }
        case kActBisectRun:
            if (!g.status.bisect.on || g.status.bisect.good.empty() || g.status.bisect.bad.empty()) {
                // (Run needs both ends: a run with neither said only "Bisect run:" in red.)
                g.note = !g.status.bisect.on ? "Start a bisect first: b on the bad commit in History, g on a good one"
                         : g.status.bisect.bad.empty() ? "Mark a bad commit first (b in History, or the commit checked out is bad)"
                                                    : "Mark a good commit first (g in History on one that worked)";
                g.note_bad = false;
            } else if (arg.empty()) {
                host_.bisect_pick();
            } else {
                run({"bisect", "run", "sh", "-c", arg}, "Bisect run");
            }
            break;
        case kActPush:
        case kActForcePush: {
            // A branch that follows nothing yet is published under its own
            // name, on remote.pushDefault, the one remote, or origin (else
            // which is asked).
            const bool force = action == kActForcePush;
            std::string remote = arg != "asked" ? arg : std::string();
            if (g.status.upstream.empty() && remote.empty()) {
                remote = push_remote(g.status);
                if (remote.empty() && g.status.remotes.size() > 1) {
                    host_.choose_item(force ? "Force push to which remote" : "Push to which remote", g.status.remotes, [this, action, remotes = g.status.remotes](int i) {
                        if (i >= 0 && static_cast<size_t>(i) < remotes.size()) git_do(action, remotes[static_cast<size_t>(i)]);
                    });
                    break;
                }
                if (remote.empty()) {
                    g.note = std::string("No remote to push to: ") + (vcs().kind() == VcsKind::kJj ? "jj git remote add NAME URL adds one" : "git remote add NAME URL adds one");
                    g.note_bad = true;
                    break;
                }
            }
            VcsStep push = vcs().push(remote, force, g.status);
            if (force) {  // (asked first, unless it was just offered for a push turned down)
                const std::string there = g.status.upstream.empty() ? remote : g.status.upstream;
                const std::string what = g.status.branch.empty() ? std::string("HEAD") : g.status.branch;
                if (arg != "asked") {
                    push.ask = "Force push " + what + " to " + there + "? What " + there + " has is replaced by this branch; it stops if the server has commits not fetched here.";
                    push.yes = "Force Push";
                }
                g.forced = push.args;
            }
            g.pushed_to = remote;
            take_step(action, std::move(push));
            break;
        }
        case kActCancel: git_.cancel(); break;
        case kActIgnore: {
            // (Jujutsu has a new file in the change by itself: it is taken out of it again.)
            const bool taken = entry && vcs().kind() == VcsKind::kJj && entry->work == 'A' && entry->index != '?';
            if (!entry || (entry->index != '?' && !taken)) break;
            const std::string file = g.status.root + "/.gitignore";
            std::string text, err;
            fs_read(file, &text, 4u << 20);
            if (!text.empty() && text.back() != '\n') text += '\n';
            const std::string line = gitignore_line(name);  // (from the top: this one, not every file of the name, its wildcards escaped)
            if (line.empty()) {
                g.note = "A name with a line break in it cannot go into .gitignore";
                g.note_bad = true;
                break;
            }
            text += line + "\n";
            if (!fs_write(file, text, &err)) {
                g.note = "Could not write .gitignore: " + err;
                g.note_bad = true;
                break;
            }
            g.note = name + " added to .gitignore";
            g.note_bad = false;
            g.ignoring = name;  // (checked in the status this asks for)
            if (taken) run({"jj", "file", "untrack", jj_file(name)}, "Ignore");
            git_.refresh(Git::kRefreshIgnored);
            break;
        }
        case kActOpenFile:
            if (!name.empty()) host_.open_path(full.c_str());
            break;
        case kActOpenDiff:
            if (!entry) break;
            if (entry->conflict) {  // its three versions, to merge
                host_.merge_open(full);
            } else if (entry->index == '?') {  // nothing to compare with: the file itself
                host_.open_path(full.c_str());
            } else {
                const bool cached = arg.empty() ? staged_side : !entry->unstaged();
                host_.open_view(vcs().file_diff(name, cached), std::string(name_of(name)) + (cached ? " (staged)" : " (changes)"), cached ? kViewStaged : kViewChanges, name);
            }
            break;
        case kActNewBranch:
        case kActNewTag: {
            const bool tag = action == kActNewTag;  // (its name, typed in its row)
            host_.show_git();
            g.input = tag ? 3 : 2;
            (tag ? g.tag_name : g.branch_name).clear();
            g.pick(g.first(kRowAction, action));
            g.top = 0;
            break;
        }
        case kActShowCommit:
            if (!name.empty()) host_.open_view(vcs().show(name), name, kViewOther, {});
            break;
        case kActBrowse:
            if (!name.empty()) host_.browse(name);
            break;
        case kActBlame:
            host_.blame_toggle();
            break;
        case kActRefresh: git_.refresh(Git::kRefreshAll); break;  // (by hand: everything read afresh)
        case kActMoreHistory:
            g.more_asked = g.log.size();
            git_.log_more();
            break;
        // Stashes: what has changed put away (files git does not know stay),
        // and brought back. One that does not go back cleanly leaves its
        // conflicts, as a merge does, and is kept.
        case kActStash: {  // (with the message field's words, if any: the stash's own name, not "WIP on main")
            std::string m = g.message;
            while (!m.empty() && (m.back() == ' ' || m.back() == '\n' || m.back() == '\t' || m.back() == '\r')) m.pop_back();
            if (m.find_first_not_of(" \t\n\r") != std::string::npos) {
                run({"stash", "push", "-q", "-m", m}, "Stash with the message");
            } else {
                run({"stash", "push", "-q"}, "Stash");
            }
            break;
        }
        case kActStashAll:  // (the files git does not know yet too: everything put away, to try something)
        case kActStashKeep: {  // (what is staged stays staged, and in the files: to test it alone before committing it)
            std::vector<std::string> args = {"stash", "push", "-q", action == kActStashAll ? "--include-untracked" : "--keep-index"};
            std::string m = g.message;
            while (!m.empty() && (m.back() == ' ' || m.back() == '\n' || m.back() == '\t' || m.back() == '\r')) m.pop_back();
            if (m.find_first_not_of(" \t\n\r") != std::string::npos) args.insert(args.end(), {"-m", m});
            run(std::move(args), action == kActStashAll ? "Stash with new files" : "Stash, keeping the staged");
            break;
        }
        case kActShowStash: {
            const std::string which = stash();
            if (!which.empty()) host_.open_view(vcs().show_stash(which), which, kViewOther, {});
            break;
        }
        case kActShowTag: {
            const std::string tag = of_kind(kRowTag);
            if (!tag.empty()) host_.open_view(vcs().show(tag), tag, kViewOther, {});
            break;
        }
        case kActHistory: {
            // The picked branch's commits in History; that branch again (or
            // the one checked out), the checked out one's.
            std::string branch = of_kind(kRowBranch);
            if (branch == g.log_of || (vcs().staging() && row && arg.empty() && kind == kRowBranch && g.branches[row->index].current)) branch.clear();
            g.log_of = branch;
            git_.log_of(branch);
            break;
        }
        case kActStageHere: host_.stage_here(true); break;
        case kActUnstageHere: host_.stage_here(false); break;
        case kActOpenTree: {  // a working tree (not this one), or a submodule (one checked out), as the folder worked in
            std::string dir;
            if (kind == kRowTree && row->index > 0) dir = name;
            else if (kind == kRowModule) {
                const GitSubmodule& m = g.submodules[row->index];
                if (m.state == '-') {
                    g.note = m.path + " is not checked out: u updates the submodules";
                    g.note_bad = true;
                    break;
                }
                dir = g.status.root + "/" + m.path;
            } else if (!arg.empty()) {
                dir = arg.starts_with('/') ? arg : g.status.root + "/" + arg;
            }
            while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
            bool tree = false;  // (another working tree: as a folder is opened, its files in place of this one's)
            for (size_t i = 1; i < g.worktrees.size(); ++i) tree = tree || g.worktrees[i].path == dir;
            // (Git there names its trees without the host: the folder opened is that host's.)
            if (std::string host, there; tree && split_remote(g.status.root, &host, &there)) dir = remote_path(host, dir);
            if (tree) host_.worktree_open(dir, std::string(g.status.root));
            else if (!dir.empty()) host_.set_workdir(dir);
            break;
        }
        case kActNewTree: {  // beside the repository, named after it and the branch; the branch made if there is none
            if (arg.empty()) break;
            std::string leaf = std::string(name_of(g.status.root)) + "-" + arg;
            std::ranges::replace(leaf, '/', '-');
            const std::string where = parent_of(g.status.root) + "/" + leaf;
            // (On another machine git there is given the path there, without the host.)
            std::string host, there = where;
            split_remote(where, &host, &there);
            const bool have = std::ranges::any_of(g.branches, [&](const GitBranch& b) { return !b.remote && b.name == arg; });
            if (have) run({"worktree", "add", there, arg}, "New worktree");
            else run({"worktree", "add", "-b", arg, there}, "New worktree");
            g.new_tree = where;
            break;
        }
        case kActRemoveTree: {
            if (kind != kRowTree || row->index == 0) break;
            if (host_.confirm("Remove the worktree at " + name + "? (Its branch stays.)", "Remove")) run({"worktree", "remove", name}, "Remove worktree");
            break;
        }
        default: break;
    }
    ++gen_;
    host_.redraw();
}
// The message field's rows, broken again (the message or the room for it
// has changed), and the caret's kept in view.
void GitPanel::git_message_changed() {
    State& g = *s_;
    g.caret = std::min(g.caret, g.message.size());
    wrap_message(g.message, g.wrap ? g.wrap : 40, &g.segs);
    g.field_rows = std::min<u32>(static_cast<u32>(g.segs.size()), std::max<u32>(1, g.field_most));
    const u32 at = caret_row(g.segs, g.caret);
    if (at < g.field_top) g.field_top = at;
    if (at >= g.field_top + g.field_rows) g.field_top = at - g.field_rows + 1;
    g.field_top = std::min<u32>(g.field_top, static_cast<u32>(g.segs.size()) - g.field_rows);
    git_rows();
}
// The rows of the Git tab, from what git last said. Made again whenever
// that changes, so that a row never points at something that has gone.
void GitPanel::git_rows() {
    State& g = *s_;
    g.rows_gen = gen_;
    g.rows.clear();
    if (!g.status.repo) {
        if (g.known && host_.git_on() && g.status.missing.empty()) g.rows.push_back({kRowAction, kActInit});  // (the one thing to do: make it one)
    } else {
        // The message (a row for each of its rows on show), then a row for
        // each thing to do (reached with Up and Down like the files), then
        // how the last of them went.
        for (u32 k = 0; k < std::max<u32>(1, g.field_rows); ++k) g.rows.push_back({kRowMessage, k});
        const bool remote = !g.status.origin.empty() || !g.status.upstream.empty() || (g.status.kind == VcsKind::kJj && !g.status.remotes.empty()) ||
                            std::ranges::any_of(g.branches, [](const GitBranch& b) { return b.remote; });
        for (const u32 a : vcs().rows(g.status, remote)) g.rows.push_back({kRowAction, a});
        if (!g.busy.empty()) g.rows.push_back({kRowNote, 0});
        else  // (how the last went, whole: on as many rows as it takes)
            for (u32 k = 0; k < note_lines(g.note, g.said, g.wrap).size(); ++k) g.rows.push_back({kRowNote, k});
        if (!g.busy.empty()) g.rows.push_back({kRowAction, kActCancel});
        auto section = [&](u32 sec, auto&& wanted, bool staged) {
            u32 n = 0;
            for (const GitEntry& e : g.status.entries) n += wanted(e);
            if (!n) return;
            g.rows.push_back({kRowHeader, sec});
            if (g.fold[sec]) return;
            for (u32 i = 0; i < g.status.entries.size(); ++i)
                if (wanted(g.status.entries[i])) g.rows.push_back({kRowEntry, i | (staged ? kStagedBit : 0)});
        };
        // A list of its own: its heading, and unless it is folded, its rows.
        auto list = [&](u32 sec, u8 kind, size_t n, bool always) {
            if (!n && !always) return;
            g.rows.push_back({kRowHeader, sec});
            if (!g.fold[sec])
                for (u32 i = 0; i < n; ++i) g.rows.push_back({kind, i});
        };
        section(kSecConflicts, [](const GitEntry& e) { return e.conflict; }, false);
        section(kSecStaged, [](const GitEntry& e) { return e.staged(); }, true);
        section(kSecChanges, [](const GitEntry& e) { return e.unstaged(); }, false);
        list(kSecStashes, kRowStash, g.stashes.size(), false);
        list(kSecBranches, kRowBranch, g.branches.size(), true);
        list(kSecTags, kRowTag, g.tags.size(), false);
        list(kSecTrees, kRowTree, g.worktrees.size() > 1 ? g.worktrees.size() : 0, false);  // (only when there is another than this one)
        list(kSecModules, kRowModule, g.submodules.size(), false);
        list(kSecHistory, kRowCommit, g.log.size(), false);
        if (g.log_more && !g.fold[kSecHistory]) g.rows.push_back({kRowAction, kActMoreHistory});  // (scrolled to, it asks for the next hundred)
    }
    // (What was picked stays picked if it is still there.)
    g.sel = -1;
    for (size_t i = 0; i < g.rows.size() && g.sel_kind != kRowBlank; ++i) {
        const State::Row& r = g.rows[i];
        if (r.kind == g.sel_kind && static_cast<bool>(r.index & kStagedBit) == (r.kind == kRowEntry && g.sel_staged) && g.name_of_row(r) == g.sel_name)
            g.sel = static_cast<int>(i);
    }
    if (!g.status.repo && !g.rows.empty() && g.sel < 0) g.sel = 0;  // (its one row, ready for Enter)
}
// Draws the tab into the panel's cells: the branch on the line under the
// panel's tabs, then rows that scroll, and on the last line the keys for
// what is picked.
void GitPanel::git_panel_draw(TextBox& box, bool focused) {
    State& g = *s_;
    const TabLooks tl = host_.looks();
    Font& font = *tl.font;
    const u32 tl_guides = host_.guide_inks();
    const u32 cols = box.cols, rows = box.rows;
    constexpr u32 kHead = 2;
    g.foot_row = rows > kHead + 1 ? rows - 1 : rows;  // (no line of keys where there is no room for it)
    g.body_rows = g.foot_row > kHead ? g.foot_row - kHead : 0;
    g.words.clear();
    if (!host_.git_on()) {
        put(box, font, 1, 0, fit_text("Git is switched off in the settings", cols), ink::kMuted);
        return;
    }
    // The message is broken into rows as wide as the field, and the field
    // grows to a third of the tab before it scrolls. (Its key is the
    // Commit row's, and the keys' line's while it is typed into: not said
    // a third time beside it.)
    const u32 wrap = cols > 1 ? cols - 1 : 1;
    const u32 most = std::clamp<u32>(g.body_rows / 3, 1, kFieldMost);
    if (wrap != g.wrap || most != g.field_most) {
        g.wrap = wrap;
        g.field_most = most;
        git_message_changed();
    } else if (g.rows_gen != gen_) {
        git_rows();
    }
    if (!g.status.repo && !g.known) {
        put(box, font, 1, 0, "Looking\xE2\x80\xA6", ink::kMuted);
        return;
    }
    const bool list = focused && (g.input == 0 || !g.status.repo);  // the list has the keyboard
    if (!g.status.repo && !g.status.missing.empty()) {
        put(box, font, 1, 0, fit_text(g.status.missing, cols), ink::kWarning);  // (not "Not a git repository": it may well be one)
    } else if (!g.status.repo) {
        // Say which folder was looked at: that is the first thing to check.
        const u32 c = put(box, font, 1, 0, "Not a git repository: ", ink::kMuted);
        put(box, font, 1, c, fit_text(name_of(g.dir), cols > c ? cols - c : 0), ink::kText);
    } else {
        // The branch, and how far it is from the one it follows; and what is
        // under way, if something stopped for conflicts.
        std::string counts;
        if (g.status.ahead) counts = "\xE2\x86\x91" + std::to_string(g.status.ahead);
        if (g.status.behind) counts += (counts.empty() ? "\xE2\x86\x93" : " \xE2\x86\x93") + std::to_string(g.status.behind);
        const bool jj = g.status.kind == VcsKind::kJj;
        const GitStatus::Change& change = g.status.change;
        const char* state = jj ? (change.conflict ? "conflict" : change.divergent ? "divergent" : change.empty ? "empty" : nullptr) : g.status.rebasing ? "rebasing" : g.status.picking ? "cherry-picking" : g.status.merging ? "merging" : nullptr;
        // (its pull request's checks, where it has one on GitHub)
        const std::string pr = g.status.branch.empty() ? std::string() : host_.branch_pr(g.status.root, g.status.branch);
        if (!pr.empty()) counts += (counts.empty() ? "" : "  ") + pr;
        const u32 tail = (counts.empty() ? 0 : width_of(counts) + 1) + (state ? width_of(state) + 1 : 0);
        // A branch sign, the status bar's: Powerline's where the font has it, else ⎇.
        // (Of a Jujutsu repository, the change being worked on, then the nearest bookmark.)
        u32 c = jj ? put(box, font, 1, put(box, font, 1, 0, "@ ", ink::kMuted), change.id, ink::kAccentStrong) + 1
                   : put(box, font, 1, 0, font.has(0xE0A0) ? "\xEE\x82\xA0 " : "\xE2\x8E\x87 ", ink::kMuted);
        const std::string branch = !g.status.branch.empty() ? g.status.branch : jj ? std::string("(no bookmark)") : "(no branch) " + g.status.head;
        c = put(box, font, 1, c, fit_text(branch, cols > c + tail ? cols - c - tail : 1), ink::kText);
        if (!counts.empty()) c = put(box, font, 1, c + 1, counts, ink::kMuted);
        if (state) put(box, font, 1, c + 1, state, jj && !change.conflict && !change.divergent ? ink::kMuted : ink::kWarning);
    }

    g.top = std::min<u32>(g.top, g.rows.size() > g.body_rows ? static_cast<u32>(g.rows.size()) - g.body_rows : 0);
    // The row under the mouse: there, and on the picked one, a file's row
    // shows the sign that stages or unstages it.
    int hover = -1;
    if (int px = 0, py = 0; host_.mouse_at(&px, &py)) {
        const int pad_y = tl.look.pad_y;
        if (px < host_.panel_px() && py >= pad_y) hover = (py - pad_y) / font.cell_h();
    }
    u32 staged = 0, tracked = 0, untracked = 0;  // (what a commit takes: the staged files, else every change to a file git knows)
    for (const GitEntry& e : g.status.entries) staged += e.staged(), tracked += e.unstaged() && e.index != '?', untracked += e.index == '?';
    // A field's tone, along a whole row.
    auto tone = [&](u32 r) {
        u32* line = box.cells.data() + static_cast<size_t>(r) * cols;
        for (u32 c = 0; c < cols; ++c) line[c] |= kCellSelected | kFieldTone << kCellDecoShift;
        return line;
    };
    // A field of one line: the text typed (its end, where the next letter
    // goes, while it is typed), or what it is for; on the right the key
    // that does it; all on a tone of its own.
    auto field = [&](u32 r, const std::string& text, const char* empty, bool typing, Hint key) {
        const u32 key_w = hints_width({&key, 1}, font);
        const u32 fits = cols >= key_w + 11 ? cols - key_w - 3 : cols;
        u32 end = 0;
        if (text.empty()) put(box, font, r, 0, fit_text(empty, fits), ink::kMuted);
        else end = put(box, font, r, 0, typing ? fit_text(text, fits > 1 ? fits - 1 : 0, true) : fit_text(text, fits), ink::kText);
        if (fits < cols) put_hints(box, font, r, cols - key_w, {&key, 1});
        u32* line = tone(r);
        if (typing && end < cols) line[end] = (line[end] & ~kCellDecoMask) | kCellSelected;  // where the next letter goes
    };
    // A row of the commit message. Past the 50th column of its first line,
    // and the 72nd of the others, the text is muted: git's guides for a
    // summary and a body, shown without a word about them.
    auto message_row = [&](u32 r, u32 k) {
        const bool typing = focused && g.input == 1;
        const u32 at = g.field_top + k;
        u32 caret_col = ~0u;
        if (g.message.empty()) {
            if (k == 0) put(box, font, r, 1, fit_text("Message", cols > 1 ? cols - 1 : 1), ink::kMuted);  // (after the caret, not under it)
            caret_col = 0;
        } else if (at < g.segs.size()) {
            const MsgRow& m = g.segs[at];
            const std::string_view text(g.message.data() + m.b0, m.b1 - m.b0);
            const u32 limit = m.line == 0 ? 50 : 72;
            size_t split = text.size();
            if (m.col >= limit) {
                split = 0;
            } else {
                u32 w = m.col;
                const u8* p = reinterpret_cast<const u8*>(text.data());
                for (size_t i = 0; i < text.size();) {
                    const Decoded d = decode_utf8(p + i, text.size() - i);
                    if (w + cp_width(d.cp) > limit) {
                        split = i;
                        break;
                    }
                    w += cp_width(d.cp);
                    i += d.len;
                }
            }
            const u32 c = put(box, font, r, 0, text.substr(0, split), ink::kText);
            put(box, font, r, c, text.substr(split), ink::kMuted);
            if (caret_row(g.segs, g.caret) == at) caret_col = width_of(std::string_view(g.message).substr(m.b0, g.caret - m.b0));
        }
        u32* line = tone(r);
        if (typing && caret_col < cols) line[caret_col] = (line[caret_col] & ~kCellDecoMask) | kCellSelected;  // where the next letter goes
    };
    // An action's row: what it does (the commit says what it will take), and
    // on the right its key, if it has one.
    auto action = [&](u32 r, u32 a) {
        std::string label;
        std::string key;
        Ink in = ink::kText;
        switch (a) {
            case kActCommit:
                key = "Cmd+Enter";
                if (staged) label = "Commit " + std::to_string(staged) + " staged";
                else if (tracked == 1) label = "Commit 1 change";
                else if (tracked) label = "Commit all " + std::to_string(tracked) + " changes";
                else if (g.status.merging) label = "Commit the merge";
                else if (untracked) label = std::to_string(untracked) + " new, not staged: stage them first";
                else label = "Nothing to commit";
                in = staged || tracked || g.status.merging ? ink::kAccentStrong : ink::kMuted;  // (the tab's one button)
                break;
            case kActAmend: label = "Amend the last commit"; break;
            case kActPull: label = "Pull"; break;
            case kActPush: {
                const std::string to = g.status.upstream.empty() ? push_remote(g.status) : std::string();
                label = !g.status.upstream.empty() ? "Push" : to.empty() ? "Push to\xE2\x80\xA6" : "Push to " + to;
                break;
            }
            case kActMoreHistory: label = "More history (" + std::to_string(g.log.size()) + " shown)\xE2\x80\xA6"; in = ink::kMuted; break;
            case kActFetch: label = "Fetch"; break;
            case kActStageAll: label = "Stage all (with new files)"; break;
            case kActStash: label = g.message.find_first_not_of(" \t\n") == std::string::npos ? "Stash" : "Stash, named by the message"; break;
            case kActNewBranch: label = "New branch\xE2\x80\xA6"; break;
            case kActNewTag: label = "New tag\xE2\x80\xA6"; break;
            case kActBlame: label = "Blame"; key = host_.blame_keys(); break;
            case kActAbortMerge: label = "Abort merge"; break;
            case kActContinue: label = g.status.rebasing ? "Continue rebase" : g.status.reverting ? "Continue revert" : "Continue cherry-pick"; break;
            case kActSkipCommit: label = "Skip this commit"; break;
            case kActAbortRevert: label = "Abort revert"; break;
            case kActAbortRebase: label = "Abort rebase"; break;
            case kActAbortPick: label = "Abort cherry-pick"; break;
            case kActCancel: label = "Cancel"; break;
            case kActBisectGood: label = "Good: " + g.status.head; in = ink::kAdded; break;  // (the commit checked out: ? in History)
            case kActBisectBad: label = "Bad: " + g.status.head; in = ink::kRemoved; break;
            case kActBisectSkip: label = "Skip " + g.status.head; break;
            case kActBisectRun: label = "Bisect run\xE2\x80\xA6"; break;
            case kActBisectReset: label = "End bisect"; break;
            case kActInit: label = "Make it a repository"; key = "git init"; break;
            default: break;
        }
        // (What Jujutsu calls it, and what of it there is to do there.)
        if (g.status.repo)
            if (std::string own = vcs().label(a, g.status, g.message); !own.empty()) {
                label = std::move(own);
                in = a == kActCommit ? (vcs().commit("-", g.status).args.empty() ? ink::kMuted : ink::kAccentStrong) : a == kActUndo && g.status.change.undo.empty() ? ink::kMuted : ink::kText;
            }
        const std::string keys = a == kActInit ? std::string(key) : key_symbols(key, font);
        const u32 key_w = width_of(keys);
        put(box, font, r, 0, fit_text(label, cols > key_w + 2 ? cols - key_w - 2 : cols), in);
        if (key_w && key_w + 2 < cols) put(box, font, r, cols - key_w, keys, ink::kMuted);
    };
    for (u32 r = kHead; r < g.foot_row && g.top + (r - kHead) < g.rows.size(); ++r) {
        const size_t i = g.top + (r - kHead);
        const State::Row& row = g.rows[i];
        bool lit = static_cast<int>(i) == g.sel;
        switch (row.kind) {
            case kRowMessage:
                message_row(r, row.index);
                lit = false;  // (the field is lit by its tone, and its caret while typed into)
                break;
            case kRowAction:
                if (row.index == kActNewBranch && g.input == 2) {
                    field(r, g.branch_name, vcs().kind() == VcsKind::kJj ? "Bookmark name" : "Branch name", focused, {"Enter", "make it"});
                    lit = false;
                } else if (row.index == kActNewTag && g.input == 3) {
                    field(r, g.tag_name, "Tag name", focused, {"Enter", "make it"});
                    lit = false;
                } else {
                    action(r, row.index);
                    // (History scrolled to its end: the next hundred commits asked for, once.)
                    if (row.index == kActMoreHistory && g.more_asked != g.log.size()) {
                        g.more_asked = g.log.size();
                        git_.log_more();
                    }
                }
                break;
            case kRowNote:
                if (!g.busy.empty()) put(box, font, r, 0, fit_text(g.busy + "\xE2\x80\xA6", cols), ink::kMuted);
                else if (const std::vector<std::string> lines = note_lines(g.note, g.said, g.wrap); row.index < lines.size()) put(box, font, r, 0, fit_text(lines[row.index], cols), g.note_bad ? ink::kError : ink::kMuted);
                break;
            case kRowHeader: {
                u32 n = 0;
                if (row.index == kSecBranches) n = static_cast<u32>(g.branches.size());
                else if (row.index == kSecHistory) n = static_cast<u32>(g.log.size());
                else if (row.index == kSecStashes) n = static_cast<u32>(g.stashes.size());
                else if (row.index == kSecTags) n = static_cast<u32>(g.tags.size());
                else if (row.index == kSecTrees) n = static_cast<u32>(g.worktrees.size());
                else if (row.index == kSecModules) n = static_cast<u32>(g.submodules.size());
                else
                    for (const GitEntry& e : g.status.entries) n += row.index == kSecConflicts ? e.conflict : row.index == kSecStaged ? e.staged() : e.unstaged();
                put(box, font, r, 0, g.fold[row.index] ? "\xE2\x96\xB8" : "\xE2\x96\xBE", ink::kMuted);  // a small triangle, right or down
                u32 c = put(box, font, r, 2, row.index == kSecBranches && vcs().kind() == VcsKind::kJj ? "Bookmarks" : kSections[row.index], ink::kHeading);
                if (row.index == kSecHistory && !g.log_of.empty())
                    c = put(box, font, r, c + 1, fit_text(g.log_of == "--all" ? (vcs().kind() == VcsKind::kJj ? "every change" : "all branches") : g.log_of, cols > c + 6 ? cols - c - 6 : 1), ink::kText);
                if (row.index == kSecHistory && !g.log_find.empty())
                    c = put(box, font, r, c + 1, fit_text("\xE2\x80\x9C" + g.log_find + "\xE2\x80\x9D", cols > c + 6 ? cols - c - 6 : 1), ink::kAccent);
                if (row.index == kSecHistory && g.status.bisect.on) {  // the bisect: the commit to try and how many are left, or the first bad one
                    const GitStatus::Bisect& b = g.status.bisect;
                    std::string said;
                    Ink in = ink::kAccent;
                    if (b.left == 1) said = "first bad " + b.bad.substr(0, std::max<size_t>(7, g.status.head.size())), in = ink::kRemoved;
                    else if (b.left) said = "trying " + g.status.head + ", " + std::to_string(b.left) + " left";
                    else said = b.bad.empty() ? "bisecting: mark a bad commit" : "bisecting: mark a good commit", in = ink::kMuted;
                    c = put(box, font, r, c + 1, fit_text(said, cols > c + 6 ? cols - c - 6 : 1), in);
                }
                put(box, font, r, c + 1, std::to_string(n), ink::kMuted);
                break;
            }
            case kRowEntry: {
                const GitEntry& e = g.status.entries[row.index & ~kStagedBit];
                const bool is_staged = row.index & kStagedBit;
                const char letter = e.conflict ? 'U' : is_staged ? e.index : e.index == '?' ? '?' : e.work;
                const Ink in = letter == 'D' || letter == 'U' ? ink::kRemoved : letter == 'A' ? ink::kAdded : letter == '?' ? ink::kMuted : ink::kChanged;
                put(box, font, r, 2, std::string_view(&letter, 1), Ink{in.ink, Font::kBold});
                // The name, then the folder it is in, quieter; and on the
                // picked row and the one under the mouse, at the end, the
                // sign that stages or unstages it.
                const bool sign = vcs().staging() && cols > 8 && (lit || static_cast<int>(r) == hover);
                const u32 fits = cols > 4 + (sign ? 2 : 0) ? cols - 4 - (sign ? 2 : 0) : 0;
                // (A new folder git names with its slash: the folder is its
                // name, and what is before it where it is.)
                std::string_view path = e.path;
                while (path.size() > 1 && path.back() == '/') path.remove_suffix(1);
                const std::string_view name = name_of(path);
                const u32 c = put(box, font, r, 4, fit_text(name, fits), ink::kText);
                if (name.size() < path.size() && c + 2 < 4 + fits)
                    put(box, font, r, c + 1, fit_text(path.substr(0, path.size() - name.size()), 4 + fits - c - 1, true), ink::kMuted);
                if (sign) {
                    put(box, font, r, cols - 1, is_staged ? "\xE2\x88\x92" : "+", ink::kText);
                    g.words.push_back({r, cols - 2, cols, is_staged ? static_cast<u32>(kActUnstage) : static_cast<u32>(kActStage)});
                }
                break;
            }
            case kRowBranch: {
                const GitBranch& b = g.branches[row.index];
                if (b.current) put(box, font, r, 2, "*", ink::kAccentStrong);  // the one checked out: where you are
                const u32 c = put(box, font, r, 4, fit_text(b.name, cols > 4 ? cols - 4 : 0), b.current ? ink::kStrong : b.remote ? ink::kMuted : ink::kText);
                if (b.current && g.status.head.empty() && c + 16 < cols) put(box, font, r, c + 1, "no commits yet", ink::kMuted);
                if (b.conflict && c + 10 < cols) put(box, font, r, c + 1, "conflict", ink::kWarning);
                break;
            }
            case kRowCommit: {  // its lanes, its hash, what points at it, its subject
                const GitCommit& c = g.log[row.index];
                u32 at = 2;
                if (g.status.bisect.on) {  // its bisect mark: good, bad, skipped, or the one to try now
                    const GitStatus::Bisect& b = g.status.bisect;
                    if (c.full == b.bad) put(box, font, r, 0, "\xE2\x9C\x97", Ink{ink::kRemoved.ink, Font::kBold});
                    else if (std::ranges::find(b.good, c.full) != b.good.end()) put(box, font, r, 0, "\xE2\x9C\x93", ink::kAdded);
                    else if (std::ranges::find(b.skip, c.full) != b.skip.end()) put(box, font, r, 0, "~", ink::kMuted);
                    else if (!g.status.head.empty() && c.full.starts_with(g.status.head)) put(box, font, r, 0, "?", ink::kAccentStrong);
                }
                if (row.index < g.graph.size()) {
                    const GitGraphRow& gr = g.graph[row.index];
                    for (size_t k = 0; k < gr.cells.size() && at + 8 < cols; ++k, ++at) {
                        if (gr.cells[k] == U' ') continue;
                        // (The commit's dot in the text's ink, bold: a theme's guide inks,
                        // faint on purpose for the lines between, would lose it.)
                        // (Of Jujutsu's changes, as jj log has them: @ the one being
                        // worked on, a diamond one that is not to be rewritten.)
                        if (gr.cells[k] == U'\u25CF') put(box, font, r, at, commit_sign(g.status.kind, c.marks), Ink{c.marks & GitCommit::kWorking ? ink::kAccentStrong.ink : ink::kText.ink, Font::kBold});
                        else put(box, font, r, at, utf8_of(gr.cells[k]), tl_guides ? Ink{kInkGuide + gr.lanes[k] % tl_guides, 0} : ink::kMuted);
                    }
                    ++at;
                }
                at = put(box, font, r, at, c.hash, ink::kMuted) + 1;
                for (const GitRef& ref : refs_of(c.refs)) {
                    if (at + 4 >= cols) break;
                    at = put(box, font, r, at, fit_text(ref.name, cols - at - 2), ref.tag ? ink::kWarning : ref.remote ? ink::kMuted : ref.head ? ink::kAccentStrong : ink::kAccent) + 1;
                }
                if (g.status.kind == VcsKind::kJj) {
                    if (c.marks & GitCommit::kConflict && at + 8 < cols) at = put(box, font, r, at, "conflict", ink::kRemoved) + 1;
                    if (c.marks & GitCommit::kDivergent && at + 9 < cols) at = put(box, font, r, at, "divergent", ink::kWarning) + 1;
                    if (c.marks & GitCommit::kEmpty && at + 7 < cols) at = put(box, font, r, at, "(empty)", ink::kMuted) + 1;
                }
                put(box, font, r, at, fit_text(c.subject.empty() ? std::string("(no description set)") : c.subject, cols > at ? cols - at : 0), c.subject.empty() ? ink::kMuted : ink::kText);
                break;
            }
            case kRowStash: {  // its number, and what git called it
                const GitStash& st = g.stashes[row.index];
                const std::string_view n = std::string_view(st.name).substr(std::min<size_t>(st.name.size(), 6));  // ("stash@{0}": "{0}")
                const u32 at = put(box, font, r, 2, n, ink::kMuted);
                put(box, font, r, at + 1, fit_text(st.subject, cols > at + 1 ? cols - at - 1 : 0), ink::kText);
                break;
            }
            case kRowTag: put(box, font, r, 2, fit_text(g.tags[row.index], cols > 2 ? cols - 2 : 0), ink::kText); break;
            case kRowTree: {  // its branch (this one's marked), and where it is
                const GitWorktree& w = g.worktrees[row.index];
                const bool here = row.index == 0;
                u32 at = put(box, font, r, 2, here ? "\xE2\x97\x8F" : " ", ink::kAccent) + 1;  // ●
                at = put(box, font, r, at, fit_text(w.branch.empty() ? w.head.substr(0, 7) : w.branch, cols > at ? cols - at : 0), here ? ink::kAccentStrong : ink::kText) + 1;
                std::string where = w.path;
                if (const char* home = SDL_getenv("HOME"); home && *home && where.starts_with(home)) where = "~" + where.substr(std::strlen(home));
                put(box, font, r, at, fit_text(where + (w.locked ? "  (locked)" : w.prunable ? "  (gone)" : ""), cols > at ? cols - at : 0), ink::kMuted);
                break;
            }
            case kRowModule: {  // how it stands, its path, and the commit
                const GitSubmodule& m = g.submodules[row.index];
                const char* mark = m.state == '-' ? "\xE2\x97\x8B" : m.state == '+' ? "+" : m.state == 'U' ? "U" : "\xE2\x97\x8F";  // ○ not checked out, ● as wanted
                u32 at = put(box, font, r, 2, mark, m.state == ' ' ? ink::kAdded : m.state == '-' ? ink::kMuted : ink::kWarning) + 1;
                at = put(box, font, r, at, fit_text(m.path, cols > at ? cols - at : 0), ink::kText) + 1;
                put(box, font, r, at, fit_text(m.describe.empty() ? m.commit.substr(0, 7) : m.describe, cols > at ? cols - at : 0), ink::kMuted);
                break;
            }
            default: break;
        }
        if (lit) light_row(box, r, list);
    }
    if (!g.status.repo && g.status.missing.empty()) {
        // What git follows, under the row that makes the folder a repository.
        std::string dir = g.dir;
        if (const char* home = SDL_getenv("HOME"); home && *home && dir.starts_with(home)) dir = "~" + dir.substr(std::strlen(home));
        u32 r = kHead + static_cast<u32>(g.rows.size()) + 1;
        for (const std::string& line : wrapped("Git follows the project folder: the folder the Files tab shows, here " + dir + ".", cols))
            if (r < g.foot_row) put(box, font, r++, 0, line, ink::kMuted);
    }

    // The keys for what is picked (or typed), each a word to click: as many
    // as fit, the likeliest first.
    if (g.foot_row >= rows) return;
    struct Key {
        const char* keys;
        const char* what;
        u32 action;
    };
    Key keys[12];
    u32 n = 0;
    std::vector<std::string> own;  // (what own_keys' letters are written as)
    own.reserve(std::size(keys));
    auto add = [&](const char* k, const char* what, u32 a = kActNone) { keys[n++] = {k, what, a}; };
    const State::Row* picked = g.sel >= 0 && static_cast<size_t>(g.sel) < g.rows.size() ? &g.rows[static_cast<size_t>(g.sel)] : nullptr;
    if (!g.status.repo) {
        if (g.status.missing.empty()) add("Enter", "make it one", kActInit);
        add("Cmd+R", "refresh", kActLook);
    } else if (g.input == 2 || g.input == 3) {
        add("Enter", "make it");
        add("Esc", "cancel");
    } else if (g.input == 1) {
        add("Cmd+Enter", "commit", kActCommit);
        add("Tab", "to the list");
    } else if (const std::vector<VcsKey> theirs = vcs().own_keys() ? vcs().keys(asked(kActNone, {}), g.status) : std::vector<VcsKey>{}; !theirs.empty()) {
        for (const VcsKey& k : theirs) {
            if (n + 1 >= std::size(keys)) break;
            own.push_back(k.key == '\r' ? "Enter" : k.key == '\b' ? "Backspace" : std::string(1, k.key));
            add(own.back().c_str(), k.what, k.action);
        }
        add("Tab", "message");
    } else if (picked && picked->kind == kRowEntry) {
        const GitEntry& e = g.status.entries[picked->index & ~kStagedBit];
        if (picked->index & kStagedBit) {
            add("Enter", "diff", kActOpenDiff);
            add("Left", "unstage", kActUnstage);
            add("o", "open", kActOpenFile);
        } else if (e.index == '?' || e.conflict) {
            add("Enter", "open", kActOpenDiff);
            add("Right", "stage", kActStage);
            if (e.index == '?') add("i", "ignore", kActIgnore);
        } else {
            add("Enter", "diff", kActOpenDiff);
            add("Right", "stage", kActStage);
            add("Backspace", "discard", kActDiscard);
            add("o", "open", kActOpenFile);
        }
    } else if (picked && picked->kind == kRowBranch) {
        const GitBranch& b = g.branches[picked->index];
        if (!b.current) {
            add("Enter", "switch", kActSwitch);
            add("m", "merge", kActMerge);
            add("r", "rebase onto", kActRebase);
        }
        add("h", b.name == g.log_of || (b.current && !g.log_of.empty()) ? "back" : "history", kActHistory);
        add("f", "files", kActBrowse);
        if (!b.current && !b.remote) add("Backspace", "delete", kActDeleteBranch);
        add("y", "copy name", kActCopyName);
    } else if (picked && picked->kind == kRowCommit) {
        add("Enter", "show", kActShowCommit);
        add("f", "files", kActBrowse);
        if (!g.log_of.empty() && g.log_of != g.status.branch) add("c", "cherry-pick", kActPick);
        if (g.log_of.empty() && g.log_find.empty()) add("i", "rebase from here");
        add("g", g.status.bisect.on ? "good" : "bisect: good", kActBisectGood);
        add("b", g.status.bisect.on ? "bad" : "bisect: bad", kActBisectBad);
        if (g.status.bisect.on) add("s", "skip", kActBisectSkip);
        add("v", "revert", kActRevert);
        add("y", "copy hash", kActCopyName);
        add("Tab", "message");
    } else if (picked && picked->kind == kRowStash) {
        add("Enter", "show", kActShowStash);
        add("f", "files", kActBrowse);
        add("p", "pop", kActPop);
        add("a", "apply", kActApply);
        add("Backspace", "drop", kActDrop);
    } else if (picked && picked->kind == kRowTag) {
        add("Enter", "show", kActShowTag);
        add("f", "files", kActBrowse);
        add("p", "push", kActPushTag);
        add("Backspace", "delete", kActDeleteTag);
    } else if (picked && picked->kind == kRowTree) {
        if (picked->index > 0) {
            add("Enter", "open", kActOpenTree);
            add("Backspace", "remove", kActRemoveTree);
        }
    } else if (picked && picked->kind == kRowModule) {
        add("Enter", "open", kActOpenTree);
        add("u", "update all", kActSubmodules);
    } else {
        add("Tab", "message");
        add("Cmd+R", "refresh", kActRefresh);
    }
    u32 c = 0;
    for (u32 k = 0; k < n; ++k) {
        const std::string sym = key_symbols(keys[k].keys, font);
        const u32 at = c + (k ? 3 : 0);
        if (at + width_of(sym) + 1 + width_of(keys[k].what) > cols) break;
        c = put(box, font, g.foot_row, at, sym, ink::kKey);
        c = put(box, font, g.foot_row, c + 1, keys[k].what, ink::kHint);
        if (keys[k].action != kActNone) g.words.push_back({g.foot_row, at, c, keys[k].action});
    }
}
bool GitPanel::git_panel_text(std::string_view text) {
    State& g = *s_;
    if (!g.status.repo || !g.input) return true;  // (the list's letters are keys, not text)
    if (g.input == 1) {  // the message: where the caret is
        g.caret = std::min(g.caret, g.message.size());
        if (g.message.size() + text.size() <= kMessageMost) {
            g.message.insert(g.caret, text);
            g.caret += text.size();
        }
        git_message_changed();
    } else {
        std::string& into = g.input == 2 ? g.branch_name : g.tag_name;
        if (into.size() < 500) into += text;
    }
    ++gen_;
    host_.redraw();
    return true;
}
bool GitPanel::git_panel_key(const SDL_KeyboardEvent& k) {
    State& g = *s_;
    const bool cmd = k.mod & kPrimaryMod;
    auto changed = [&] {
        ++gen_;
        host_.redraw();
        return true;
    };
    if (!host_.git_on() || (k.key == SDLK_TAB && (k.mod & SDL_KMOD_CTRL))) return false;  // (Ctrl+Tab: the panel's next tab)
    if (cmd && k.key == SDLK_R) {  // git asked again (F5 is the debugger's)
        git_do(g.status.repo ? kActRefresh : kActLook);
        return changed();
    }
    // Up and down go from one row that does something to the next.
    auto step = [&](int by) {
        for (int i = g.sel + by; i >= 0 && static_cast<size_t>(i) < g.rows.size(); i += by)
            if (pickable(g.rows[static_cast<size_t>(i)].kind)) {
                g.pick(i);
                if (static_cast<u32>(i) < g.top) g.top = static_cast<u32>(i);
                if (g.body_rows && static_cast<u32>(i) >= g.top + g.body_rows) g.top = static_cast<u32>(i) - g.body_rows + 1;
                return;
            }
    };
    // From the message to the list (to its first row, when the message was what was picked).
    auto to_list = [&] {
        g.input = 0;
        if (g.sel < 0 || static_cast<size_t>(g.sel) >= g.rows.size() || !pickable(g.rows[static_cast<size_t>(g.sel)].kind)) {
            g.sel = -1;
            step(1);
        }
    };
    if (g.input == 1 && g.status.repo) {
        // The message: Enter makes a new line, Cmd+Enter commits; the caret
        // goes by characters and by rows as the field shows them.
        std::string& m = g.message;
        size_t& c = g.caret;
        c = std::min(c, m.size());
        auto before = [&](size_t i) {
            if (i == 0) return i;
            --i;
            while (i > 0 && is_cont(static_cast<u8>(m[i]))) --i;
            return i;
        };
        auto after = [&](size_t i) {
            if (i >= m.size()) return i;
            ++i;
            while (i < m.size() && is_cont(static_cast<u8>(m[i]))) ++i;
            return i;
        };
        // To row r of the field, as near the column the caret is at as it has.
        auto to_row = [&](u32 r) {
            const MsgRow& from = g.segs[caret_row(g.segs, c)];
            const u32 col = width_of(std::string_view(m).substr(from.b0, c - from.b0));
            const MsgRow& to = g.segs[r];
            const bool broken = r + 1 < g.segs.size() && g.segs[r + 1].line == to.line && to.b1 > to.b0;  // (its end is the next row's start)
            const size_t end = broken ? before(to.b1) : to.b1;
            size_t i = to.b0;
            for (u32 w = 0; i < end;) {
                const size_t j = after(i);
                w += width_of(std::string_view(m).substr(i, j - i));
                if (w > col) break;
                i = j;
            }
            c = i;
        };
        auto edited = [&] {
            git_message_changed();
            return changed();
        };
        switch (k.key) {
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (cmd) {
                    git_do(kActCommit);
                    return changed();
                }
                if (m.size() < kMessageMost) m.insert(c++, 1, '\n');
                return edited();
            case SDLK_ESCAPE:
            case SDLK_TAB: to_list(); return changed();
            case SDLK_UP: {
                const u32 r = caret_row(g.segs, c);
                if (r > 0) to_row(r - 1);
                return edited();
            }
            case SDLK_DOWN: {
                const u32 r = caret_row(g.segs, c);
                if (r + 1 >= g.segs.size()) to_list();
                else to_row(r + 1);
                return edited();
            }
            case SDLK_LEFT: c = before(c); return edited();
            case SDLK_RIGHT: c = after(c); return edited();
            case SDLK_HOME: {
                const size_t nl = c ? m.rfind('\n', c - 1) : std::string::npos;
                c = nl == std::string::npos ? 0 : nl + 1;
                return edited();
            }
            case SDLK_END: c = std::min(m.size(), m.find('\n', c)); return edited();
            case SDLK_BACKSPACE: {
                const size_t b = before(c);
                m.erase(b, c - b);
                c = b;
                return edited();
            }
            case SDLK_DELETE: m.erase(c, after(c) - c); return edited();
            default: return !cmd;
        }
    }
    if ((g.input == 2 || g.input == 3) && g.status.repo) {  // a new branch's name, or a tag's
        std::string& text = g.input == 2 ? g.branch_name : g.tag_name;
        switch (k.key) {
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (!text.empty()) git_do(g.input == 2 ? kActNewBranch : kActNewTag, text);
                g.input = 0;
                return changed();
            case SDLK_ESCAPE:
            case SDLK_TAB: g.input = 0; return changed();  // (the name given up; its row stays picked)
            case SDLK_UP:
            case SDLK_DOWN: return true;
            case SDLK_BACKSPACE:
                while (!text.empty() && is_cont(static_cast<u8>(text.back()))) text.pop_back();
                if (!text.empty()) text.pop_back();
                return changed();
            default: return !cmd;
        }
    }
    const State::Row* row = g.sel >= 0 && static_cast<size_t>(g.sel) < g.rows.size() ? &g.rows[static_cast<size_t>(g.sel)] : nullptr;
    const u8 kind = row ? row->kind : static_cast<u8>(kRowBlank);
    const bool plain = !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT));
    const bool other = kind == kRowBranch && !g.branches[row->index].current;  // a branch not checked out
    // Jujutsu's keys for the row (vcs.hpp): the same letters the foot shows.
    if (vcs().own_keys() && !cmd && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT)) && (kind == kRowEntry || kind == kRowBranch || kind == kRowCommit || kind == kRowTag)) {
        const char pressed = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER ? '\r' : k.key == SDLK_BACKSPACE || k.key == SDLK_DELETE ? '\b' : k.key >= SDLK_A && k.key <= SDLK_Z ? static_cast<char>(k.key) : '\0';
        if (pressed || k.key == SDLK_LEFT || k.key == SDLK_RIGHT) {
            for (const VcsKey& own : vcs().keys(asked(kActNone, {}), g.status))
                if (own.key == pressed) {
                    git_do(own.action);
                    break;
                }
            return changed();
        }
    }
    switch (k.key) {
        case SDLK_UP: step(-1); return changed();
        case SDLK_DOWN: step(1); return changed();
        case SDLK_HOME:
            g.sel = -1;
            step(1);
            return changed();
        case SDLK_END:
            g.sel = static_cast<int>(g.rows.size());
            step(-1);
            return changed();
        case SDLK_TAB:  // to the message
            if (!g.status.repo) return true;
            g.input = 1;
            g.pick(g.first(kRowMessage, 0));
            g.top = 0;
            return changed();
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (cmd) git_do(kActCommit);
            else if (kind == kRowAction) git_do(row->index);
            else if (kind == kRowEntry) git_do(kActOpenDiff);
            else if (kind == kRowBranch) git_do(kActSwitch);
            else if (kind == kRowCommit) git_do(kActShowCommit);
            else if (kind == kRowStash) git_do(kActShowStash);
            else if (kind == kRowTag) git_do(kActShowTag);
            else if (kind == kRowTree || kind == kRowModule) git_do(kActOpenTree);
            else if (kind == kRowNote && !g.said.empty()) host_.notify(std::exchange(g.said, {}), 2);  // (all git said, as a click on it shows)
            return changed();
        case SDLK_RIGHT:  // towards "staged"
            if (kind == kRowEntry && !(row->index & kStagedBit)) git_do(kActStage);
            return changed();
        case SDLK_LEFT:
            if (kind == kRowEntry && (row->index & kStagedBit)) git_do(kActUnstage);
            return changed();
        case SDLK_DELETE:
        case SDLK_BACKSPACE:
            if (kind == kRowEntry && !(row->index & kStagedBit)) git_do(kActDiscard);
            else if (other && !g.branches[row->index].remote) git_do(kActDeleteBranch);
            else if (kind == kRowStash) git_do(kActDrop);
            else if (kind == kRowTag) git_do(kActDeleteTag);
            else if (kind == kRowTree && row->index > 0) git_do(kActRemoveTree);
            return changed();
        default: break;
    }
    if (!plain) return false;
    // Letters for what is picked: a file opened; a branch merged, rebased
    // onto, or its history; a commit cherry-picked or reverted; either's
    // name copied; a stash popped or applied; a tag pushed.
    switch (k.key) {
        case SDLK_O:
            if (kind == kRowEntry) git_do(kActOpenFile);
            return changed();
        case SDLK_F:
            if (kind == kRowCommit || kind == kRowBranch || kind == kRowTag || kind == kRowStash) git_do(kActBrowse);
            return changed();
        case SDLK_U:
            if (kind == kRowModule) git_do(kActSubmodules);
            return changed();
        case SDLK_M:
            if (other) git_do(kActMerge);
            return changed();
        case SDLK_R:
            if (other) git_do(kActRebase);
            return changed();
        case SDLK_H:
            if (kind == kRowBranch) git_do(kActHistory);
            return changed();
        case SDLK_C:
            if (kind == kRowCommit && !g.log_of.empty() && g.log_of != g.status.branch) git_do(kActPick);
            return changed();
        case SDLK_V:
            if (kind == kRowCommit) git_do(kActRevert);
            return changed();
        case SDLK_Y:
            if (kind == kRowCommit || kind == kRowBranch) git_do(kActCopyName);
            return changed();
        case SDLK_I:  // an interactive rebase of the commits from this one on; a file git does not know, ignored
            if (kind == kRowEntry && !(row->index & kStagedBit) && g.status.entries[row->index & ~kStagedBit].index == '?') {
                git_do(kActIgnore);
                return changed();
            }
            if (kind == kRowCommit && g.log_of.empty() && g.log_find.empty() && g.sel >= 0) {
                const std::string hash = g.name_of_row(g.rows[static_cast<size_t>(g.sel)]);
                if (!hash.empty()) host_.rebase_open(hash + "~1");
            }
            return changed();
        case SDLK_P:
            if (kind == kRowStash) git_do(kActPop);
            else if (kind == kRowTag) git_do(kActPushTag);
            return changed();
        case SDLK_A:
            if (kind == kRowStash) git_do(kActApply);
            return changed();
        case SDLK_G:
            if (kind == kRowCommit) git_do(kActBisectGood);
            return changed();
        case SDLK_B:
            if (kind == kRowCommit) git_do(kActBisectBad);
            return changed();
        case SDLK_S:
            if (kind == kRowCommit && g.status.bisect.on) git_do(kActBisectSkip);
            return changed();
        default: break;
    }
    return false;
}
// A click in the panel while the Git tab shows; (row, col) are cells of the panel.
void GitPanel::git_panel_click(int row, int col, const SDL_MouseButtonEvent& b) {
    State& g = *s_;
    if (b.button == SDL_BUTTON_RIGHT && row >= 2) {  // a branch's, a file's or a commit's menu: what its keys do, by name
        const size_t i = g.top + static_cast<size_t>(row - 2);
        if (static_cast<u32>(row) >= g.foot_row || i >= g.rows.size()) return;
        const State::Row r = g.rows[i];
        std::vector<std::pair<std::string, u32>> acts;
        if (vcs().own_keys() && (r.kind == kRowBranch || r.kind == kRowEntry || r.kind == kRowCommit || r.kind == kRowTag)) {
            g.pick(static_cast<int>(i));
            for (VcsKey& k : vcs().keys(asked(kActNone, {}), g.status)) acts.push_back({std::move(k.menu), k.action});
        } else if (vcs().own_keys() && r.kind == kRowAction && r.index == kActPush) {
            acts.push_back({vcs().label(kActPush, g.status, {}), kActPush});
            if (!g.status.branch.empty()) acts.push_back({"Push the change as a new bookmark", kActPushChange});
            acts.push_back({"Push the bookmarks deleted here", kActPushDeleted});
        } else if (vcs().own_keys()) {
            return;
        } else if (r.kind == kRowBranch) {
            const GitBranch& br = g.branches[r.index];
            if (!br.current) {
                acts.push_back({"Switch to " + br.name, kActSwitch});
                acts.push_back({"Merge " + br.name + " into " + g.status.branch, kActMerge});
                acts.push_back({"Rebase " + g.status.branch + " onto " + br.name, kActRebase});
            }
            acts.push_back({"Show its history", kActHistory});
            acts.push_back({"Browse its files", kActBrowse});
            if (!br.current && !br.remote) acts.push_back({"Delete " + br.name + "\xE2\x80\xA6", kActDeleteBranch});
            acts.push_back({"Copy its name", kActCopyName});
        } else if (r.kind == kRowEntry) {
            const GitEntry& e = g.status.entries[r.index & ~kStagedBit];
            const bool staged = r.index & kStagedBit;
            acts.push_back({e.index == '?' ? "Open" : "Show the changes", kActOpenDiff});
            acts.push_back({staged ? "Unstage" : "Stage", staged ? kActUnstage : kActStage});
            if (!staged && e.index == '?') acts.push_back({"Ignore (.gitignore)", kActIgnore});
            if (!staged && e.index != '?' && !e.conflict) acts.push_back({"Discard the changes\xE2\x80\xA6", kActDiscard});
            acts.push_back({"Open the file", kActOpenFile});
        } else if (r.kind == kRowAction && r.index == kActStash) {
            acts.push_back({"Stash", kActStash});
            acts.push_back({"Stash, with the new files too", kActStashAll});
            acts.push_back({"Stash, keeping what is staged", kActStashKeep});
        } else if (r.kind == kRowAction && r.index == kActPush) {
            acts.push_back({"Push", kActPush});
            acts.push_back({"Force push (with lease)\xE2\x80\xA6", kActForcePush});
        } else if (r.kind == kRowAction && r.index == kActStageAll) {
            acts.push_back({"Stage all (with new files)", kActStageAll});
            acts.push_back({"Unstage all", kActUnstageAll});
        } else if (r.kind == kRowCommit) {
            acts.push_back({"Show the commit", kActShowCommit});
            acts.push_back({"Browse its files", kActBrowse});
            if (!g.log_of.empty() && g.log_of != g.status.branch) acts.push_back({"Cherry-pick onto " + g.status.branch, kActPick});
            acts.push_back({"Revert it (a new commit takes it back)", kActRevert});
            acts.push_back({"Copy its hash", kActCopyName});
        } else {
            return;
        }
        g.input = 0;
        g.pick(static_cast<int>(i));
        ++gen_;
        host_.redraw();
        std::vector<std::string> names;
        std::vector<u32> codes;
        for (auto& [name, act] : acts) names.push_back(std::move(name)), codes.push_back(act);
        host_.choose_item(g.name_of_row(r).empty() || r.kind == kRowAction ? std::string("Git") : g.name_of_row(r), std::move(names),
                          [this, codes, kind = r.kind, side = r.index & kStagedBit, name = g.name_of_row(r), root = g.status.root, branch = g.status.branch](int k) {
            if (k < 0 || static_cast<size_t>(k) >= codes.size()) return;
            // (Git may have reported while the menu was open, and the rows be
            // others: the one it was opened on is looked for again.)
            State& g2 = *s_;
            const auto at = std::ranges::find_if(g2.rows, [&](const State::Row& o) { return o.kind == kind && (kind != kRowEntry || (o.index & kStagedBit) == side) && g2.name_of_row(o) == name; });
            if (at == g2.rows.end() || g2.status.root != root || g2.status.branch != branch) {
                g2.note = "Not done: the repository changed while the menu was open";
                g2.note_bad = true;
                ++gen_;
                return host_.redraw();
            }
            g2.pick(static_cast<int>(at - g2.rows.begin()));
            git_do(codes[static_cast<size_t>(k)]);
            ++gen_;
            host_.redraw();
        });
        return;
    }
    if (b.button != SDL_BUTTON_LEFT || row < 2) return;
    ++gen_;
    host_.redraw();
    const size_t i = g.top + static_cast<size_t>(row - 2);
    const bool on_row = static_cast<u32>(row) < g.foot_row && i < g.rows.size();
    // A word that does something (a sign that stages, a key at the bottom)?
    // A sign is about its row's file: that is picked first.
    for (const State::Word& w : g.words)
        if (w.row == static_cast<u32>(row) && col >= 0 && static_cast<u32>(col) >= w.c0 && static_cast<u32>(col) < w.c1) {
            if (on_row && pickable(g.rows[i].kind)) g.pick(static_cast<int>(i));
            if (on_row || g.input >= 2) g.input = 0;  // (a row's sign: the list has the keyboard; a key below leaves the message its own)
            git_do(w.action);
            return;
        }
    if (static_cast<u32>(row) >= g.foot_row) return;
    if (!on_row) {
        if (g.status.repo) g.input = 0;
        return;
    }
    const State::Row r = g.rows[i];
    switch (r.kind) {
        case kRowMessage: {  // the caret to where it was clicked
            g.input = 1;
            g.pick(static_cast<int>(i));
            const u32 at = g.field_top + r.index;
            if (at < g.segs.size() && col >= 0) {
                const MsgRow& m = g.segs[at];
                size_t c = m.b0;
                u32 w = 0;
                while (c < m.b1) {
                    size_t j = c + 1;
                    while (j < m.b1 && is_cont(static_cast<u8>(g.message[j]))) ++j;
                    w += width_of(std::string_view(g.message).substr(c, j - c));
                    if (w > static_cast<u32>(col)) break;
                    c = j;
                }
                g.caret = c;
                git_message_changed();
            }
            break;
        }
        case kRowAction:  // a row that does something is a button
            if ((g.input == 2 && r.index == kActNewBranch) || (g.input == 3 && r.index == kActNewTag)) break;  // (its name is being typed there)
            g.input = 0;
            g.pick(static_cast<int>(i));
            git_do(r.index);
            break;
        case kRowHeader: g.fold[r.index] = !g.fold[r.index]; break;
        case kRowNote:  // (all git said, where the note is less; else it is put away)
            if (!g.said.empty()) host_.notify(std::exchange(g.said, {}), 2);  // (an error's toast, and kept among the messages)
            else g.note.clear();
            break;
        case kRowEntry:
            g.input = 0;
            g.pick(static_cast<int>(i));
            if (b.clicks >= 2) git_do(kActOpenDiff);
            break;
        case kRowBranch:
            g.input = 0;
            g.pick(static_cast<int>(i));
            if (b.clicks >= 2 && (!vcs().staging() || !g.branches[r.index].current)) git_do(kActSwitch);
            break;
        case kRowCommit:
        case kRowStash:
        case kRowTag:
            g.input = 0;
            g.pick(static_cast<int>(i));
            if (b.clicks >= 2) git_do(r.kind == kRowCommit ? kActShowCommit : r.kind == kRowStash ? kActShowStash : kActShowTag);
            break;
        case kRowTree:
        case kRowModule:
            g.input = 0;
            g.pick(static_cast<int>(i));
            if (b.clicks >= 2) git_do(kActOpenTree);
            break;
        default: break;
    }
}
void GitPanel::git_panel_wheel(float dy) {
    State& g = *s_;
    const i64 most = g.rows.size() > g.body_rows ? static_cast<i64>(g.rows.size() - g.body_rows) : 0;
    g.top = static_cast<u32>(std::clamp<i64>(static_cast<i64>(g.top) - std::lround(dy * 3), 0, most));
    ++gen_;
    host_.redraw();
}
// Points git at the working directory: the folder the side panel's Files
// tab shows. Before there is one (the panel has not been opened, no folder
// chosen), at what that folder would be: the project of the file in front,
// or for a new file the folder blit was started in. Called every frame;
// does something only when one of those has changed.
void GitPanel::git_follow() {
    State& g = *s_;
    if (!host_.git_on()) return;
    const std::string folder = host_.folder();
    const std::string* root = folder.empty() ? nullptr : &folder;
    bool read_only = false;
    const u64 front = host_.front_doc(&read_only);
    if (g.started) {
        if (root && g.rooted && g.dir == *root) return;
        if (!root && !g.rooted && (g.doc == front || read_only)) return;  // (a diff tab is nobody's project)
    } else {
        git_.set_notify([] {  // on git's thread: wake the event loop
            post_wake(Wake::kGit);
        });
    }
    g.started = true;
    g.rooted = root != nullptr;
    g.doc = front;
    std::string dir = root ? *root : host_.default_workdir();
    if (dir == g.dir) return;
    g.dir = std::move(dir);
    g.known = false;
    git_.open(g.dir);
    ++gen_;
}
void GitPanel::git_command(std::string_view name, const std::string& arg) {
    static const struct {
        const char* name;
        u32 action;
    } known[] = {{"commit", kActCommit},       {"amend", kActAmend},       {"pull", kActPull},           {"push", kActPush},           {"fetch", kActFetch},
                 {"stage", kActStage},         {"unstage", kActUnstage},     {"discard", kActDiscard},     {"diff", kActOpenDiff},       {"ignore", kActIgnore},
                 {"open", kActOpenFile},       {"switch", kActSwitch},       {"merge", kActMerge},         {"delete", kActDeleteBranch},
                 {"branch", kActNewBranch},    {"stageall", kActStageAll},   {"abort", kActAbortMerge},    {"show", kActShowCommit},
                 {"blame", kActBlame},         {"refresh", kActRefresh},     {"cancel", kActCancel},       {"init", kActInit},
                 {"look", kActLook},           {"stash", kActStash},         {"pop", kActPop},             {"apply", kActApply},
                 {"drop", kActDrop},           {"showstash", kActShowStash}, {"rebase", kActRebase},       {"continue", kActContinue},
                 {"abortrebase", kActAbortRebase}, {"pick", kActPick},       {"abortpick", kActAbortPick}, {"tag", kActNewTag},
                 {"showtag", kActShowTag},     {"pushtag", kActPushTag},     {"deletetag", kActDeleteTag}, {"history", kActHistory},
                 {"stagehere", kActStageHere}, {"unstagehere", kActUnstageHere}, {"worktree", kActNewTree}, {"removeworktree", kActRemoveTree},
                 {"submodules", kActSubmodules}, {"opentree", kActOpenTree}, {"bisect", kActBisectStart}, {"good", kActBisectGood},
                 {"bad", kActBisectBad},       {"skip", kActBisectSkip},     {"bisectrun", kActBisectRun}, {"bisectreset", kActBisectReset},
                 {"forcepush", kActForcePush}, {"stashall", kActStashAll},   {"stashkeep", kActStashKeep}, {"unstageall", kActUnstageAll},
                 {"morehistory", kActMoreHistory}, {"describe", kActDescribe}, {"new", kActNewChange},       {"edit", kActEdit},
                 {"squash", kActSquash},       {"abandon", kActAbandon},     {"undo", kActUndo},           {"redo", kActRedo},
                 {"movebookmark", kActMoveBookmark}, {"pushchange", kActPushChange},  {"pushdeleted", kActPushDeleted}, {"browse", kActBrowse},
                 {"revert", kActRevert},       {"abortrevert", kActAbortRevert}, {"skipcommit", kActSkipCommit}, {"copyname", kActCopyName}};
    if (name == "columns") return host_.view_toggle();
    if (name == "find") {  // History searched (nothing: all of it again)
        s_->log_find = arg;
        git_.log_find(arg);
        ++gen_;
        return;
    }
    if (name == "allbranches") {  // History of every branch, or (again) the one checked out
        State& g = *s_;
        g.log_of = g.log_of == "--all" ? std::string() : std::string("--all");
        git_.log_of(g.log_of);
        ++gen_;
        return;
    }
    if (name == "menu") {  // (the tests: a right click on the row of that name)
        const State& g = *s_;
        const auto at = std::ranges::find_if(g.rows, [&](const State::Row& r) { return r.kind != kRowAction && g.name_of_row(r) == arg; });
        if (arg.empty() || at == g.rows.end()) return host_.notify("no row " + arg, 1);
        SDL_MouseButtonEvent b{};
        b.button = SDL_BUTTON_RIGHT;
        const auto i = static_cast<u32>(at - g.rows.begin());
        if (i < g.top || i - g.top + 2 >= g.foot_row) return host_.notify("not on show: " + arg, 1);
        return git_panel_click(static_cast<int>(i - g.top) + 2, 0, b);
    }
    if (name == "staged") {  // (what is staged of a file, in a diff tab)
        if (s_->status.repo && vcs().staging()) host_.open_view(vcs().file_diff(arg, true), std::string(name_of(arg)) + " (staged)", kViewStaged, arg);
        return;
    }
    for (const auto& k : known)
        if (name == k.name) return git_do(k.action, arg);
    std::fprintf(stderr, "blit: no git action called %.*s\n", static_cast<int>(name.size()), name.data());
}
std::string GitPanel::git_graph_dump() {
    const State& g = *s_;
    std::string out;
    for (size_t i = 0; i < g.log.size(); ++i) {
        std::string lanes;
        if (i < g.graph.size())
            for (const char32_t ch : g.graph[i].cells) lanes += utf8_of(ch);
        std::string mark;
        if (const GitStatus::Bisect& b = g.status.bisect; b.on) {
            const std::string& h = g.log[i].full;
            mark = h == b.bad ? "bad " : std::ranges::find(b.good, h) != b.good.end() ? "good " : std::ranges::find(b.skip, h) != b.skip.end() ? "skip " :
                   !g.status.head.empty() && h.starts_with(g.status.head) ? "try " : "";
        }
        if (g.status.kind == VcsKind::kJj) {
            const u8 m = g.log[i].marks;
            if (const size_t dot = lanes.find("\xE2\x97\x8F"); dot != std::string::npos) lanes.replace(dot, 3, commit_sign(g.status.kind, m));
            mark = std::string(m & GitCommit::kConflict ? "conflict " : "") + (m & GitCommit::kDivergent ? "divergent " : "") + (m & GitCommit::kEmpty ? "(empty) " : "") +
                   (g.log[i].subject.empty() ? "(no description set)" : "");
        }
        out += (i ? "\n" : "") + lanes + (lanes.empty() ? "" : "  ") + mark + g.log[i].subject;
        for (const GitRef& ref : refs_of(g.log[i].refs)) out += std::string(" [") + (ref.tag ? "tag " : "") + ref.name + "]";
    }
    return out;
}
// The commit message as the field shows it (for the tests): its rows on
// show, a "|" where the guide mutes what follows, "^" at the caret.
// (The tests: the note's rows, as drawn, and Enter on it.)
std::string GitPanel::git_note_dump() {
    State& g = *s_;
    std::string out;
    for (const std::string& l : note_lines(g.note, g.said, g.wrap)) out += (out.empty() ? "" : " | ") + l;
    if (!g.said.empty()) {
        host_.notify(std::exchange(g.said, {}), 2);
        ++gen_;
    }
    return out.empty() ? "no note" : out;
}

std::string GitPanel::git_field_dump() {
    const State& g = *s_;
    std::string out;
    const u32 caret = caret_row(g.segs, g.caret);
    for (u32 k = 0; k < g.field_rows && g.field_top + k < g.segs.size(); ++k) {
        const MsgRow& m = g.segs[g.field_top + k];
        const u32 limit = m.line == 0 ? 50 : 72;
        std::string row;
        u32 col = m.col;
        for (size_t i = m.b0; i <= m.b1; ++i) {
            if (g.field_top + k == caret && i == g.caret) row += '^';
            if (i == m.b1) break;
            if (col == limit && !is_cont(static_cast<u8>(g.message[i]))) row += '|';
            row += g.message[i];
            if (!is_cont(static_cast<u8>(g.message[i]))) ++col;
        }
        out += (k ? " / " : "") + row;
    }
    return "field " + std::to_string(g.field_rows) + " of " + std::to_string(g.segs.size()) + ": " + out;
}
}  // namespace blit
