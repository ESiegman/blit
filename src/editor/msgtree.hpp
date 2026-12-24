#pragma once
// Binary message formats read as a tree: Protocol Buffers, CBOR and
// MessagePack by what is in the bytes, Protocol Buffers by a .proto too,
// and any binary file by a Kaitai Struct description (.ksy). Every value
// knows its bytes, so that the tree and the bytes can be shown together
// (appmessages.cpp).
//
// To add a format: a row in msg_formats() (msgtree.cpp), its `read` in a
// file of its own. It adds nodes to a MsgTree as it goes: whatever the
// bytes are, what was read stays in the tree, with a problem where the
// reading stopped. Nothing else has a list of the formats, and nothing
// that shows a tree knows one.
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common.hpp"

namespace blit {

struct MsgNode {
    static constexpr u32 kNone = ~0u;
    enum Kind : u8 { kValue, kMap, kList } kind = kValue;
    bool bad = false;       // it could not be read, or not all of it (its tree's problems say why)
    bool later = false;     // read when it is asked for (MsgTree::more)
    bool inside = false;    // its bytes are those it was unpacked from, not its own
    bool quoted = false;    // the value is text, written as JSON writes it
    bool word = false;      // the value is a name or bytes in hex, a string in JSON though it look like a number
    u8 reads = 0;           // the ways its bytes can be read (msg_readings), 0: one way only
    u8 reading = 0;         // and which this is
    std::string name;       // "id", "3", "[2]"
    std::string type;       // "varint", "text", "tag 1, seconds since 1970"
    std::string value;      // as shown (a map's or a list's: what it stands for, a date say)
    u64 at = 0, len = 0;    // its bytes in the file, its key and its length with them
    u32 head = 0;           // how many of them are its key and its length
    u32 parent = kNone, first = kNone, last = kNone, next = kNone;  // the tree
    u32 count = 0;          // its children
    u32 def = 0;            // the line that describes it in a .proto or .ksy, from 1 (0: none)
    u32 def_file = 0;       // of MsgTree::files
    u32 ref = 0;            // its format's own
};

struct MsgTree;

// What reads a tree's `later` nodes: open() reads those under a node.
class MsgMore {
public:
    virtual ~MsgMore() = default;
    virtual void open(MsgTree& t, u32 node, std::stop_token stop) = 0;
};

struct MsgTree {
    static constexpr u32 kMost = 1'000'000;  // values read, at most

    struct Problem {
        u32 node;
        u64 at;  // the byte
        std::string text;
    };

    std::vector<MsgNode> nodes;      // [0]: the whole message
    std::vector<Problem> problems;   // in the order they were met (kProblems at most)
    std::vector<std::string> files;  // that describe it
    u64 from = 0, size = 0;          // the first byte read, and the file's size
    u64 to = 0;                      // how far it was read
    u32 stopped = MsgNode::kNone;    // the problem that it stopped at, short of its end (kNone: it went on to the end)
    bool full = false;               // at kMost values
    bool elsewhere = false;          // what comes after `to` may be part of it: some of it is read by its place
    std::shared_ptr<MsgMore> more;

    // A node under `parent` (MsgNode::kNone: the root). Its number; past
    // kMost, that of one that is in no tree, and `full`.
    u32 add(u32 parent, std::string name, u64 at);
    void attach(u32 parent, u32 node);  // one added with no parent, made the last of a node's
    MsgNode& operator[](u32 i) { return nodes[i]; }
    const MsgNode& operator[](u32 i) const { return nodes[i]; }
    void bad(u32 node, u64 at, std::string text);
    void stop(u32 node, u64 at, std::string text);  // and nothing after it is read
    // "header.sizes[2]": the names from the root down to it ("" for the root).
    std::string path(u32 node) const;
    // The value under a node (its children's) as JSON.
    std::string json(u32 node) const;
    // The smallest value whose bytes have this one among them (kNone: none).
    u32 at_byte(u64 byte) const;
};

// The ways some bytes can be read where the format doesn't say which: for
// MsgNode::reads, their names, in the order `t` steps through them.
enum MsgReads : u8 { kReadOne, kReadVarint, kReadFixed32, kReadFixed64, kReadLength, kReadCbor, kReadMsgpack };
std::span<const std::string_view> msg_readings(u8 reads);

struct MsgFormat;

// What is to be read, and how.
struct MsgAsk {
    const MsgFormat* format = nullptr;
    std::shared_ptr<const std::string> bytes;  // the whole file
    u64 from = 0;                              // from this byte on
    std::string description;                   // the path of the .proto or .ksy
    std::string message;                       // which of the .proto's messages it is ("": the first)
    std::map<u64, u8> chosen;                  // at a byte, the reading chosen for what starts there
    // A file read (a description, or one that it imports; false: not there).
    std::function<bool(const std::string& path, std::string* text)> file;
    std::vector<std::string> roots;            // folders an import may be under, besides the description's own
};

struct MsgFormat {
    std::string_view id, name;       // "cbor", "CBOR"
    std::string_view endings;        // its files', a space after each ("" none of its own)
    std::string_view description;    // what it is read by: ".proto", ".ksy", "" nothing
    // How well some bytes fit it, read alone: 0 they are not that, more is
    // surer (null: it can't say).
    int (*fits)(std::string_view bytes);
    bool (*read)(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop);  // false: nothing was read (the description is no good)
};
std::span<const MsgFormat> msg_formats();
const MsgFormat* msg_format(std::string_view id);
// The format of a file by its name's ending, else by its bytes (null: none
// that shows).
const MsgFormat* msg_guess(std::string_view path, std::string_view bytes);
bool msg_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop = {});

