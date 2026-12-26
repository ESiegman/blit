#pragma once
// Finding files by name and lines by what is in them, under one folder.
//
// The folder is read once into a list of paths (in the background; files a
// .gitignore or .git/info/exclude leaves out are left out here too, and so
// are the usual build folders). A search for names ranks that list with the fuzzy matcher; a
// search for text reads the files, several at a time, and reports the lines
// that have every word typed in them. Both run on the job queue
// (jobqueue.hpp) and can be overtaken: a new search drops the one under way. Nothing here knows about
// windows; whoever uses it is told (set_notify) when there is something new
// to show and reads it with results().
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "fuzzy.hpp"
#include "jobqueue.hpp"

namespace blit {

struct FinderOptions {
    // More to leave out, in .gitignore's own syntax ("*.log", "/dist/").
    std::vector<std::string> ignore;
    bool gitignore = true;           // leave out what .gitignore files, and a repository's own .git/info/exclude, say
    bool hidden = true;              // show files and folders whose names start with a dot
    u32 max_files = 500000;          // a folder with more is listed this far
    u64 max_file_bytes = 8u << 20;   // a search for text passes over larger files
    // The session's other folders (on this machine, as the first is): their
    // files listed after the first's, by paths from it ("../fpga/top.sv").
    std::vector<std::string> also;
};


// The files under a folder: their paths from it, one after another.
struct FileIndex {
    std::string root;
    std::string names;
    std::vector<u32> offs;  // where each path starts in names; one more at the end
    bool truncated = false; // there were more than max_files
    u32 remote_walk = 0;    // a folder on another machine: the list as its agent keeps it (remote.hpp), searched there
    std::shared_ptr<const FinderOptions> walked;  // (such a one: how it was listed, to list it again once its agent has let go of that)
    std::string error;      // (one that could not be listed: why, as a search of it says)
    // From `outputs` to `outputs_end`: what the build made that is opened
    // by name (an ELF, a HEX or BIN, a map file) in the build folders left
    // out above. Go to file finds them, after the rest; a search for text
    // leaves them out (sources()).
    u32 outputs = ~0u, outputs_end = ~0u;
    bool output(size_t i) const { return i >= outputs && i < outputs_end; }
    size_t sources() const { return std::min<size_t>(size(), outputs); }
    size_t size() const { return offs.empty() ? 0 : offs.size() - 1; }
    std::string_view path(size_t i) const { return std::string_view(names).substr(offs[i], offs[i + 1] - offs[i]); }
};

// A path of the list made whole: its folder's, with the "../" a folder of
// `also` is reached by taken off the folder.
std::string index_path(const FileIndex& ix, std::string_view rel);
// The path from `from` to `to` (both whole, on this machine): "../b/c".
std::string relative_to(const std::string& from, const std::string& to);

struct FindHit {
    u32 file = 0;           // which file of the index
    u32 line = 0, col = 0;  // a search for text: the line (from 0) and the byte in it where the first word is
    int score = 0;          // a search for names: how good the match is
    std::string text;       // a search for text: the line, cut if it is very long
    u32 count = 1;          // a search for a phrase or a pattern: how many matches start on the line
};

// How a search for text reads what is typed: words, each anywhere on the
// line (as it comes); the whole of it as it stands (a phrase, for
// replacing); or a regular expression in Vim's syntax (regex.hpp). Small
// letters match either case unless `exact`.
struct TextQuery {
    bool regex = false, phrase = false, exact = false;
    bool word = false;  // whole words only: no letter, digit or underscore just before or after
    bool operator==(const TextQuery&) const = default;
};

// Which of the folder's files a search for text looks in: those the
// globs let in (each a .gitignore-style pattern; one with no slash is
// matched against every part of the path; any `include` at all: only what
// one of them matches; an `exclude`: never), under `folder` (a path from
// the root ending in "/"; empty: all of it), and, with `only`, just those
// (paths from the root: the changed files, the open ones; a folder, ending
// in "/", is all that is in it). `texts`, by
// path from the root: what to search in place of the file on disk (an
// open file's text with changes not yet saved). `skip_generated`: files
// whose first lines say they were generated are passed over.
struct FindScope {
    std::vector<std::string> include, exclude;
    std::string folder;
    std::shared_ptr<const std::vector<std::string>> only;
    std::shared_ptr<const std::vector<std::pair<std::string, std::string>>> texts;
    bool skip_generated = false;
    std::vector<FuzzyTerm> filters;  // and what is typed with the text itself ("ext:cpp", "!test/": text_asked), all of which must let it in
    bool any() const { return !filters.empty() || !include.empty() || !exclude.empty() || !folder.empty() || only || skip_generated; }
    // What tells one scope from another (for keeping a search to narrow).
    std::string key() const;
    // Does a path from the root pass?
    bool lets_in(std::string_view rel) const;
    // Which of the paths `only` has: its files, and what is in its folders
    // (one ending in "/", as git names a new folder; "": every path).
    std::vector<u32> only_of(const FileIndex& ix) const;
    // The globs as typed ("*.cpp src/ !test/"): `!` or `-` in front leaves out.
    static void parse(std::string_view typed, std::vector<std::string>* include, std::vector<std::string>* exclude);
    // Leaves out what the setting search.ignore says (lines as .gitignore has them; not its comments, nor what a ! would take back).
    void leave_out(const std::vector<std::string>& rules);
    // Does a glob match a path from the root (see above)?
    static bool matches(std::string_view glob, std::string_view rel);
};

// Whether a file's first lines say it was made by a tool ("@generated",
// "DO NOT EDIT", "Generated by", "automatically generated").
bool generated_marker(std::string_view head);

// A phrase's or a regular expression's matcher, for a search for text:
// blit's (Vim's patterns, src/core/findmore.cpp); its agent is asked for
// the plain text a pattern has, and has none.
class TextPattern {
public:
    virtual ~TextPattern() = default;
    // How long what it looks for is, as a search goes by (fewer than 2
    // letters: not searched for); 0 when it is no pattern or an empty one.
    virtual size_t length() const = 0;
    // The lines of `text` it is on, each with how many matches start
    // there; false for a binary file.
    virtual bool lines(std::string_view text, u32 file, size_t room, std::vector<FindHit>* out) const = 0;
    // How many matches start in `line`, and where the first does.
    virtual u32 count(std::string_view line, size_t* first) const = 0;
    // The plain text every match has (another machine's agent is asked for
    // the lines with it, in either case).
    virtual std::string required() const = 0;
    // Whether it ran out of its time in some file since it was made.
    virtual bool overran() const = 0;
};

// What blit's finder has that its agent's does not (src/core/findmore.cpp,
// finder_hooks()): folders on another machine, listed and searched there;
// the session's other folders and what the build made, on the list's end;
// and patterns. Any of them may be null (the agent's are all null).
struct FinderHooks {
    // Whether a path is another machine's (ssh://host/path).
    bool (*elsewhere)(std::string_view path) = nullptr;
    // Another machine's folder, listed by its agent into `ix` (its
    // remote_walk; or its root and why it could not be).
    void (*walk_elsewhere)(const std::string& root, const FinderOptions& o, FileIndex* ix) = nullptr;
    // After a folder's own files: more on the list's end (with `hooks`,
    // for the walks of other folders it makes).
    void (*walk_more)(FileIndex* ix, const FinderOptions& o, const std::atomic<u64>* epoch, u64 mine, const FinderHooks& hooks) = nullptr;
    // A phrase or a pattern as TextQuery reads it.
    std::unique_ptr<TextPattern> (*pattern)(std::string_view typed, TextQuery how) = nullptr;
    // Another machine's listed files (ix.remote_walk) searched there for
    // the lines with `asked` in them (among: only these): false, and why,
    // when there was no answer; `stopped` says when it is no longer wanted.
    // no_generated: not in files that say they were generated. too_big: how
    // many it passed over for their size.
    bool (*grep_elsewhere)(const FileIndex& ix, const std::vector<u32>* among, const std::string& asked, u64 max_bytes, size_t room, bool no_generated, std::vector<FindHit>* hits,
                           std::vector<u32>* files, bool* capped, u64* too_big, const std::function<bool()>& stopped, std::string* why) = nullptr;
};

struct FindResults {
    std::shared_ptr<const FileIndex> index;
    std::vector<FindHit> hits;  // names: best first; text: in the order of the files
    u64 matched = 0;            // how many there are in all (hits holds only so many)
    u64 files_hit = 0;          // text: in how many files
    u64 too_big = 0;            // text, once made to the end: how many files were passed over for their size (FinderOptions::max_file_bytes)
    bool text = false;          // these answer a search for text
    bool indexing = false;      // the folder is still being read
    bool searching = false;     // the search is still under way: these are the hits so far
    bool capped = false;        // text: it stopped at kMaxLines; there may be more
    u64 serial = 0;             // of the search they answer
    std::string note;           // why there is nothing (a pattern another machine cannot be asked for, or no connection to it)
};

class Finder {
public:
    static constexpr size_t kMaxNames = 1000;  // hits kept from a search for names
    // And from a search for text: enough that it is seldom met; the hits
    // come as they are found, and only those on show are drawn.
    static constexpr size_t kMaxLines = 100000;

