// A capture's lines and one draw's (gfxpage.hpp).
#include "gfxpage.hpp"

#include <algorithm>
#include <cstdio>

#include "amount.hpp"
#include "sizemap.hpp"

namespace blit {

namespace {

constexpr char kIn = '\x1f';  // (between a path's names)

std::string key_of(const GfxNode& n, const std::string& in) {
    // (An event by its number: passes often have one name.)
    return in + kIn + (n.event != ~0u ? "#" + std::to_string(n.event) : n.name);
}

std::string count(u64 n, std::string_view one, std::string_view many) { return std::to_string(n) + " " + std::string(n == 1 ? one : many); }

}  // namespace

GfxNode gfx_tree(const GfxFrame& f, const std::string& name) {
    const GfxCapture& c = *f.of;
    GfxNode root;
    root.name = name;
    root.value = c.api + ", " + (c.made_by.empty() ? "a " + c.kind : "captured with RenderDoc " + c.made_by) + ", " + count(c.calls.size(), "call", "calls");
    if (!c.described()) {
        GfxNode& n = root.add("Only the calls' names can be read from this file", "RenderDoc's own export has their parameters: renderdoccmd convert -f " + name + " -c zip.xml -o capture.zip.xml");
        n.bad = true;
    } else if (f.unread) {
        GfxNode& n = root.add(count(f.unread, "call", "calls") + " could not be read", f.unread_why);
        n.bad = true;
    }
    if (!c.profile.empty()) root.add("AMD's profile of the frame (RGP)", size_text(c.profile.size()) + ", a opens it as a trace").heading = true;
    if (!c.thumbnail.empty()) {
        GfxNode& n = root.add("Picture of the frame");
        n.heading = true;
        n.add("").picture = kGfxThumbnail;
    }
    // The events, each in what it is in.
    std::string all = count(f.draws, "draw", "draws");
    const auto more = [&](u32 n, std::string_view one, std::string_view many) {
        if (n) all += ", " + count(n, one, many);
    };
    more(f.dispatches, "dispatch", "dispatches");
    more(f.clears, "clear", "clears");
    more(f.copies, "copy", "copies");
    if (f.passes) all += ", in " + count(f.passes, "pass", "passes");
    if (f.cut) all += " (the frame's first " + std::to_string(f.events.size()) + ")";
    GfxNode& frame = root.add("Frame", all);
    frame.heading = true;
    const bool big = f.events.size() > 4000;
    const auto put = [&](auto&& self, GfxNode& in, u32 from, u32 to) -> void {
        for (u32 i = from; i < to;) {
            const GfxEvent& e = f.events[i];
            const u32 end = std::clamp(e.end, i + 1, to);
            GfxNode& n = in.add(e.name, e.about);
            n.event = i;
            n.number = e.number;
            n.open = !big;
            if (end > i + 1) n.kids.reserve(4), self(self, n, i + 1, end);
            i = end;
        }
    };
    put(put, frame, 0, static_cast<u32>(f.events.size()));
    GfxNode& res = root.add("Resources", std::to_string(f.listed.size()));
    res.heading = true;
    for (const u64 id : f.listed) {
        const GfxResource& r = f.resources.at(id);
        if (res.kids.empty() || res.kids.back().name != r.kind) res.add(r.kind).open = false;
        GfxNode& n = res.kids.back().add(f.name_of(id), f.about(id));
        n.resource = id;
    }
    for (GfxNode& k : res.kids) k.value = std::to_string(k.kids.size());
    return root;
}

bool GfxPage::is_open(const GfxNode& n, const std::string& key) const {
    const auto it = set_.find(key);
    if (it != set_.end()) return it->second;
    return all_ < 0 ? n.open : all_ > 0 || n.heading;
}

GfxPage::Text GfxPage::fill(const std::function<u32(u64 picture, std::string* line)>& about) {
    Text t;
    rows_.clear();
    pictures_.clear();
    const auto put = [&](std::string_view s, u8 style) {
        if (s.empty()) return;
        t.off.push_back(static_cast<u32>(t.text.size()));
        t.style.push_back(style);
        t.text += s;
    };
    const auto end = [&](const GfxNode* n, u32 in, u64 picture, std::string key) {
        t.text += '\n';
        rows_.push_back({n, in, picture, std::move(key)});
    };
    // (A capture's text can have a line's end in it.)
    const auto flat = [](std::string s) {
        std::ranges::replace_if(s, [](char c) { return static_cast<unsigned char>(c) < 32; }, ' ');
        return s;
    };
    put(flat(root_.name), kName);
    if (!root_.value.empty()) put("  " + flat(root_.value), kQuiet);
    end(&root_, ~0u, 0, {});
    const auto walk = [&](auto&& self, const GfxNode& of, u32 in, u32 depth, const std::string& path) -> void {
        for (const GfxNode& n : of.kids) {
            const std::string pad(static_cast<size_t>(depth) * 2, ' ');
            if (n.picture) {
                std::string line;
                const u32 rows = about(n.picture, &line);
                put(pad + "  " + flat(line), kQuiet);
                end(&n, in, n.picture, path);
                if (!rows) continue;
                pictures_.push_back({n.picture, rows_.size(), rows, depth * 2 + 2});
                for (u32 i = 0; i < rows; ++i) end(&n, in, n.picture, path);
                continue;
            }
            const std::string key = key_of(n, path);
            const bool group = !n.kids.empty(), on = group && is_open(n, key);
            put(pad + (!group ? "  " : on ? "\xE2\x96\xBE " : "\xE2\x96\xB8 "), kQuiet);
            if (n.number) put(std::to_string(n.number) + "  ", kQuiet);
            const bool event = n.event != ~0u;
            put(flat(n.name), n.bad ? kBad : event && !group ? kPlain : kName);
            if (!n.value.empty()) put("  " + flat(n.value), event || n.heading ? kQuiet : kPlain);
            const auto row = static_cast<u32>(rows_.size());
            end(&n, in, 0, key);
            if (on) self(self, n, row, depth + 1, key);
        }
    };
    walk(walk, root_, 0, 0, "");
    return t;
}

bool GfxPage::open(u64 line) const { return line < rows_.size() && rows_[line].node && !rows_[line].picture && !rows_[line].node->kids.empty() && is_open(*rows_[line].node, rows_[line].key); }

const GfxNode* GfxPage::set_open(u64 line, bool on) {
    if (!line || line >= rows_.size()) return nullptr;
    if (!on && !open(line)) line = rows_[line].in;
    if (!line || line >= rows_.size() || rows_[line].picture || rows_[line].node->kids.empty()) return nullptr;
    set_[rows_[line].key] = on;
    return rows_[line].node;
}

void GfxPage::all(bool on) {
    set_.clear();
    all_ = on;
}

bool GfxPage::reveal(u32 event) {
    std::vector<std::string> keys;
    const auto find = [&](auto&& self, const GfxNode& of, const std::string& path) -> bool {
        for (const GfxNode& n : of.kids) {
            if (n.event == event) return true;
            if (n.kids.empty() || n.picture) continue;
            const std::string key = key_of(n, path);
            if (self(self, n, key)) return keys.push_back(key), true;
        }
        return false;
    };
    if (!find(find, root_, "")) return false;
    for (const std::string& k : keys) set_[k] = true;
    return true;
}

i64 GfxPage::line_of(const GfxNode* n) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].node == n) return static_cast<i64>(i);
    return -1;
}

i64 GfxPage::line_of_event(u32 event) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].node && rows_[i].node->event == event) return static_cast<i64>(i);
    return -1;
}

std::string GfxPage::path_at(u64 line) const { return line < rows_.size() ? rows_[line].key : ""; }

i64 GfxPage::line_of_path(const std::string& path) const {
    if (path.empty()) return 0;
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].key == path) return static_cast<i64>(i);
    return -1;
}

}  // namespace blit
