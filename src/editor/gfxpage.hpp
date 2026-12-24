#pragma once
// Lines in each other shown as a tab's text, opened and shut (gfxpage.cpp):
// a graphics capture's draws and resources, and the state at one of them
// (gfxframe.hpp). What was opened or shut stays so by its name, so that one
// draw's state after another's looks the same. A picture takes blank lines,
// which appgraphics.cpp paints it over.
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "gfxframe.hpp"

namespace blit {

inline constexpr u64 kGfxThumbnail = ~u64{0};  // (GfxNode::picture: the picture of the frame that a capture keeps)

// The capture's own: what it is of, its picture, its draws, its resources.
GfxNode gfx_tree(const GfxFrame& f, const std::string& name);

class GfxPage {
public:
    enum Style : u8 { kPlain = 0, kName = 3, kQuiet = 4, kBad = 5 };
    struct Text {
        std::string text;
        std::vector<u32> off;
        std::vector<u8> style;
    };
    struct Picture {
        u64 of = 0;
        u64 line = 0;  // its first blank one
        u32 rows = 0;
        u32 indent = 0;
    };

    void set(GfxNode root) { root_ = std::move(root), rows_.clear(); }
    const GfxNode& root() const { return root_; }
    // `about` says of a picture how many lines it takes (0: none, there is
    // none) and what is written above them.
    Text fill(const std::function<u32(u64 picture, std::string* line)>& about);

    u64 lines() const { return rows_.size(); }
    const GfxNode* at(u64 line) const { return line < rows_.size() ? rows_[line].node : nullptr; }
    u64 picture_at(u64 line) const { return line < rows_.size() ? rows_[line].picture : 0; }
    const std::vector<Picture>& pictures() const { return pictures_; }
    bool open(u64 line) const;
    // The line's node opened or shut (with nothing in it, or shut already: the
    // one it is in is shut). The line it is on after the next fill is line_of's.
    const GfxNode* set_open(u64 line, bool on);
    void all(bool on);
    // Everything an event is in opened; whether it is here.
    bool reveal(u32 event);
    i64 line_of(const GfxNode* n) const;  // (-1: on none)
    i64 line_of_event(u32 event) const;
    // As a path, "Shaders > Pipeline > layout": to find the same line in another page.
    std::string path_at(u64 line) const;
    i64 line_of_path(const std::string& path) const;

private:
    struct Row {
        const GfxNode* node = nullptr;
        u32 in = ~0u;  // the row it is in
        u64 picture = 0;
        std::string key;
    };
    bool is_open(const GfxNode& n, const std::string& key) const;
    GfxNode root_;
    std::unordered_map<std::string, bool> set_;  // (by its path: opened or shut by hand)
    int all_ = -1;                               // (0: all shut, 1: all open, but for those in set_)
    std::vector<Row> rows_;
    std::vector<Picture> pictures_;
};

}  // namespace blit
