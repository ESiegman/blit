// libFuzzer: a note's Markdown (notemd.hpp), as the notes' index reads any
// .md file in the notes folder. Every place it gives must be in the text,
// and in order: what is lit, run and rewritten later goes by them. Its
// cards (notecards.hpp) too: one given an id is the same card, by that id.
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "fsio.hpp"
#include "notecards.hpp"
#include "notemd.hpp"

// (Whether a notes folder is there, which notefolders.cpp asks: no note reaches it.)
namespace blit {
int fs_kind(const std::string&, std::string*) { return 0; }
}  // namespace blit

namespace {

void must(bool ok) {
    if (!ok) std::abort();
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (256u << 10)) return 0;  // (a long note's size: past it, only slower)
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    const blit::Note n = blit::note_read(text);
    uint32_t lines = 1;
    for (const char c : text) lines += c == '\n';
    must(n.front.lines <= lines);
    uint32_t last = 0;
    for (const blit::NoteLink& l : n.links) {
        must(l.from >= last && l.from < l.to && l.to <= size && l.line < lines);
        must(l.name_from <= l.name_to && l.name_from >= l.from && l.name_to <= l.to);
        must(text.substr(l.name_from, l.name_to - l.name_from) == l.target);
        last = l.from;
    }
    for (const blit::NoteTag& t : n.tags) must(t.from < t.to && t.to <= size && t.line < lines && text.substr(t.to - t.name.size(), t.name.size()) == t.name);
    for (const blit::NoteTask& t : n.tasks) {
        must(t.mark > 0 && t.mark + 1 < size && text[t.mark - 1] == '[' && text[t.mark + 1] == ']' && t.line < lines);
        uint32_t end = t.mark + 2;
        for (const blit::NoteTaskWord& w : t.words) {
            must(w.from >= end && w.from < w.to && w.to <= t.end);
            end = w.to;
        }
        must(t.end >= end && t.end <= size && text.substr(t.mark, t.end - t.mark).find('\n') == std::string_view::npos);
    }
    for (const blit::NoteMath& m : n.math) must(m.from < m.to && m.to <= size && m.line < lines);
    for (const blit::NoteHeading& h : n.headings) must(h.line < lines && h.level >= 1 && h.level <= 6);
    for (const blit::NoteCallout& c : n.callouts) must(c.line < c.end && c.end <= lines);
    for (const blit::NoteCell& c : n.cells) {
        must(c.line < c.end && c.end <= lines && c.from <= c.to && c.to <= size);
        (void)blit::note_cell_code(text, c);
    }
    const std::vector<blit::NoteCard> cards = blit::note_cards(text, n);
    for (size_t i = 0; i < cards.size(); ++i) {
        const blit::NoteCard& c = cards[i];
        must(c.line < lines && c.id_from <= c.id_to && c.id_to <= size && !c.question.empty() && !c.answer.empty());
        if (i >= 4) continue;  // (each is a whole text read again)
        std::string named(text);
        named.replace(c.id_from, c.id_to - c.id_from, blit::note_card_id_put(text, c, "k3f9ab"));
        const std::vector<blit::NoteCard> now = blit::note_cards(named);
        must(now.size() == cards.size() && now[i].id == "k3f9ab" && now[i].line == c.line);
    }
    for (const blit::NoteBlock& b : n.blocks) {
        must(b.line < b.end && b.end <= lines && b.from < b.to && b.to <= size && text[b.from] == '^' && text.substr(b.from + 1, b.to - b.from - 1) == b.id);
        blit::NoteBlock at;
        must(!n.blocks.empty() && (&b != &n.blocks.front() || blit::note_block_around(text, b.line, &at)));
        must(at.from <= size && at.to <= size);
    }
    return 0;
}
