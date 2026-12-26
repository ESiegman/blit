#pragma once
// The answers given to blit's questions (Status::ask's line to type), kept
// per question and per command, in blit's state.db (ask_history,
// blitstate.cpp): Up and Down in the box go through them, and "Repeat the
// last command" gives them again (src/app/appcmduse.cpp). What was looked
// for in the find box is kept with them, each of its fields as a question. An answer that
// must not be kept says so where it is asked for (AskKeep); one that looks
// like it has a password or a token in it is not kept either.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class StateDb;

// What becomes of an answer. kNever: it has, or may have, a secret in it (a
// token, a password, a URL with one): never written down, never offered
// again, never given by "Repeat the last command". Every question that
// takes one asks with it.
enum class AskKeep : u8 { kKeep, kNever };

// A question without what changes from one time to the next: what is in
// brackets, numbers, names in quotes.
std::string ask_key(std::string_view prompt);
// Whether an answer looks like it carries a secret: a URL with a password,
// token=, a known token's start, an Authorization header, --password.
bool ask_secret(std::string_view answer);

struct AskAnswer {
    std::string prompt;   // ask_key's
    std::string command;  // the command that asked ("": none)
    std::string text;
};

// One of the answers a command was given as it last ran: what "Repeat the
// last command" gives again. `mode` is the box's own (App::kFindInput ...).
struct CommandAnswer {
    int mode = 0;
    std::string prompt;      // ask_key's
    std::string text;        // what was typed, the row chosen, the path
    bool typed = false;      // a list's: what was typed, not a row
    bool withheld = false;   // not kept (a secret, a list that changes as one types): asked again
    std::vector<std::string> rows{};  // a list's rows marked, when several were
};

inline constexpr size_t kAskKept = 2000;        // answers in all
inline constexpr size_t kAskLongest = 2000;     // bytes of one
inline constexpr size_t kAskOffered = 100;      // of one question
inline constexpr size_t kFoundKept = 50;        // of what one of the find box's fields looked for

class AskHistory {
public:
    // One given now (moved to the front when it was given before), and with
    // `most` no more than that many of the question kept. False: not one to keep.
    bool add(std::string_view prompt, std::string_view command, std::string_view text, size_t most = 0);
    // What this question was answered with, or a like one of the same command, the latest first.
    std::vector<std::string> list(std::string_view prompt, std::string_view command) const;
    // Takes one of list()'s answers out, wherever it came from. What went: the rows to forget in state.db.
    std::vector<AskAnswer> forget(std::string_view prompt, std::string_view command, std::string_view text);
    void clear() { all_.clear(); }
    size_t size() const { return all_.size(); }
    void put_oldest(AskAnswer a) { all_.push_back(std::move(a)); }  // (loading, the latest first)

private:
    std::vector<AskAnswer> all_;  // the latest first
};

// Up and Down through a question's answers: Up an older one, Down a newer,
// and past the newest what was being typed.
class AskWalk {
public:
    void start(std::vector<std::string> list) { list_ = std::move(list), at_ = 0, draft_.clear(); }
    // by: 1 older, -1 newer. False: there is none that way (the box keeps what it has).
    bool step(int by, const std::string& typed, std::string* out);
    size_t count() const { return list_.size(); }
    // Whether what is typed is an answer gone back to, as it was given.
    bool shown(const std::string& typed) const { return at_ && list_[at_ - 1] == typed; }
    // The one shown is taken out; in its place the next older, or with none the next newer, or what was being typed.
    std::string forget();

private:
    std::vector<std::string> list_;
    size_t at_ = 0;  // 0: what is being typed; n: list_[n - 1]
    std::string draft_;
};

void ask_history_load(StateDb& db, AskHistory* out);
bool ask_history_keep(StateDb& db, const AskAnswer& a, i64 now, std::string* why = nullptr, size_t most = 0);  // (most: as add's)
bool ask_history_drop(StateDb& db, const AskAnswer& a, std::string* why = nullptr);  // (one of them)
bool ask_history_forget(StateDb& db, std::string* why = nullptr);

}  // namespace blit
