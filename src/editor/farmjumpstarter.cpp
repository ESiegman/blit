// Jumpstarter's boards ("exporters"), through jmp: farm.hpp's row for it. A
// board is leased for a length of time, and what is done to it is done in a
// shell with the lease, where `j` has the board's drivers by their names
// ("power", "serial", as its configurations have them).
#include <algorithm>
#include <cstdio>
#include <ctime>

#include "farm.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string list(const FarmSettings&) { return "jmp get exporters --with leases,online -o json && jmp get leases -o json"; }

// "2026-12-23T14:00:00-05:00", in seconds since 1970 (0: none).
i64 time_of(std::string_view s) {
    std::tm t{};
    int sign = 0, hours = 0, minutes = 0;
    const std::string text(s);
    if (std::sscanf(text.c_str(), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return 0;
    t.tm_year -= 1900, --t.tm_mon;
    if (const size_t z = text.find_first_of("+-", 19); z != std::string::npos) sign = text[z] == '-' ? -1 : 1, std::sscanf(text.c_str() + z + 1, "%d:%d", &hours, &minutes);
    return static_cast<i64>(::timegm(&t)) - sign * (hours * 3600 + minutes * 60);
}

i64 end_of(const json::Value& lease) {
    if (const i64 e = time_of(lease["effective_end_time"].str())) return e;
    const i64 from = time_of(lease["effective_begin_time"].str());
    return from ? from + static_cast<i64>(lease["duration"].number()) : 0;
}

bool ended(const json::Value& lease) { return !lease["effective_end_time"].str().empty(); }

// The two JSON texts, one after the other, and what was said before them.
std::vector<std::string_view> texts(std::string_view out) {
    std::vector<std::string_view> all;
    for (size_t at = out.starts_with('{') ? 0 : out.find("\n{"); at != std::string_view::npos && all.size() < 2;) {
        const size_t b = out.find('{', at);
        size_t e = out.find("\n}", b);
        e = e == std::string_view::npos ? out.size() : e + 2;
        all.push_back(out.substr(b, e - b));
        at = out.find("\n{", e);
    }
    return all;
}

bool read(std::string_view out, std::vector<FarmBoard>* boards, std::string* why) {
    const std::vector<std::string_view> said = texts(out);
    json::Doc farm, own;
    if (said.empty() || !farm.parse(std::string(said[0])) || !farm.root()["exporters"].is_array()) {
        for (size_t at = 0; at < out.size();) {
            const size_t nl = std::min(out.find('\n', at), out.size());
            if (const std::string_view l = str_trim(out.substr(at, nl - at)); !l.empty()) *why = l;
            at = nl + 1;
        }
        if (why->empty()) *why = "jmp said nothing";
        return false;
    }
    const bool leases = said.size() > 1 && own.parse(std::string(said[1]));
    for (const json::Value x : farm.root()["exporters"]) {
        FarmBoard b;
        b.name = x["name"].str(), b.online = x["online"].boolean();
        for (const json::Value l : x["labels"]) b.tags += (b.tags.empty() ? "" : ", ") + std::string(l.key()) + "=" + std::string(l.str());
        if (const json::Value l = x["lease"]; l.is_object() && !ended(l)) b.hold = FarmBoard::kOther, b.who = l["client"].str(), b.lease = l["name"].str(), b.until = end_of(l);
        if (leases)
            for (const json::Value l : own.root()["leases"]) {
                if (ended(l)) continue;
                if (l["name"].str() == b.lease && !b.lease.empty()) b.hold = FarmBoard::kMine;
                else if (l["exporter"].str().empty() && l["exporter_name"].str() == b.name) b.queued = l["name"].str();
            }
        boards->push_back(std::move(b));
    }
    return true;
}

std::string command(const FarmBoard& b, FarmDo what, const FarmSettings& s, const std::string& part, const std::string& file) {
    const std::string with = "jmp shell --lease " + sh_word(b.lease);
    const std::string lease = "jmp create lease --name " + sh_word(b.name) + " --duration " + std::to_string(s.minutes) + "m";
    switch (what) {
        // (A lease of one that somebody has is in line for it by itself.)
        case FarmDo::kReserve: return lease + " -o name";
        case FarmDo::kWait: return lease;
        case FarmDo::kUnwait: return "jmp delete leases " + sh_word(b.queued);
        case FarmDo::kRelease: return "jmp delete leases " + sh_word(b.lease);
        case FarmDo::kConsole: return with + " -- j serial start-console";
        case FarmDo::kShell: return with;
        case FarmDo::kPowerOn: return with + " -- j power on";
        case FarmDo::kPowerOff: return with + " -- j power off";
        case FarmDo::kPowerCycle: return with + " -- j power cycle";
        case FarmDo::kWrite: return with + " -- j " + sh_word(part) + " flash " + sh_word(file);
    }
    return {};
}

std::string parts(const FarmBoard& b, const FarmSettings&) { return "jmp shell --lease " + sh_word(b.lease) + " -- j --help"; }

// The names under "Commands:" in a help text, but those that write nothing.
std::vector<std::string> parts_read(std::string_view out) {
    std::vector<std::string> names;
    bool in = false;
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string_view line = out.substr(at, nl - at);
        at = nl + 1;
        if (line.starts_with("Commands:")) {
            in = true;
        } else if (in && line.starts_with("  ") && !line.starts_with("   ")) {
            const std::string_view l = str_trim(line);
            const std::string name(l.substr(0, l.find(' ')));
            if (name != "power" && name != "serial" && name != "network" && name != "ssh") names.push_back(name);
        } else if (in && !line.starts_with(" ")) {
            in = false;
        }
    }
    return names;
}

}  // namespace

const FarmKind kFarmJumpstarter{"jumpstarter", "Jumpstarter", "jmp", "pip install jumpstarter-cli", list, read, command, parts, parts_read};

}  // namespace blit
