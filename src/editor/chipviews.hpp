#pragma once
// A chip's interrupts, memory protection and DMA rings (chipdesc.hpp) as a
// tab's text: the interrupts as a matrix of which interrupts which, the
// address space as a map of who may do what in each stretch of it, a ring
// as its descriptors and whose each one is. Knows no window and no
// debugger: data in, text out.
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chipdesc.hpp"

namespace blit {

// Styles: 0 plain, 3 the accent, 4 quiet, 5 a fault's.
struct ChipText {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<std::pair<i64, i64>> rows;  // what each line is: an interrupt's target and number, a ring and its entry; {-1, 0} for none
    void put(std::string_view s, u8 st = 0);
    void end(std::pair<i64, i64> row = {-1, 0});  // the line
    size_t cells() const;                         // so far in the line
    void to(size_t cell);                         // spaces up to there
private:
    size_t line_ = 0;
};

// `from`: where the values are from ("read at this stop"); `open`: the
// interrupts whose lists are shown under them.
void chip_irqs_text(ChipText* out, const ChipIrqs& irqs, const std::string& from, const std::set<std::pair<i64, i64>>& open, bool all);
void chip_protection_text(ChipText* out, const ChipProtection& p, const ChipFacts& facts, const std::string& from);
// `ring`: its number in the tab; `name`: what it was asked for by, "" for one the chip's registers told.
void chip_ring_text(ChipText* out, const ChipRing& r, i64 ring, const std::string& name, const std::string& from);

void chip_from_said(ChipText* out, std::string_view from, std::pair<i64, i64> row = {-1, 0});  // (which may take more than a line)
std::string chip_size_words(u64 bytes);  // "256 KB", "11.75 KB"

}  // namespace blit