    // (hooks: what more it can do, finder_hooks() in blit; kept, not copied.)
    explicit Finder(const FinderHooks* hooks = nullptr);
    ~Finder();
    Finder(const Finder&) = delete;
    Finder& operator=(const Finder&) = delete;

    // Called on a worker thread whenever results() has something new.
    void set_notify(std::function<void()> fn);
    void set_options(FinderOptions o);
    // Files that come first among those a search for names finds as good as
    // each other (the ones open, and those opened lately): paths from the
    // folder. `boosts`, if given (one for each path), are added to their
    // scores: how much each has been used lately (frecency).
    void set_preferred(std::vector<std::string> paths, std::vector<int> boosts = {});
    // Files open from outside the folder (init.lua, another project's), by
    // their whole paths: Go to file finds them too, after the folder's.
    void set_outside(std::vector<std::string> paths);
    // Reads the folder (again). Searches made meanwhile are answered from
    // the list as it was, and once more when the new one is there.
    void index(const std::string& root);
    // Starts a search; the number it returns is in the results that answer it.
    u64 find_names(std::string_view typed);
    u64 find_text(std::string_view typed, TextQuery how = {}, FindScope scope = {});
    void cancel();

    std::shared_ptr<const FindResults> results() const;
    std::shared_ptr<const FileIndex> files() const;  // the list as last read (null before the first reading is done)
    bool idle() const;
    void wait_idle() const;  // for tests
    // Waits, but no longer than so many milliseconds. True if it has finished.
    bool wait_idle_for(int ms) const;

