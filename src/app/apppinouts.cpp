// Pinout cards (apppinouts.hpp): the cards are pinouts.cpp's (its data files)
// and the project's own (.blit/pinouts.json), those first, then the ones for
// the board's chip or the design's FPGA.
#include "apppinouts.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

#include "boardpinouts.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "pinouts.hpp"
#include "project.hpp"

namespace blit {

namespace {
constexpr const char* kFile = ".blit/pinouts.json";

// How well a card is for the chip: the longest of its names the chip's
// starts with (either way round: a part may be said without its package).
size_t fits(const PinoutCard& c, const std::string& chip) {
    size_t best = 0;
    for (const std::string& s : c.chips)
        if (chip.size() >= 4 && (chip.starts_with(s) || s.starts_with(chip))) best = std::max(best, s.size());
    return best;
}
}  // namespace

void PinoutFeature::pick() {
    std::vector<PinoutCard> own;
    const std::string root = workspace_.build_root();
    std::string text;
    if (!root.empty() && fs_read(root + "/" + kFile, &text)) {
        std::vector<std::string> errors;
        own = pinouts_read(text, &errors);
        if (!errors.empty()) status_.notify(std::string(kFile) + ": " + errors.front(), 1);
    }
    const BuildTask* const config = root.empty() ? nullptr : build_.board_config();
    std::string chip = config ? config->board.chip : std::string();
    if (chip.empty() && !root.empty()) chip = fpga_project_part(root);
    for (char& x : chip) x = x >= 'A' && x <= 'Z' ? static_cast<char>(x + 32) : x;
    std::vector<PinoutCard> rest = pinouts();
    std::ranges::move(fpga_pinouts(), std::back_inserter(rest));
    std::ranges::stable_sort(rest, std::greater{}, [&](const PinoutCard& c) { return fits(c, chip); });
    const auto cards = std::make_shared<std::vector<PinoutCard>>(std::move(own));
    cards->insert(cards->end(), rest.begin(), rest.end());
    const auto rows = std::make_shared<const std::vector<PinoutRow>>(pinout_rows(*cards));
    std::vector<std::string> items;
    for (const PinoutRow& r : *rows) items.push_back(r.text);
    status_.choose("A connector, a board, a pin or a signal", items, [this, cards, rows](int i) {
        if (i < 0 || static_cast<size_t>(i) >= rows->size()) return;
        const PinoutRow& r = (*rows)[static_cast<size_t>(i)];
        show((*cards)[r.card], r.part, r.pin);
    });
}

void PinoutFeature::show(const PinoutCard& c, size_t part, size_t pin) {
    size_t at = 0, col = 0;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    for (const PinoutLine& l : pinout_page(c, part, pin, &at, &col)) {
        for (const auto& [from, s] : l.styles) off.push_back(static_cast<u32>(text.size()) + from), style.push_back(s);
        if (l.styles.empty()) off.push_back(static_cast<u32>(text.size())), style.push_back(0);
        text += l.text + "\n";
    }
    Doc* const d = panels_.view_open(&tab_, "Pinout");
    if (!d) return;
    d->style_bits[1] = kInkAdded << kCellInkShift;       // ground
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;  // a supply
    panels_.view_fill(tab_, std::move(text), std::move(off), std::move(style), static_cast<i64>(at), col);
}

bool PinoutFeature::key(const SDL_KeyboardEvent& k) {
    if (!tab_ || !panels_.tab_in_front(tab_) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) || !panels_.view_keys()) return false;
    if (k.key == SDLK_O) return panels_.key_taken(), pick(), true;
    if (k.key == SDLK_Y) {
        panels_.key_taken();
        std::string row = panels_.tab_cursor_text(tab_);
        while (row.ends_with('\n') || row.ends_with(' ')) row.pop_back();
        row.erase(0, row.find_first_not_of(' '));
        if (row.empty()) return true;
        input_.clip_set(row);
        status_.notify("Copied: " + row);
        return true;
    }
    return false;
}

}  // namespace blit
