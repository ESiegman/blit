// Labgrid's boards ("places"), through labgrid-client: farm.hpp's row for it.
// A place is acquired and released; one that somebody else has is waited for
// with a reservation, which lives only while it is asked about.
#include <algorithm>

#include "farm.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kPart = "== blit ";  // (between the answers of the script's commands)

std::string client(const FarmSettings& s) { return "labgrid-client" + (s.coordinator.empty() ? std::string() : " -x " + sh_word(s.coordinator)); }

std::string list(const FarmSettings& s) {
    const std::string c = client(s);
    // (Who labgrid takes this user for: host/user, as its client says it.)
    return "echo \"" + std::string(kPart) + "me\"; echo \"${LG_HOSTNAME:-$(hostname)}/${LG_USERNAME:-$(id -un)}\"; echo \"" + std::string(kPart) + "places\"; " + c + " -v places 2>&1 || exit 1; echo \"" + std::string(kPart) +
           "reservations\"; " + c + " reservations 2>&1";
}

// The last of what a client says, without its level and its traceback.
std::string words(std::string_view out) {
    std::string last;
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string_view l = str_trim(out.substr(at, nl - at));
        if (!l.empty() && !l.starts_with(kPart)) last = l;
        at = nl + 1;
    }
    return last;
}

struct Reservation {
    std::string id, owner, state, place, name;  // (place: allocated to it; name: asked for by its name)
};

bool read(std::string_view out, std::vector<FarmBoard>* boards, std::string* why) {
    enum { kNone, kMe, kPlaces, kReservations } part = kNone;
    std::string me, list_of;
    std::vector<Reservation> reserved;
    std::vector<std::string> kept;  // (each place's reservation)
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string_view line = out.substr(at, nl - at), l = str_trim(line);
        at = nl + 1;
        if (line.starts_with(kPart)) {
            const std::string_view w = line.substr(kPart.size());
            part = w == "me" ? kMe : w == "places" ? kPlaces : kReservations;
            continue;
        }
        if (l.empty()) continue;
        if (part == kMe) {
            me = l;
            continue;
        }
        const size_t indent = line.find_first_not_of(' ');
        const size_t colon = l.find(':');
        const std::string_view key = l.substr(0, colon), value = colon == std::string_view::npos ? std::string_view() : str_trim(l.substr(colon + 1));
        if (indent == 0) {
            const size_t a = line.find('\''), b = line.rfind("':");
            if (a == std::string_view::npos || b == std::string_view::npos || b <= a) continue;  // (a warning, an error: said below)
            const std::string name(line.substr(a + 1, b - a - 1));
            if (part == kPlaces && line.starts_with("Place ")) {
                FarmBoard p;
                p.name = name;
                boards->push_back(std::move(p));
                kept.emplace_back();
            }
            if (part == kReservations && line.starts_with("Reservation ")) reserved.push_back({name, {}, {}, {}, {}});
            list_of.clear();
            continue;
        }
        if (part == kPlaces && !boards->empty()) {
            FarmBoard& p = boards->back();
            if (indent > 2) {  // (a list's: "labhost/bench1/NetworkPowerPort/NetworkPowerPort")
                if (list_of == "acquired resources")
                    if (std::string one(l.substr(l.rfind('/') + 1)); std::ranges::find(p.parts, one) == p.parts.end()) p.parts.push_back(std::move(one));
                continue;
            }
            list_of = key;
            if (key == "aliases") {
                for (size_t i = 0; i < value.size();) {
                    const size_t e = std::min(value.find(',', i), value.size());
                    if (const std::string_view one = str_trim(value.substr(i, e - i)); !one.empty()) p.aliases.emplace_back(one);
                    i = e + 1;
                }
            } else if (key == "comment") {
                p.comment = value;
            } else if (key == "tags") {
                p.tags = value;
            } else if (key == "acquired" && value != "None") {
                p.hold = value == me ? FarmBoard::kMine : FarmBoard::kOther, p.who = value;
            } else if (key == "reservation") {
                kept.back() = value;
            }
        } else if (part == kReservations && !reserved.empty()) {
            Reservation& r = reserved.back();
            if (indent > 2) {
                if (list_of == "allocations") r.place = value;
                if (list_of == "filters")
                    for (size_t i = 0; i < value.size();) {
                        const size_t e = std::min(value.find(' ', i), value.size());
                        if (value.substr(i, e - i).starts_with("name=")) r.name = value.substr(i + 5, e - i - 5);
                        i = e + 1;
                    }
                continue;
            }
            list_of = key;
            if (key == "owner") r.owner = value;
            if (key == "state") r.state = value;
        }
    }
    for (size_t i = 0; i < boards->size(); ++i) {
        FarmBoard& p = (*boards)[i];
        for (const Reservation& r : reserved) {
            const bool mine = r.owner == me;
            if (r.id == kept[i] || (r.state == "allocated" && r.place == p.name)) {
                p.lease = r.id;
                if (p.hold == FarmBoard::kFree && !mine) p.hold = FarmBoard::kKept, p.who = r.owner;
            }
            if (mine && r.state == "waiting" && (r.name == p.name || std::ranges::find(p.aliases, r.name) != p.aliases.end())) p.queued = r.id;
        }
    }
    // (No place at all is an answer; no answer about the places is none.)
    if (part != kReservations) {
        boards->clear();
        *why = words(out.substr(std::min(out.size(), out.find(std::string(kPart) + "places"))));
        if (why->empty()) *why = "labgrid-client said nothing";
        return false;
    }
    return true;
}

std::string command(const FarmBoard& b, FarmDo what, const FarmSettings& s, const std::string&, const std::string& file) {
    const std::string c = client(s), at = c + " -p " + sh_word(b.name);
    switch (what) {
        case FarmDo::kReserve: return at + " acquire";
        // (In line only while its reservation is asked about, which `wait` does.)
        case FarmDo::kWait: return "eval \"$(" + c + " reserve --shell " + sh_word("name=" + b.name) + ")\" && export LG_TOKEN && " + c + " wait \"$LG_TOKEN\" && " + at + " acquire";
        case FarmDo::kUnwait: return c + " cancel-reservation " + sh_word(b.queued);
        // (Its reservation too, or the place stays kept for a minute more.)
        case FarmDo::kRelease: return at + " release" + (b.lease.empty() ? "" : " && " + c + " cancel-reservation " + sh_word(b.lease));
        case FarmDo::kConsole: return at + " console";
        case FarmDo::kShell: return at + " ssh";
        case FarmDo::kPowerOn: return at + " power on";
        case FarmDo::kPowerOff: return at + " power off";
        case FarmDo::kPowerCycle: return at + " power cycle";
        case FarmDo::kWrite: return at + " bootstrap " + sh_word(file);
    }
    return {};
}

}  // namespace

const FarmKind kFarmLabgrid{"labgrid", "Labgrid", "labgrid-client", "pip install labgrid", list, read, command, nullptr, nullptr};

}  // namespace blit