    // The pieces, for tests and benchmarks.
    static std::shared_ptr<FileIndex> walk(const std::string& root, const FinderOptions& o, const std::atomic<u64>* epoch = nullptr, u64 mine = 0,
                                           const FinderHooks* hooks = nullptr);
    // A path's pattern, for all of blit: "*" and "?" stop at a slash; "**/" is
    // any folders or none, "**" elsewhere any text, slashes too ("src/**.py");
    // "[a-z]" and "[!a]" one of a set, never a slash; a backslash takes the
    // next character as it is. (A name's * and ?: wild_match in strutil.hpp.)
    static bool glob(std::string_view pattern, std::string_view text);
    // `among`, if given: only these files (in the order of the list) are looked at. `matched`, if given, gets every file that matched, in that order.
    // `preferred` (in order): files that come first among equals; `boost`
    // (one for each of them, or none), added to each one's score.
    static void rank_names(const FileIndex& ix, std::span<const FuzzyTerm> terms, FindResults* out, const std::atomic<u64>* epoch = nullptr, u64 mine = 0,
                           const std::vector<u32>* among = nullptr, std::vector<u32>* matched = nullptr, std::span<const u32> preferred = {},
                           std::span<const int> boost = {});
    // Lines of `text` that have every term in them, appended to `out` (at most `room` of them). Returns false for a binary file.
    static bool grep(std::string_view text, std::span<const FuzzyTerm> terms, u32 file, size_t room, std::vector<FindHit>* out);
    // Whether a file a search for text did not read was passed over for its
    // size alone: larger than that, and text by its first bytes (and, with
    // no_generated, not one that says it was generated).
    static bool too_big(const std::string& path, u64 max_bytes, bool no_generated);

private:
    void post_search(bool supersede);
    void search_job(const CancelToken& t);  // the searches
    void walk_job(const CancelToken& t);    // the reading of the folder
    void search_names(u64 serial, const std::string& typed, std::shared_ptr<const FileIndex> ix, const CancelToken& t);
    void search_text(u64 serial, const std::string& typed, TextQuery how, const FindScope& scope, std::shared_ptr<const FileIndex> ix, const CancelToken& t);
    void publish(std::shared_ptr<FindResults> r);

