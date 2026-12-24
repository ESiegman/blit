#include "farm.hpp"

#include <algorithm>
#include <ctime>
#include <initializer_list>

namespace blit {

namespace {

size_t columns(std::string_view s) { return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<u8>(c) & 0xC0) != 0x80; })); }
std::string padded(std::string s, size_t n) {
    if (const size_t w = columns(s); w < n) s.append(n - w, ' ');
    return s;
}

}  // namespace

std::span<const FarmKind> farm_kinds() {
    static const FarmKind all[] = {kFarmLabgrid, kFarmJumpstarter};
    return all;
}

const char* farm_do_title(FarmDo what) {
    switch (what) {
        case FarmDo::kReserve: return "Reserve it";
        case FarmDo::kWait: return "Wait in line for it";
        case FarmDo::kUnwait: return "Leave the line for it";
        case FarmDo::kRelease: return "Release it";
        case FarmDo::kConsole: return "Open its console";
        case FarmDo::kShell: return "Open a shell on it";
        case FarmDo::kPowerOn: return "Switch its power on";
        case FarmDo::kPowerOff: return "Switch its power off";
        case FarmDo::kPowerCycle: return "Switch its power off and on";
        case FarmDo::kWrite: return "Write firmware to it\xE2\x80\xA6";
    }
    return "";
}

bool farm_do_terminal(FarmDo what) { return what == FarmDo::kWait || what == FarmDo::kConsole || what == FarmDo::kShell || what == FarmDo::kWrite; }
bool farm_do_writes(FarmDo what) { return what == FarmDo::kPowerOn || what == FarmDo::kPowerOff || what == FarmDo::kPowerCycle || what == FarmDo::kWrite; }

std::vector<FarmDo> farm_does(const FarmKind& kind, const FarmBoard& b, const FarmSettings& s) {
    std::vector<FarmDo> out;
    for (const FarmDo d : kFarmDoes) {
        const bool fits = d == FarmDo::kReserve  ? b.hold == FarmBoard::kFree
                          : d == FarmDo::kWait   ? (b.hold == FarmBoard::kOther || b.hold == FarmBoard::kKept) && b.queued.empty()
                          : d == FarmDo::kUnwait ? !b.queued.empty() && b.hold != FarmBoard::kMine
                                                 : b.hold == FarmBoard::kMine;
        if (fits && !kind.command(b, d, s, "part", "file").empty()) out.push_back(d);
    }
    return out;
}

std::string farm_until(i64 until, i64 now) {
    if (!until) return {};
    if (until <= now) return "ended";
    std::tm at{}, today{};
    const std::time_t u = until, n = now;
    localtime_r(&u, &at), localtime_r(&n, &today);
    char b[40];
    std::strftime(b, sizeof b, at.tm_yday == today.tm_yday && at.tm_year == today.tm_year ? "until %H:%M" : "until %b %e, %H:%M", &at);
    return b;
}

FarmPage farm_page(const std::vector<FarmSeen>& farms, i64 now) {
    FarmPage p;
    const auto line = [&p](FarmPage::Row row, std::initializer_list<std::pair<std::string_view, u8>> runs) {
        for (const auto& [t, st] : runs) {
            if (t.empty()) continue;
            p.off.push_back(static_cast<u32>(p.text.size()));
            p.style.push_back(st);
            p.text += t;
        }
        p.text += '\n';
        p.rows.push_back(row);
    };
    line({}, {{"Enter: what a board can do   s: reserve or release   c: its console   p: its power off and on   r: look again", 4}});
    for (size_t f = 0; f < farms.size(); ++f) {
        const FarmSeen& farm = farms[f];
        if (!farm.there) continue;
        line({}, {});
        line({}, {{farm.kind->title, 3}, {farm.looking && !farm.heard ? "  looking\xE2\x80\xA6" : "", 4}});
        if (!farm.why.empty()) line({}, {{"  " + farm.why, 5}});
        else if (farm.heard && farm.boards.empty()) line({}, {{"  It has no boards", 4}});
        std::vector<std::string> names, holds, tags;
        size_t nw = 0, hw = 0;
        for (const FarmBoard& b : farm.boards) {
            std::string n = b.name;
            for (const std::string& a : b.aliases) n += " (" + a + ")";
            const std::string until = farm_until(b.until, now);
            std::string h = b.hold == FarmBoard::kMine ? "yours" : b.hold == FarmBoard::kOther ? b.who + " has it" : b.hold == FarmBoard::kKept ? "kept for " + b.who : b.online ? "free" : "not connected";
            if (b.hold != FarmBoard::kFree && !until.empty()) h += ", " + until;
            if (b.hold != FarmBoard::kFree && !b.online) h += ", not connected";
            if (!b.queued.empty() && b.hold != FarmBoard::kMine) h += ", you are in line";
            std::string t = b.tags;
            if (!b.comment.empty()) t += (t.empty() ? "" : "  ") + b.comment;
            if (const size_t w = columns(n); w <= 40) nw = std::max(nw, w);
            if (const size_t w = columns(h); w <= 48) hw = std::max(hw, w);
            names.push_back(std::move(n)), holds.push_back(std::move(h)), tags.push_back(std::move(t));
        }
        for (size_t i = 0; i < farm.boards.size(); ++i) {
            const FarmBoard& b = farm.boards[i];
            line({static_cast<int>(f), static_cast<int>(i)}, {{"  " + padded(names[i], nw) + "  ", static_cast<u8>(b.online ? 0 : 4)},
                                                              {tags[i].empty() ? holds[i] : padded(holds[i], hw) + "  ", static_cast<u8>(b.hold == FarmBoard::kMine ? 3 : b.hold == FarmBoard::kFree ? 4 : 0)},
                                                              {tags[i], 4}});
        }
    }
    bool said = false;
    for (const FarmSeen& farm : farms) {
        if (farm.there) continue;
        if (!said) line({}, {});
        said = true;
        line({}, {{std::string(farm.kind->title) + ": " + farm.kind->program + " is not installed (" + farm.kind->install + ")", 4}});
    }
    return p;
}

}  // namespace blit