// Its readers (msgproto.cpp, msgcbor.cpp, msgpack.cpp, ksyread.cpp).
int msg_proto_fits(std::string_view bytes);
int msg_proto_stream_fits(std::string_view bytes);
int msg_cbor_fits(std::string_view bytes);
int msg_pack_fits(std::string_view bytes);
bool msg_proto_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop);
bool msg_proto_stream_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop);
bool msg_cbor_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop);
bool msg_pack_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop);
bool msg_ksy_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop);

// For them: bytes as they are shown ("89 50 4e 47 … (1,024 bytes)"), text
// as JSON writes it (cut where it is long), a floating-point number in the
// fewest digits that read back the same, seconds since 1970 as a date
// ("2026-12-24T01:29:07Z"), whether bytes are text to be read, what is
// said of a value whose bytes are not all there.
std::string msg_bytes(std::string_view bytes);
std::string msg_text(std::string_view text);
std::string msg_float(double v, bool single = false);
std::string msg_time(i64 seconds, u32 nanos = 0);
bool msg_printable(std::string_view bytes);
std::string msg_value(const MsgNode& n, size_t most);  // its value in `most` bytes, "…" where it is cut
std::string msg_cut(u64 there, u64 of);  // "cut short: 3 of its 8 bytes are there"

// The styles of a page's runs: view_fill's, and the feature's own two.
enum MsgStyle : u8 { kMsgPlain = 0, kMsgName = 3, kMsgQuiet = 4, kMsgBad = 5 };

// A tree as the lines of a tab: its title, how far it was read (a line or a
// few), then the values: what is open, and what each line is of.
class MsgPage {
public:
    static constexpr u32 kShown = 2000;  // children of one node shown at first (or around one gone to), and more at a time

    MsgPage(std::shared_ptr<MsgTree> tree, std::string title);
    // What was open in the page of an earlier reading of the same file, by
    // its names, opened here.
    void carry(const MsgPage& was);

    struct Text {
        std::string text;
        std::vector<u32> off;
        std::vector<u8> style;
    };
    Text fill();  // (and what each line is of)

    MsgTree& tree() { return *tree_; }
    const MsgTree& tree() const { return *tree_; }
    u32 node_at(u64 line) const { return line < rows_.size() ? rows_[line].node : MsgNode::kNone; }
    // A line that stands for children not shown: those before the ones that are, or after.
    enum More : u8 { kNoMore, kBefore, kAfter };
    More more_at(u64 line) const { return line < rows_.size() ? rows_[line].more : kNoMore; }
    i64 line_of(u32 node) const;  // (-1: it is in none)
    bool open(u32 node) const { return open_.contains(node); }
    void set_open(u32 node, bool on);
    // The nodes under it opened, down to its values (kMostOpened at most).
    void open_all(u32 node);
    void close_all();
    void show_more(u32 node, More where);
    void reveal(u32 node);  // everything it is under, opened
    // The nodes open as it was last filled with something under them that
    // is yet to be read (MsgTree::more).
    const std::vector<u32>& unread() const { return unread_; }

private:
    struct Shown {
        u32 from = 0, to = kShown;
    };
    Shown shown(u32 node) const;
    void row(Text& t, u32 node, u32 depth);
    std::string brief(u32 node) const;  // a closed map's or list's first values
    struct Row {
        u32 node;
        More more;
    };
    std::shared_ptr<MsgTree> tree_;
    std::string title_;
    std::unordered_set<u32> open_;
    std::unordered_map<u32, Shown> shown_;  // its children shown, where not the first
    std::vector<Row> rows_;
    std::vector<u32> unread_;
};

}  // namespace blit
