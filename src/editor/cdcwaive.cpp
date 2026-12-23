#include "cdcwaive.hpp"

#include <algorithm>

namespace blit {

namespace {

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Whether a name is the pattern's, a * any run of characters.
bool matches(std::string_view pat, std::string_view name) {
    size_t p = 0, n = 0, star = std::string_view::npos, from = 0;
    while (n < name.size()) {
        if (p < pat.size() && pat[p] == '*') star = p++, from = n;
        else if (p < pat.size() && pat[p] == name[n]) ++p, ++n;
        else if (star != std::string_view::npos) p = star + 1, n = ++from;
        else return false;
    }
    while (p < pat.size() && pat[p] == '*') ++p;
    return p == pat.size();
}

}  // namespace

const CdcWaiver* CdcWaivers::find(bool reset, std::string_view from, std::string_view to) const {
    for (const CdcWaiver& w : list)
        if (w.reset == reset && matches(w.from, from) && matches(w.to, to)) return &w;
    return nullptr;
}

CdcWaivers cdc_waivers(std::string_view text) {
    CdcWaivers r;
    u32 n = 0;
    while (!text.empty()) {
        const size_t e = text.find('\n');
        const std::string_view line = trimmed(text.substr(0, e));
        text = e == std::string_view::npos ? std::string_view() : text.substr(e + 1);
        ++n;
        if (line.empty() || line.front() == '#') continue;
        CdcWaiver w;
        w.line = n;
        std::string_view rest;
        if (line.starts_with("crossing ")) {
            rest = line.substr(9);
        } else if (line.starts_with("reset ")) {
            w.reset = true, rest = line.substr(6);
        } else {
            r.wrong.push_back({n, "Not a waiver: \"crossing FROM -> TO: reason\" or \"reset NAME in CLOCK: reason\""});
            continue;
        }
        const std::string_view between = w.reset ? " in " : "->";
        const size_t mid = rest.find(between), colon = rest.find(':', mid == std::string_view::npos ? 0 : mid);
        if (mid == std::string_view::npos || (colon != std::string_view::npos && colon < mid)) {
            r.wrong.push_back({n, w.reset ? "A reset's waiver is \"reset NAME in CLOCK: reason\"" : "A crossing's waiver is \"crossing FROM -> TO: reason\""});
            continue;
        }
        const size_t to = mid + between.size();
        w.from = trimmed(rest.substr(0, mid));
        w.to = trimmed(rest.substr(to, colon == std::string_view::npos ? colon : colon - to));
        if (colon != std::string_view::npos) w.reason = trimmed(rest.substr(colon + 1));
        if (w.from.empty() || w.to.empty()) r.wrong.push_back({n, "A waiver names both ends"});
        else if (w.reason.empty()) r.wrong.push_back({n, "This waiver has no reason, so it waives nothing: write one after a colon"});
        else r.list.push_back(std::move(w));
    }
    return r;
}

std::string cdc_waiver_added(std::string_view text, const CdcWaiver& w) {
    std::string out(text);
    if (out.empty())
        out = "# Clock-domain problems this project accepts, a line each, with the reason:\n"
              "#   crossing FROM -> TO: reason\n"
              "#   reset NAME in CLOCK: reason\n";
    if (!out.ends_with('\n')) out += '\n';
    std::string reason = w.reason;  // (one line)
    std::ranges::replace(reason, '\n', ' ');
    return out + (w.reset ? "reset " : "crossing ") + w.from + (w.reset ? " in " : " -> ") + w.to + ": " + reason + "\n";
}

}  // namespace blit
