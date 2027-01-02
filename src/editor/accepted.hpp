#pragma once
// The findings a project accepts, each with its reason, from every checker:
// one reader, one matcher. What blit checks or filters itself is kept in
// .blit/accepted.txt, a line each, read and reviewed as the sources are:
//
//   # blit accepted findings, version 1
//   rule ERR33-C src/log.c: a log line that cannot be written has nowhere to be said
//   rule no-malloc tools/** until 2027-06-30: runs on the desk, not on the board
//   crossing cfg.mode_a -> filter.mode_b: written once, before clk_b runs
//   reset top.rst_n in clk_b: the board's supervisor releases it in step
//   message Synth 8-3331 "u_debug": the debug port is left open on purpose
//   secret aws-access-key-id tests/keys.py 5d41402abc4b2a76b9719d911017c592: AWS's own example
//   advisory GHSA-462w-v97r-4m45 jinja2 until 2027-06-30: no template here is a user's
//
// A path is from the project's folder; a * in it is any run of characters in
// a name, ** any number of folders. A clock-domain entry names MODULE.SIGNAL,
// not lines, a * any run of characters. A secret is named by a hash of its
// text (secretscan.hpp), never by the text; an advisory by any of its names,
// and always until a day. One with no reason accepts nothing, nor does one
// past its end date (that day is still in it).
//
// Three older files are still read, as they were: .blit/rule-waivers.txt
// ("RULE PATH: reason"), .blit/cdc-waivers.txt (crossings and resets) and
// .blit/messages.txt ("ID", "ID: words"; its reason is the comment after it,
// and one with none still hides). accepted_move takes their lines over. What
// a person accepts for themselves alone is in a file of the same form in
// blit's state folder. What another tool has to read itself stays where that
// tool reads it: acceptedmarks.hpp.
//
// Each check says what it looked at and matched (AcceptedLooks), so that an
// entry that matches nothing any more is told in Problems.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"

