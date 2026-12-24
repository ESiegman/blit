// libFuzzer: a note's lines drawn for where it is edited (notelive.hpp),
// and its lists and tables by the keys (notelists.hpp, tableedit.hpp).
// Every character drawn must stand for a column its line has, a line's rows
// go forward through it, and what a key changes must be in the text, in
// order, with the cursor in what comes of it.
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "notelists.hpp"
#include "notelive.hpp"
#include "tableedit.hpp"

namespace {

void must(bool ok) {
    if (!ok) std::abort();
}

void changes(std::string_view text, const std::vector<blit::TextChange>& all, blit::u64 cursor) {
    blit::u64 last = 0, size = text.size();
    for (const blit::TextChange& c : all) {
        must(c.at >= last && c.at <= c.to && c.to <= text.size());
        last = c.to;
        size += c.with.size() - (c.to - c.at);
    }
    must(cursor <= size);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 4 || size > (32u << 10)) return 0;
    const blit::u64 cursor = (data[0] | data[1] << 8) % (size - 3);
    const blit::u32 width = 8 + data[2] % 90;
    const std::string_view text(reinterpret_cast<const char*>(data) + 3, size - 3);
    blit::LiveNote note;
    note.set(std::string(text));
    std::vector<blit::LiveRow> rows;
    for (blit::u64 l = 0; l < note.lines(); ++l) {
        rows.clear();
        if (const blit::LiveBlock* const b = note.block(l)) must(b->first <= l && l < b->end && b->end <= note.lines());
        if (!note.show(l, {.width = width}, &rows)) continue;
        must(!rows.empty());
        const blit::u32 end = blit::live_columns(note.text_of(l), 4).back();
        blit::u32 start = 0;
        for (const blit::LiveRow& r : rows) {
            must(r.start == blit::LiveRow::kNoText || (r.start >= start && r.start <= end));
            if (r.start != blit::LiveRow::kNoText) start = r.start;
            for (const blit::LiveRun& run : r.runs) {
                must(run.cols.size() == run.text.size());
                for (const blit::u32 c : run.cols) must(c == ~0u || c <= end);
            }
        }
    }
    for (const blit::NoteListKey k : {blit::NoteListKey::kIn, blit::NoteListKey::kOut, blit::NoteListKey::kUp, blit::NoteListKey::kDown, blit::NoteListKey::kEnter})
        if (const blit::NoteListResult r = blit::note_list_key(text, cursor, k, data[2] & 0x80); r.found && r.why.empty()) changes(text, r.changes, r.cursor);
    for (const blit::TableGo go : {blit::TableGo::kNext, blit::TableGo::kBefore, blit::TableGo::kUnder})
        if (const blit::TableResult r = blit::markdown_table_go(text, cursor, go); r.found && r.why.empty()) changes(text, r.changes, r.cursor);
    return 0;
}
