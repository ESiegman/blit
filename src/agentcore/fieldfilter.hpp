#pragma once
// The filter language of every view of rows: a table's (table.hpp), a log's
// and a recorded run's (logtable.hpp), a capture's (pcapfilter.hpp), an MPI
// program's output by rank (mpioutput.hpp), a command's (termblocks.hpp).
//
//     status >= 500 and not path ~ ^/health
//     (user = ada or user = "ada l") level >= warning
//     timeout "two words" !retry        user != null        name contains cc
//
// One field each: = == != < <= > >=, ~ and !~ (a regular expression,
// commonregex.hpp's, a capital in it makes case count), contains, and
// = null, != null (it has none, it has one). A word alone, or text in
// quotes, is looked for in the whole row. Tests side by side must all hold,
// as with and, &&; or, ||, not, ! and brackets do as they say. Case counts
// in a pattern with a capital, and nowhere else.
//
// != and !~ are what = and ~ are not: a row without the field passes them.
// Numbers are compared as numbers; where a number is asked for, text is
// neither more nor less. "level" goes by how serious a level's word is.
//
// A view says which fields there are (FilterNames) as a filter is read, and
// answers each test of a row (FieldFilter::pass).
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "commonregex.hpp"
#include "common.hpp"
#include "table.hpp"

namespace blit {

// One test, of a field or (kText) of the whole row.
struct FilterTest {
    enum Op : u8 { kText, kHas, kNull, kEq, kLt, kLe, kGt, kGe, kMatch, kContains } op = kText;
    std::string name;     // the field, as it was typed
    u32 field = 0;        // the view's own number for it
    std::string value;    // as it was typed, without its quotes
    std::string small;    // the same, its capitals made small
    bool quoted = false;  // (then "null" is that word)
    bool numeric = false;
    CellNumber num;
    int level = -1;       // (of "level": the level that value names)
    std::shared_ptr<const Regex> rx;

    // Whether a row passes whose field is this text; whose has no such field.
    bool holds(std::string_view text) const;
    bool holds_without() const { return op == kNull; }
    // The value, somewhere in a text, in either case.
    bool in(std::string_view text) const;
    // Two things compared: `order` below 0, 0, above.
    bool holds_order(int order) const;
};

// The names a view's fields have.
class FilterNames {
public:
    virtual ~FilterNames() = default;
    // A test read: its field put in it (and its value read, where the view's
    // values are of kinds of their own). False, and why, if it cannot be.
    virtual bool field(FilterTest* /*t*/, std::string* /*why*/) { return true; }
    // A word alone that asks for a field, not for text: `t` made that (1);
    // text (0); neither, and why (-1).
    virtual int alone(FilterTest* /*t*/, std::string* /*why*/) { return 0; }
    // Whether there is a field of this name for certain. Only after one are
    // "eq" and "is" operators, not words: a log may say "service is down".
    virtual bool known(std::string_view /*name*/) { return false; }
    // Whether any name may be a field: then a ")" that closes nothing is text.
    virtual bool any_name() const { return true; }
    // Whether \n, \r, \t and \x41 in quotes are those bytes.
    virtual bool escapes() const { return false; }
};

class FieldFilter {
public:
    enum Op : u8 { kAnd, kOr, kNot, kTest };
    struct Node {
        Op op = kTest;
        int a = -1, b = -1;  // (kTest: a is its test)
    };

    // What was typed, read. False, and why, when it is no filter. Nothing
    // typed is one that every row passes.
    static bool read(std::string_view typed, FilterNames& names, FieldFilter* out, std::string* why);
    // One test alone (`no`: what does not hold).
    static FieldFilter of(FilterTest t, bool no);

    bool empty() const { return nodes_.empty(); }
    const std::vector<FilterTest>& tests() const { return tests_; }
    const std::vector<Node>& nodes() const { return nodes_; }
    int root() const { return root_; }

    // `holds(test)`: whether that test holds of the row.
    template <class Holds>
    bool pass(const Holds& holds) const {
        return nodes_.empty() || at(root_, holds);
    }

private:
    friend struct FilterReader;
    template <class Holds>
    bool at(int node, const Holds& holds) const {
        const Node& n = nodes_[static_cast<size_t>(node)];
        switch (n.op) {
            case kAnd: return at(n.a, holds) && at(n.b, holds);
            case kOr: return at(n.a, holds) || at(n.b, holds);
            case kNot: return !at(n.a, holds);
            default: return holds(tests_[static_cast<size_t>(n.a)]);
        }
    }
    std::vector<Node> nodes_;
    std::vector<FilterTest> tests_;
    int root_ = -1;
};

// A value read for its operator: a number, a level's word, a pattern, null.
// False, and why, if it cannot be compared so.
bool filter_value(FilterTest* t, std::string* why);

// How serious a level's word is, as loggers write it ("WARN", "warning",
// "W", "INFO+2"): 0 a fault, 1 error, 2 warning, 3 notice, 4 info, 5 debug;
// -1: it is none.
int filter_level(std::string_view word);
// The words of the levels a test of "level" holds for.
std::vector<std::string> filter_level_words(const FilterTest& t);

// A line of text as a row: "text" is all of it, and so are the fields it
// prints itself ("step=3", "loss = 0.5").
bool filter_line_field(std::string_view line, std::string_view name, std::string_view* value);
bool filter_line_holds(const FilterTest& t, std::string_view line);

}  // namespace blit
