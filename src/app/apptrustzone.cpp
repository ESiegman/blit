// "Check the TrustZone images (secure and non-secure)…" (trustzone.hpp):
// the board's ELF and its other image (debug.symbols), else the two asked
// for; the secure one is the one with entry functions. The SAU from the
// project's CMSIS partition header (partition_<device>.h), the one under a
// Secure folder first. A page of what was found.

#include <algorithm>
#include <memory>

#include "apptrustzone.hpp"
#include "build.hpp"
#include "strutil.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "trustzone.hpp"

namespace blit {

namespace {

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

}  // namespace

void TrustZoneFeature::check_show() {
    const std::string root = workspace_.work_root();
    std::string a, b;
    if (const BuildTask* c = build_.board_config()) {
        auto whole = [&](const std::string& p) { return p.empty() || p[0] == '/' ? p : root + "/" + p; };
        a = whole(c->board.elf);
        b = whole(c->board.debug_symbols);
    }
    if (!a.empty() && !b.empty()) return check_files(a, b);
    const std::string start = root.empty() ? std::string() : root + "/";
    status_.ask_file("The secure image (ELF)", a.empty() ? start : a, [this, b, start](const std::string& s) {
        if (s.empty()) return;
        const std::string first = full_path(s);
        status_.ask_file("The non-secure image (ELF; the folder alone for none)", b.empty() ? start : b, [this, first](const std::string& n) {
            const std::string second = n.empty() || fs_kind(full_path(n)) == 2 ? std::string() : full_path(n);
            check_files(first, second);
        });
    });
}

void TrustZoneFeature::check_files(const std::string& first, const std::string& second) {
    std::string why;
    std::shared_ptr<const Elf> s = Elf::read_file(first, &why), ns;
    if (!s) return status_.notify("Cannot read " + first + ": " + why, 1);
    std::string s_name = first, ns_name = second;
    if (!second.empty()) {
        ns = Elf::read_file(second, &why);
        if (!ns) return status_.notify("Cannot read " + second + ": " + why, 1);
        if (!tz_is_secure(*s) && tz_is_secure(*ns)) std::swap(s, ns), std::swap(s_name, ns_name);
    }
    if (!tz_is_secure(*s) && (!ns || !tz_is_secure(*ns)))
        status_.notify("Neither image has entry functions (__acle_se_): the secure one is built with -mcmse", 1);
    // The SAU's set-up: partition_<device>.h, a Secure folder's first.
    const std::string root = workspace_.work_root();
    std::string header, header_name;
    if (!root.empty()) {
        std::vector<std::string> found;
        for (const std::string& f : files_under(root, {".h"}, 6, 20000))
            if (leaf(f).starts_with("partition_")) found.push_back(f);
        std::ranges::stable_sort(found, {}, [](const std::string& f) { return f.find("/Secure/") == std::string::npos && f.find("/secure/") == std::string::npos; });
        for (const std::string& f : found) {
            std::string text;
            TzReport probe;
            if (fs_read(f, &text, 1 << 20) && tz_sau(text, &probe)) {
                header = std::move(text);
                header_name = f.starts_with(root + "/") ? f.substr(root.size() + 1) : f;
                break;
            }
        }
    }
    auto rel = [&](const std::string& p) { return !root.empty() && p.starts_with(root + "/") ? p.substr(root.size() + 1) : p; };
    const TzReport r = tz_check(*s, ns.get(), header);
    panels_.open_page("TrustZone", tz_markdown(r, rel(s_name), rel(ns_name), header_name));
    if (!r.problems.empty()) status_.notify("TrustZone: " + r.problems.front(), 1);
}

}  // namespace blit
