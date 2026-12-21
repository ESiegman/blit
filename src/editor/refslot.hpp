#pragma once
// The reference slot's list (appreference.cpp): what is pinned there to stay
// in view while one works elsewhere, in its order, and the one on show. A
// file is kept by its full path, a side panel tab shown as a tab of its own
// (a tool tab: the Git tab, the debugger's) by the tab's name. Pinned, cycled
// and unpinned here, and written as a session's lines and read back, with no
// window: App keeps the slot's split in step with it.
//
// A session's lines (appsession.cpp), one for each, in order, then the one
// on show:
//
//     ref     file    /home/me/src/main.c
//     ref     tool    Git
//     reffront        1
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct RefEntry {
    enum Kind : u8 { kFile, kTool };
    Kind kind = kFile;
    std::string name;  // the file's full path, or the side panel tab's name
    bool operator==(const RefEntry&) const = default;
};

struct RefSlot {
    static constexpr size_t kMax = 8;  // pinned at once: one more lets the first go
    std::vector<RefEntry> list;
    size_t front = 0;  // the one on show (list.size() when there is none)

    bool empty() const { return list.empty(); }
    // Where it is in the list; list.size() if it is not there.
    size_t find(const RefEntry& e) const;
    // Pinned, and on show: one pinned already comes to the front where it
    // is, a new one goes after the one on show. Past kMax, the first goes (a
    // new one is never the first). False: a name no entry can have (empty, or with a tab or a line end in it).
    bool pin(const RefEntry& e);
    // The one at `i` let go: the one after it comes on show (or, the last
    // gone, the one before). False if there was none there.
    bool unpin(size_t i);
    // The next (by 1) or the one before (by -1), round the ends.
    void cycle(int by);
    const RefEntry* shown() const { return front < list.size() ? &list[front] : nullptr; }

    // As a session's lines ("" with nothing pinned).
    std::string text() const;
    // One of a session's lines taken in (the others are not its: false).
    bool line(std::string_view l);
};

// A name that can be written as one of the lines.
bool ref_name_ok(std::string_view name);

}  // namespace blit