namespace blit {

struct Accepted {
    enum Kind : u8 {
        kRule,      // a rule check's finding: what, the rule; where, the files
        kCrossing,  // a clock-domain crossing: from what, to where
        kReset,     // a reset: what, in the clock `where`
        kMessage,   // Vivado's: what, its ID; words it has
        kSecret,    // a possible secret: what, the rule; where, the files; words, its hash
        kAdvisory,  // a package's known vulnerability: what, the advisory; where, the package
        // Marks that their tools read themselves (acceptedmarks.hpp).
        kVerilator,
        kCppcheck,
        kTidy,
        kSemgrep,
        kAstGrep,
    } kind = kRule;
    std::string what, where, words;
    std::string reason, until;  // ("2027-06-30"; "": no end)
    std::string file;           // where it is written, a full path, and its line from 1
    u32 line = 0;
    u32 first = 0, last = 0;    // (a mark's: the lines it is for, 0: any)
    bool beside = false;        // (a mark's: a comment beside the code)
    bool partly = false;        // (a mark's: it has a condition blit does not read)
    bool mine = false;          // one person's own, not the project's
};

// What a checker found, to hold against an entry.
struct AcceptedFinding {
    Accepted::Kind kind = Accepted::kRule;
    std::string what, where, words;
    u32 line = 0;
    std::vector<std::string> aka = {};  // (an advisory's other names: CVE-...)
};
// A path as a pattern for it alone (its *, ? and [ are only characters).
std::string accepted_path(std::string_view path);
bool accepted_matches(const Accepted& a, const AcceptedFinding& f);
// A name as a pattern has it: a * is any run of characters (one_any: and ? any one).
bool accepted_name(std::string_view pattern, std::string_view name, bool one_any = false);

// ---------------------------------------------------------------- blit's own files

enum class AcceptedForm : u8 { kAll, kRules, kDomains, kMessages };
struct AcceptedText {
    std::vector<Accepted> list;
    std::vector<std::pair<u32, std::string>> wrong;  // lines that are none: the number (from 1) and why
    bool newer = false;                              // (a later blit wrote it: it is not written to)
};
AcceptedText accepted_read(std::string_view text, AcceptedForm form);
std::string accepted_begun();  // (a new accepted.txt: the comments that say how its lines are written)
// An entry as its line in accepted.txt.
std::string accepted_line(const Accepted& a);
// The file's text with one added (begun with what it is, where it was
// empty); "" and why, if it cannot be kept there.
std::string accepted_added(std::string_view text, const Accepted& a, std::string* why);

// A reason as it was typed: on one line, an end date at its end ("... until
// 2027-06-30") taken off it. "" and why: it gives none.
std::string accepted_reason(std::string_view typed, std::string* until, std::string* why);
// Whether a text is a day there is, as an entry's end is written ("2027-06-30").
bool accepted_day(std::string_view text);
// What a comment in front of a tool's own mark says ("Waived: reason"), and that read.
std::string accepted_comment(const std::string& reason, const std::string& until);
std::string accepted_comment_read(std::string_view comment, std::string* until);

// An older file's lines taken into accepted.txt, with the comments before
// them. What cannot be (a line with no reason, or that is no entry) is left.
struct AcceptedMove {
    std::string store, left;  // both files' new text (left "": nothing is left in it)
    size_t moved = 0, stay = 0;
};
AcceptedMove accepted_move(std::string_view store, std::string_view older, AcceptedForm form);

// ---------------------------------------------------------------- a project's

constexpr const char* kAcceptedFile = "/.blit/accepted.txt";
struct AcceptedOlder {
    const char* file;  // from the project's folder
    AcceptedForm form;
};
inline constexpr AcceptedOlder kAcceptedOlder[] = {
    {"/.blit/rule-waivers.txt", AcceptedForm::kRules}, {"/.blit/cdc-waivers.txt", AcceptedForm::kDomains}, {"/.blit/messages.txt", AcceptedForm::kMessages}};
// Whether a path is one of a project's files of them.
bool accepted_file(std::string_view path);
// Where one person's own for a project are ("": nowhere).
std::string accepted_mine(const std::string& root);

struct AcceptedStore {
    struct Wrong {
        std::string file, why;
        u32 line = 0;
    };
    std::vector<Accepted> list;
    std::vector<Wrong> wrong;
    std::string today;
    // The entry a finding is accepted by (null: none).
    const Accepted* find(const AcceptedFinding& f) const;
};
// Every file of a project here, as they are now.
AcceptedStore accepted_load(const std::string& root);
std::string accepted_today();  // "2026-12-31", by this machine's clock
std::string accepted_in_days(int days);  // the day that many days on
bool accepted_ended(const Accepted& a, std::string_view today);

// ---------------------------------------------------------------- whether each still matches

// The findings an entry matched in the last check that looked for it: -1,
// none looked; 0, and what is said of it.
struct AcceptedUse {
    i64 count = -1;
    std::string why;
};
// What a check looked at, kept until it runs again.
struct AcceptedLook {
    std::string root;
    std::function<AcceptedUse(const Accepted&)> use;
    std::function<void()> again;  // its findings told again, an entry having changed (or none)
    std::function<void(bool well)> over;  // (or none) the run it has been hearing of has ended
};
// Whether two project folders are one (a link to it opened, git's root its
// own name).
bool accepted_same_root(const std::string& a, const std::string& b);
// The main thread's: what every check of this window said last.
class AcceptedLooks {
public:
    void put(const std::string& who, AcceptedLook look) { looks_[who] = std::move(look); }
    AcceptedUse use(const std::string& root, const Accepted& a) const;
    // The tools' own marks in a project's files, as last read: one file's, or all of them.
    void marks(const std::string& root, const std::string& file, std::vector<Accepted> list);
    void every_mark(const std::string& root, std::vector<Accepted> list);
    std::vector<Accepted> marks(const std::string& root) const;
    std::vector<std::string> roots() const;  // that something was looked at in (each folder once)
    void changed(const std::string& root) const;
    void over(const std::string& who, bool well) const;
    // What is wrong with a project's entries: a line that is none, one that
    // matches nothing any more, one that has ended.
    std::vector<BuildProblem> problems(const std::string& root, const AcceptedStore& store) const;

    u64 set = 0;  // (their set in the Problems list)

private:
    std::map<std::string, AcceptedLook> looks_;
    std::map<std::string, std::map<std::string, std::vector<Accepted>>> marks_;  // by root and file
};
AcceptedLooks& accepted_looks();

// The checker an entry is for, as the page names it.
const char* accepted_checker(const Accepted& a);

}  // namespace blit
