// A bus's timing (appbustiming.hpp): the peripherals are bustiming.cpp's and
// the project's own (.blit/bus-timing.json), those of the board's chip first;
// the clock is the one the project's CubeMX file says, where there is one.
#include "appbustiming.hpp"

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "build.hpp"
#include "bustiming.hpp"
#include "fsio.hpp"

namespace blit {

namespace {
constexpr const char* kFile = ".blit/bus-timing.json";

const char* usual_rate(TimedBus b) {
    switch (b) {
        case TimedBus::kUart: return "115200";
        case TimedBus::kSpi: return "10M";
        case TimedBus::kI2c: return "400k";
        case TimedBus::kCan: return "500k";
    }
    return "";
}
}  // namespace

struct BusTimingFeature::Ui {
    std::shared_ptr<const TimingUnit> unit;  // (the answer's ways point into it)
    TimingAsk ask;
    TimingAnswer answer;
    size_t chosen = 0, chosen_data = 0;
    std::vector<TimingLine> lines;
    u64 tab = 0;
};

double BusTimingFeature::clock_of(const TimingUnit& unit) const {
    const std::string root = workspace_.build_root();
    if (unit.ioc.empty() || root.empty()) return 0;
    const std::vector<std::string> found = files_under(root, {".ioc"}, 2, 2);
    std::string text;
    if (found.size() != 1 || !fs_read(found.front(), &text)) return 0;
    text.insert(0, "\n");
    for (const std::string& key : unit.ioc)
        if (const size_t at = text.find("\n" + key + "="); at != std::string::npos) return std::strtod(text.c_str() + at + key.size() + 2, nullptr);
    return 0;
}

void BusTimingFeature::pick() {
    std::vector<std::shared_ptr<const TimingUnit>> units;
    const std::string root = workspace_.build_root();
    std::string own;
    if (!root.empty() && fs_read(root + "/" + kFile, &own)) {
        std::vector<std::string> errors;
        for (TimingUnit& u : timing_units_read(own, &errors)) units.push_back(std::make_shared<const TimingUnit>(std::move(u)));
        if (!errors.empty()) status_.notify(std::string(kFile) + ": " + errors.front(), 1);
    }
    for (const TimingUnit& u : timing_units()) units.push_back(std::make_shared<const TimingUnit>(u));
    const BuildTask* const c = root.empty() ? nullptr : build_.board_config();
    std::string chip = c ? c->board.chip : std::string();
    for (char& x : chip) x = x >= 'A' && x <= 'Z' ? static_cast<char>(x + 32) : x;
    const auto mine = [&](const std::shared_ptr<const TimingUnit>& u) { return !chip.empty() && std::ranges::any_of(u->chips, [&](const std::string& s) { return chip.starts_with(s); }); };
    std::ranges::stable_partition(units, mine);
    std::vector<std::string> items;
    for (const auto& u : units) items.push_back(std::string(bus_name(u->bus)) + "  \xC2\xB7 " + u->name + (mine(u) ? "  \xC2\xB7 " + c->name + "'s board" : ""));
    status_.choose("The bus and what drives it", items, [this, units](int i) {
        if (i >= 0 && static_cast<size_t>(i) < units.size()) ask(units[static_cast<size_t>(i)]);
    });
}

void BusTimingFeature::ask(const std::shared_ptr<const TimingUnit>& unit) {
    std::string typed = typed_[unit->name];
    if (typed.empty()) {
        const double hz = clock_of(*unit);
        std::string clock = timing_hz(hz ? hz : unit->hz ? unit->hz : 16e6);
        std::erase(clock, ' ');
        typed = clock + " " + usual_rate(unit->bus);
    }
    const char* const more = unit->bus == TimedBus::kCan ? ", then CAN FD's data rate, sample=80, or pre= seg1= seg2= to check" : unit->bus == TimedBus::kI2c ? ", rise= and fall= in ns, or the counts to check" : ", or n= to check";
    status_.ask(std::string(bus_name(unit->bus)) + ": clock and rate" + more, typed, [this, unit](const std::string& text) {
        if (text.empty()) return;
        TimingAsk a;
        std::string why;
        if (!timing_ask_read(text, &a, &why)) return status_.notify(why, 1);
        typed_[unit->name] = text;
        if (!ui_) ui_ = std::make_shared<Ui>();
        ui_->unit = unit, ui_->ask = a;
        ui_->answer = timing_solve(*unit, a);
        ui_->chosen = ui_->chosen_data = 0;
        fill(true);
    });
}

void BusTimingFeature::fill(bool front) {
    Ui& u = *ui_;
    u.lines = timing_page(*u.unit, u.ask, u.answer, u.chosen, u.chosen_data);
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    for (size_t i = 0; i < u.lines.size(); ++i) {
        const TimingLine& l = u.lines[i];
        off.push_back(static_cast<u32>(text.size())), style.push_back(l.style);
        text += l.text + "\n";
        if (!first && l.way >= 0) first = static_cast<i64>(i);
    }
    if (front) panels_.view_open(&u.tab, "Bus timing");
    panels_.view_fill(u.tab, std::move(text), std::move(off), std::move(style), front ? first : -1, 0);
}

bool BusTimingFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->tab || !panels_.tab_in_front(ui_->tab) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) || !panels_.view_keys()) return false;
    switch (k.key) {
        case SDLK_RETURN: {
            panels_.key_taken();
            const i64 at = panels_.tab_cursor_line(ui_->tab);
            if (at < 0 || static_cast<size_t>(at) >= ui_->lines.size() || ui_->lines[static_cast<size_t>(at)].way < 0) return true;
            const TimingLine& l = ui_->lines[static_cast<size_t>(at)];
            (l.data ? ui_->chosen_data : ui_->chosen) = static_cast<size_t>(l.way);
            fill(false);
            return true;
        }
        case SDLK_R: return panels_.key_taken(), ask(ui_->unit), true;
        case SDLK_O: return panels_.key_taken(), pick(), true;
        default: return false;
    }
}

}  // namespace blit