    const FinderHooks* hooks_;
    bool elsewhere(std::string_view path) const { return hooks_ && hooks_->elsewhere && hooks_->elsewhere(path); }
    mutable std::mutex mu_;
    mutable std::condition_variable_any settled_;
    std::function<void()> notify_;
    FinderOptions opt_;
    // What is wanted (under mu_): a folder to read, a search to make.
    std::string want_root_;
    bool want_index_ = false;
    u64 want_serial_ = 0, done_serial_ = 0;
    bool want_text_ = false;
    TextQuery want_how_{};
    FindScope want_scope_;
    std::string want_typed_;
    bool busy_ = false, indexing_ = false;
    bool live_ = false;  // somebody still wants the answer to the last search (it is made again when the folder has been read again)
    // set_preferred's paths (under mu_), and, kept by the worker thread,
    // those files as places in the list they were looked for in.
    std::vector<std::string> pref_;
    std::vector<int> pref_boosts_;
    u64 pref_gen_ = 0, pref_done_ = ~0ull;
    std::shared_ptr<const FileIndex> pref_ix_;
    std::vector<u32> pref_files_;
    std::vector<int> pref_file_boosts_;
    // set_outside's paths (under mu_), and, kept by the worker thread, the
    // list with them on its end, for the list it was made from.
    std::vector<std::string> outside_;
    u64 outside_gen_ = 0, outside_done_ = ~0ull;
    std::shared_ptr<const FileIndex> outside_of_, outside_ix_;
    std::shared_ptr<const FileIndex> index_;
    std::shared_ptr<const FindResults> results_;
    // Searches of each kind that were made to the end, kept by the worker
    // thread: what was typed and the files each found. Something typed onto
    // the end of one can only be found in those files (every word of it
    // holds a word typed then), so only they are looked through. Several
    // are kept, each typed onto the one before (the letters as they were
    // typed), so that after Backspace the search is the shorter one's and
    // not one through every file again.
    struct Base {
        std::string typed;
        std::shared_ptr<const FileIndex> index;
        std::vector<u32> files;
        u64 when_ns = 0;  // text: when every file was last looked through
        u64 too_big = 0;  // (and how many were passed over then for their size)
    };
    struct Bases {
        std::vector<Base> kept;  // shortest first
        // The longest kept that `typed` is typed onto, or null.
        // (`names`: the terms typed now, for a search for names, whose
        // filters may leave out less as they are typed: fuzzy_narrows.)
        const Base* under(std::string_view typed, const std::shared_ptr<const FileIndex>& ix, u64 now_ns, u64 max_age_ns, const std::vector<FuzzyTerm>* names = nullptr) const;
        // A search made to the end: those it is not typed onto go.
        void add(Base b);
    };
    Bases names_bases_, text_bases_;
    JobLane search_, walk_;  // (last: closed before anything their jobs use is gone)
};

}  // namespace blit
