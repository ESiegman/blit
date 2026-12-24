#pragma once
// What contractread.cpp and contractcheck.cpp share (contracts.hpp): a file
// as it was read, and its words.
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "contracts.hpp"

namespace blit {

inline constexpr size_t kNoWord = ~size_t{0};

// A stretch of code as its words.
struct CodeWords {
    std::string_view t;
    std::vector<SigToken> k;

    CodeWords(std::string_view text, SigRange in) : t(text), k(sig_tokens(text, in)) {}
    size_t size() const { return k.size(); }
    std::string_view w(size_t i) const { return i < k.size() ? t.substr(k[i].a, k[i].b - k[i].a) : std::string_view(); }
    bool name(size_t i) const { return i < k.size() && k[i].kind == SigToken::kName; }
    // Whether the marks at i and after it, written together, are `op` ("+=" is two words).
    bool op(size_t i, std::string_view op) const;
    // Past the bracket that closes the one at i, at most `end`.
    size_t closed(size_t i, size_t end) const;
    // Past the template arguments that open at i; i itself where it opens none.
    size_t angles(size_t i, size_t end) const;
    // The parts between the commas of the brackets at `open`, each [from, to).
    std::vector<std::pair<size_t, size_t>> parts(size_t open, size_t end) const;
    std::string text(size_t from, size_t to) const;  // as written, its breaks and comments made spaces

    // The name a declaration that starts at i declares, and its type's words
    // but for namespaces and const; kNoWord where nothing is declared.
    size_t declared(size_t i, size_t end, std::vector<std::string>* types, bool* refers = nullptr) const;
};

// Where a lock or a piece of data is, written one way: "q.mu" for q->mu,
// &q->mu and this->q->mu; "*.mu" for Queue::mu, some queue's; "" where it is
// no place (a call with arguments).
std::string code_place(const CodeWords& c, size_t from, size_t to);
std::string code_place(std::string_view text);
std::string_view last_part(std::string_view place);  // "mu" of "q.mu"

// Whether a name says it is a lock's: mu_, queue_lock, xMutex.
bool lock_name(std::string_view name);

struct CommentSentence {
    std::string tag;   // a documentation command: "pre", "throws", "param", "context" ("" none)
    std::string about; // what the command names: a parameter, an exception
    std::string text;
    u32 line = 0;
};

struct ContractFile {
    std::string path, text;
    SigFile sigs;
    std::vector<u64> line_starts;
    struct Said {  // of a signature, by its place in sigs.sigs
        std::vector<ContractRule> rules;  // from the code
        std::vector<CommentSentence> comment;
    };
    std::vector<Said> said;
    struct Variable {
        std::string cls, name;
        std::vector<std::string> types;
        u32 line = 0;
        std::string lock;            // (an annotation's)
        bool pointee = false;
        std::vector<std::string> before, after;  // locks taken after it, and before it (ACQUIRED_BEFORE, ACQUIRED_AFTER)
        std::vector<CommentSentence> comment;
    };
    std::vector<Variable> variables;
    std::map<std::string, std::vector<std::string>> bases;  // a class's last name: those it derives from
    std::set<std::string> guards;                           // classes whose variables hold a lock
    std::map<std::string, std::string> constants;           // names with a number for a value
    std::set<u32> waived;                                   // lines a NOLINT is for

    u32 line_at(u64 at) const;
    u32 col_at(u64 at) const;
    std::string cls_of(const Signature& s) const;  // its class's last name
};

// The rules a comment's sentences say. `lock`: whether a name is a lock's
// here; `param`: a parameter's; `constant`: a name with a known value.
struct CommentNames {
    std::function<bool(std::string_view)> lock, param, constant;
};
std::vector<ContractRule> comment_rules(const std::vector<CommentSentence>& said, const CommentNames& names);
// The lock a comment says a variable is guarded by ("" none); the variables one on a lock says it guards.
std::string comment_guard(const std::vector<CommentSentence>& said, const std::function<bool(std::string_view)>& lock);
std::vector<std::string> comment_guards(const std::vector<CommentSentence>& said);

}  // namespace blit
