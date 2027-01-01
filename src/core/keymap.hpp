#pragma once
// Key mappings: a run of keys that stands for other keys, or for a function
// of a script's (applua.cpp). This is the table of them and the question
// asked of every key typed, "does a mapping start with this?"; it knows
// nothing of windows, of Vim or of Lua.
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct MapKey {
    // (The kinds up to kDelete are VimKey's, in its order.)
    enum : u8 { kChar, kEsc, kEnter, kBackspace, kTab, kLeft, kRight, kUp, kDown, kHome, kEnd, kPageUp, kPageDown, kDelete, kFn };
    enum : u8 { kCtrl = 1, kAlt = 2, kCmd = 4, kShift = 8 };
    u8 kind = kChar;
    u8 mods = 0;
    // kChar: the character. With Ctrl, Alt or Cmd it is the key's own
    // letter, in lower case, and Shift is one of the mods; without them
    // Shift is in the character ("A", "!"). kFn: which one (1 for F1).
    u32 ch = 0;
    bool operator==(const MapKey&) const = default;
};

// Keys in Vim's notation: "gx", "<leader>ff", "<C-s>", "<D-k>" (Cmd),
// "<M-j>" or "<A-j>" (Alt), "<S-Tab>", "<C-S-p>", "<F5>", "<Space>",
// "<lt>" for a "<". False, with what was wrong in *err, for a name between
// < and > that is not a key's.
bool parse_keys(std::string_view notation, std::string_view leader, std::vector<MapKey>* out, std::string* err = nullptr);
// And back again, for showing them.
std::string key_notation(std::span<const MapKey> keys);

class Keymaps {
public:
    enum Mode : u8 { kNormal = 1, kInsert = 2, kVisual = 4, kPending = 8, kCommand = 16, kAllModes = 31 };
    struct Map {
        std::vector<MapKey> lhs;
        u8 modes = 0;
        int fn = -1;        // a script's function, by the number the script engine knows it by; -1: keys
        std::string keys;   // what is typed in its place, in the notation above
        bool remap = false; // and whether those keys may be mappings themselves
        std::string desc;
        std::string owner;  // the plugin or the setup that made it ("": the user's own)
        std::string where;  // the file and line that made it ("init.lua:12"; "": not known)
        u64 buf = 0;        // only in that buffer (0: in all of them)
        // Only where this has the keyboard ("": the text, as always): a
        // terminal's tab ("terminal"), a side panel tab ("files", "git",
        // "problems", ... or a plugin's panel by its id), a tab of another
        // kind ("wave", "image", "pdf", "table"). Its modes do not matter
        // there: Vim's modes are the text's.
        std::string context;
    };
    // A mapping that took another's keys from it (the same keys, in some of
    // the same modes, made by someone else, or by the user's own files at two
    // places): kept for the conflict report.
    struct Replaced {
        std::vector<MapKey> lhs;
        u8 modes = 0;
        std::string context;
        std::string was, now;  // owners ("": the user's own)
        std::string was_desc;
        std::string was_where, now_where;
    };
    // Who sets or takes out a mapping, where some own more than others (a
    // project's setup over init.lua, scriptsetup.hpp): what ranks above 0
    // covers those below it, which are there again once its owner is
    // cleared (clear_owned).
    struct Who {
        std::string owner;
        int rank = 0;
        bool typed = false;  // the user's own, just now: over whatever there is
        std::string via;     // a plugin's function did it, asked by `owner`: its own are its to change
        std::function<int(std::string_view owner)> rank_of;
    };
    // A mapping covered by another owner's (in the modes it has here).
    struct Under {
        Map map;
        std::string by;
        size_t at = 0;  // (where it was in the list)
    };
    enum Match : u8 {
        kNone,    // no mapping starts with the keys typed
        kPrefix,  // some do, and need more keys
        kExact,   // they are a mapping
        kBoth,    // they are a mapping, and the start of longer ones
    };

    // "n", "i", "v" or "x", "o", "c"; "" for n, v and o together; several
    // letters for several modes ("nv"). 0 if a letter is not a mode's.
    static u8 modes_of(std::string_view letters);

    // Puts a mapping in, in place of whatever the same keys were in those
    // modes. Returns the functions of mappings that went (for the script
    // engine to let go of).
    std::vector<int> set(Map m, const Who* who = nullptr);
    std::vector<int> remove(u8 modes, std::span<const MapKey> lhs, u64 buf = 0, std::string_view context = {}, const Who* who = nullptr);  // (buf: that buffer's own)
    std::vector<int> clear();
    // A plugin's or a setup's alone; what it covered is there again.
    std::vector<int> clear_owned(std::string_view owner, const std::function<int(std::string_view)>& rank_of = {});
    std::vector<int> clear_buf(u64 buf);                   // a buffer's own (it has gone)
    bool empty() const { return maps_.empty(); }
    const std::vector<Map>& all() const { return maps_; }
    const std::vector<Under>& covered() const { return under_; }

    // In buffer `buf`: its own mappings and everyone's (its own first).
    // With a context, only the mappings of that context (their modes not
    // looked at); without one, only those of none.
    Match match(u8 mode, std::span<const MapKey> typed, const Map** exact = nullptr, u64 buf = 0, std::string_view context = {}) const;
    // Whether any mapping is for a context (then a key there is looked at).
    bool any_context() const { return contexts_ > 0; }
    const std::vector<Replaced>& replaced() const { return replaced_; }
    // Whether any mapping of the mode starts with this key: one or two
    // loads for a key that is plain text.
    bool starts(u8 mode, const MapKey& k) const {
        const int m = mode_index(mode);
        if (k.kind == MapKey::kChar && k.mods == 0 && k.ch < 128) return (first_[m][k.ch >> 6] >> (k.ch & 63)) & 1;
        return other_[m];
    }

private:
    static int mode_index(u8 mode) { return mode & kNormal ? 0 : mode & kInsert ? 1 : mode & kVisual ? 2 : mode & kPending ? 3 : 4; }
    void index();
    // The modes `mine` has in `modes` taken out (or covered, for a `who`
    // that covers); those left alone, being a higher owner's (*over says whose).
    u8 take_out(u8 modes, std::span<const MapKey> lhs, u64 buf, std::string_view context, const Who* who, bool removing, std::vector<int>* fns, std::string* over);
    std::vector<int> unused(std::vector<int> fns) const;  // those no mapping has any more

    std::vector<Map> maps_;
    std::vector<Under> under_;
    std::vector<Replaced> replaced_;  // (the last 100)
    size_t contexts_ = 0;    // mappings with a context
    u64 first_[5][2] = {};   // per mode: the plain characters mappings start with
    bool other_[5] = {};     // per mode: some mapping starts with another kind of key
};

}  // namespace blit
