// A change reviewed in call order (A3): the functions a diff changed, put
// into chains by the calls between them, each chain starting where a
// caller is outside the change, each test after what it tests; chains
// that share no call are independent parts. Pure: the app gives it the
// diff's lines, the functions the grammar found, and what git grep found.
#pragma once

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The lines a diff (git diff -U0) changed in each file as it is now, by its
// path from the repository's root, counted from 1. A deletion marks the
// line after which it was.
std::map<std::string, std::set<u32>> diff_changed_lines(std::string_view diff);

struct CoFunc {
    std::string path, name;  // (path: from the repository's root)
    u32 line = 0, end = 0;   // its lines, from 1
    bool test = false;       // in a test's file, or named as one
    std::string body;        // its text
    std::vector<u32> changed;  // its lines the diff changed
    std::string key;         // (what a reviewed mark is kept by: its place and its changed text)
};

// Is this file a test's? (tests/, test_x.c, x_test.go, x.test.ts, x_spec.rb...)
bool co_test_path(std::string_view path);

struct CoRow {
    size_t fn = 0;      // into the functions
    u32 depth = 0;      // how far down its chain
    bool test = false;  // a test, after what it tests
};
struct CoPart {
    std::vector<CoRow> rows;
};
// The functions in call order: parts (connected by calls), each a list of
// chains. calls[i]: the functions i calls.
std::vector<CoPart> call_order(const std::vector<CoFunc>& fns, std::vector<std::vector<size_t>>* calls = nullptr);

// Callers outside the change: from git grep -n -w's lines ("path:line:text"),
// each function's (by name) places that call it and are in no function of
// the change. Up to `most` places kept for each; all counted.
struct CoReach {
    u32 count = 0, tests = 0;  // (tests: of them, in tests' files)
    std::vector<std::string> places;  // "path:line"
};
std::vector<CoReach> co_outside(const std::vector<CoFunc>& fns, std::string_view grep, size_t most = 3);

// A C++ operator's name ("operator[]", "operator bool"): what uses it does not name it.
bool co_operator(std::string_view name);

// The branch a review of `branch` is against, from the repository's branches
// (git for-each-ref's "%(refname) %(symref)" lines): its default one, which
// origin/HEAD names (here, or only as origin's), else main, master, develop
// or trunk, whichever there is. "HEAD" on that branch itself, on none, or
// where there is no such branch.
std::string co_base(std::string_view refs, std::string_view branch);

// A short hash of text, for a reviewed mark's key.
std::string co_hash(std::string_view s);

}  // namespace blit
