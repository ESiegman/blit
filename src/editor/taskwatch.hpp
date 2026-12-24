#pragma once
// The files a task is run again for as they change (BuildTask::watch, "Rerun
// a task when files change…"): the project's folder watched (pathwatch.hpp),
// what changed in it held to the task's globs, and a burst of saves (Save
// all, a formatter over a folder, git changing branch) told of once, when it
// is over. A file written again with what it had is no change: a task that
// formats what it is run for comes to rest.
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// Globs as they are typed on a line: apart by blanks or commas (not those in {a,b}).
std::vector<std::string> watch_globs(std::string_view line);
// Whether a file (its path from the folder) is one of theirs. * is any part
// of a name, ? a character, [a-z] one of a set, {a,b} either, **/ any
// folders (or none). One with no / is of a file's name, wherever it is; a
// folder's name is of all that is in it ("src/"). The globs after a ! leave
// files out, whatever their order.
bool watch_match(const std::vector<std::string>& globs, std::string_view path);
// The folders not looked into, unless a glob names them: tools' own, that no
// one edits (.git, node_modules, .venv ...).
std::vector<std::string> watch_skipped(const std::vector<std::string>& globs);

// A burst of changes: over once none has come for kQuiet, or it has gone on
// for kLongest. (Times in ns, given: pure.)
class SaveBurst {
public:
    static constexpr u64 kQuiet = 250'000'000, kLongest = 5'000'000'000;
    void heard(u64 now) {
        if (!first_) first_ = now;
        last_ = now;
    }
    bool any() const { return first_ != 0; }
    // How long until it is over (0: it is).
    u64 left(u64 now) const {
        const u64 at = std::min(last_ + kQuiet, first_ + kLongest);
        return now >= at ? 0 : at - now;
    }
    u64 began() const { return first_; }
    void clear() { first_ = last_ = 0; }

private:
    u64 first_ = 0, last_ = 0;
};

class TaskWatch {
public:
    struct Burst {
        std::vector<std::string> files;  // from the folder, sorted
        u64 began = 0;                   // when the first was heard of (now_ns)
    };
    // `notify` on the watch's thread: a burst is over (or the watch has begun).
    TaskWatch(std::string root, std::vector<std::string> globs, std::function<void()> notify);
    ~TaskWatch();  // (never waits)
    TaskWatch(const TaskWatch&) = delete;
    TaskWatch& operator=(const TaskWatch&) = delete;

    bool take(Burst* out);  // the bursts over since last time, as one (false: none)
    bool begun() const;     // what changes from now on is told of

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
};

}  // namespace blit
