#include "noteblocks.hpp"

#include <algorithm>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostLines = 500'000;  // (blocks that include others twice over double at each step: so many lines, or parts)
constexpr size_t kDeepest = 200;        // blocks in each other

// "<<a name>>" and nothing else; what is in it.
std::string_view reference(std::string_view s) {
    if (s.size() < 5 || !s.starts_with("<<") || !s.ends_with(">>")) return {};
    s = s.substr(2, s.size() - 4);
    if (s.find("<<") != std::string_view::npos || s.find(">>") != std::string_view::npos || s.starts_with('<') || s.ends_with('>')) return {};
    return str_trim(s);
}

// Where the @ of such a line written to be code is (npos: it is no such line).
size_t escaped_at(std::string_view line) {
    const size_t at = line.find_first_not_of(" \t");
    if (at == std::string_view::npos || line[at] != '@') return std::string_view::npos;
    const std::string_view rest = str_trim(line.substr(at));
    return reference(rest.substr(std::min(rest.find_first_not_of('@'), rest.size()))).empty() ? std::string_view::npos : at;
}

}  // namespace

std::string_view note_code_reference(std::string_view line) { return reference(str_trim(line)); }

std::string note_code_plain(std::string_view line) {
    std::string out(line);
    if (const size_t at = escaped_at(line); at != std::string_view::npos) out.erase(at, 1);
    return out;
}

std::string note_code_escaped(std::string_view line) {
    std::string out(line);
    if (!note_code_reference(line).empty() || escaped_at(line) != std::string_view::npos) out.insert(line.find_first_not_of(" \t"), "@");
    return out;
}

std::string NoteCodeOut::text() const {
    std::string out;
    for (const std::string& l : lines) out += l, out += '\n';
    return out;
}

NoteCode::NoteCode(std::string_view text, const Note& note) {
    for (const NoteCell& c : note.cells) {
        if (c.output() || !c.closed) continue;
        NoteCodeBlock b;
        b.cell = c;
        b.says = fence_words(c.info);
        const std::string code = note_cell_code(text, c);
        const u32 n = c.end - c.line - 2;  // (without its fences)
        const std::vector<std::string_view> lines = str_split(code, '\n');
        for (u32 k = 0; k < n; ++k) {
            std::string_view l = k < lines.size() ? lines[k] : std::string_view();
            if (l.ends_with('\r')) l.remove_suffix(1);
            b.lines.emplace_back(l);
        }
        blocks_.push_back(std::move(b));
    }
    std::set<std::string, std::less<>> names;
    for (const NoteCodeBlock& b : blocks_)
        for (const std::string& l : b.lines)
            if (const std::string_view name = note_code_reference(l); !name.empty() && name != b.says.name) names.emplace(name);
    for (const NoteCodeBlock& b : blocks_) included_.push_back(names.contains(b.says.name));
}

std::vector<u32> NoteCode::named(std::string_view name) const {
    std::vector<u32> out;
    for (u32 k = 0; k < blocks_.size(); ++k)
        if (!name.empty() && blocks_[k].says.name == name) out.push_back(k);
    return out;
}

std::optional<u32> NoteCode::at_line(u32 line) const {
    const auto it = std::ranges::upper_bound(blocks_, line, {}, [](const NoteCodeBlock& b) { return b.cell.line; });
    if (it == blocks_.begin() || line >= std::prev(it)->cell.end) return std::nullopt;
    return static_cast<u32>(it - blocks_.begin()) - 1;
}

NoteCodeOut NoteCode::put_together(const std::vector<u32>& blocks) const {
    NoteCodeOut out;
    std::vector<u32> open;
    for (const u32 b : blocks) put(b, NoteCodeOut::kNone, 0, {}, open, out);
    if (out.lines.size() >= kMostLines || out.parts.size() >= kMostLines) out.wrong.push_back({blocks_[blocks.front()].cell.line, "what it includes is more than " + std::to_string(kMostLines) + " lines"});
    return out;
}

void NoteCode::put(u32 block, u32 parent, u32 at, const std::string& lead, std::vector<u32>& open, NoteCodeOut& out) const {
    const NoteCodeBlock& b = blocks_[block];
    const u32 part = static_cast<u32>(out.parts.size());
    out.parts.push_back({block, lead, parent, at});
    open.push_back(block);
    for (u32 k = 0; k < b.lines.size() && out.lines.size() < kMostLines && out.parts.size() < kMostLines; ++k) {
        const u32 line = b.cell.line + 1 + k;
        const std::string& l = b.lines[k];
        const std::string_view name = note_code_reference(l);
        if (name.empty()) {
            out.lines.push_back(l.empty() ? std::string() : lead + note_code_plain(l));
            out.from.push_back({line, part});
            continue;
        }
        const std::vector<u32> of = named(name);
        if (of.empty()) out.wrong.push_back({line, "there is no block named " + std::string(name)});
        if (std::ranges::any_of(of, [&](u32 o) { return std::ranges::find(open, o) != open.end(); })) {
            out.wrong.push_back({line, "the block " + std::string(name) + " includes itself"});
            continue;
        }
        if (open.size() >= kDeepest) {
            out.wrong.push_back({line, "more than " + std::to_string(kDeepest) + " blocks are in each other here"});
            continue;
        }
        const std::string inner = lead + l.substr(0, l.find_first_not_of(" \t"));
        for (const u32 o : of) put(o, part, line, inner, open, out);
    }
    open.pop_back();
}

}  // namespace blit
