// The binary inspector's Parts tab (bininspect.hpp): the parts list (SBOM)
// of a build (partslist.hpp), each part with where it was found, written
// out as SPDX or CycloneDX.
#include <algorithm>
#include <chrono>
#include <ctime>

#include "bininspect.hpp"
#include "partslist.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string now_utc() {
    const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm at{};
    gmtime_r(&t, &at);
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &at);
    return text;
}

class Parts : public BinTab {
public:
    using BinTab::BinTab;

    std::string keys() const override { return "Enter where it was found \xC2\xB7 e exports as SPDX or CycloneDX \xC2\xB7 / filters \xC2\xB7 T as a table"; }

    void fill(BinPage& p) override {
        if (!asked_) read();
        if (busy_) return p.line_of("Reading what " + v_.name + " is made of\xE2\x80\xA6", kBinMuted);
        size_t known = 0;
        for (const ListedPart& q : list_.parts) known += !q.version.empty();
        p.line_of(list_.parts.empty() ? "No library, system or package was recognised in " + v_.name + "." : std::to_string(list_.parts.size()) + (list_.parts.size() == 1 ? " part, " : " parts, ") + std::to_string(known) + " with a version" + (map_.empty() ? "" : " \xC2\xB7 with the linker map " + map_) + (filter_.empty() ? "" : " \xC2\xB7 \"" + filter_ + "\""), kBinMuted);
        size_t name = 4, version = 7, licence = 7;
        for (const ListedPart& q : list_.parts) name = std::max(name, std::min<size_t>(q.name.size(), 40)), version = std::max(version, std::min<size_t>(q.version.size(), 28)), licence = std::max(licence, std::min<size_t>(q.licence.size(), 34));
        if (!list_.parts.empty()) p.line_of("  " + bin_pad("Name", name + 2) + bin_pad("Version", version + 2) + bin_pad("Kind", 12) + bin_pad("Licence", licence + 2) + "Found in", kBinName);
        for (u32 i = 0; i < list_.parts.size(); ++i) {
            const ListedPart& q = list_.parts[i];
            if (!bin_has(q.name, filter_)) continue;
            p.add("  " + bin_pad(q.name, name + 2));
            p.add(bin_pad(q.version.empty() ? "not said" : q.version, version + 2), q.version.empty() ? kBinMuted : kBinAccent);
            p.add(bin_pad(q.shared ? "shared" : parts_is(q.is), 12));
            p.add(bin_pad(q.licence, licence + 2) + q.found[0].first + (q.found.size() > 1 ? ", and " + std::to_string(q.found.size() - 1) + " more" : ""), kBinMuted);
            p.end(i);
            if (open_ != i) continue;
            for (const auto& [where, how] : q.found) p.line_of("      " + where + ": " + how, kBinMuted, i);
            for (const auto& [what, text] : {std::pair{"package URL  ", &q.purl}, {"CPE  ", &q.cpe}, {"by  ", &q.by}})
                if (!text->empty()) p.line_of("      " + std::string(what) + *text, kBinMuted, i);
        }
        if (list_.notes.empty()) return;
        p.end();
        p.line_of("Not looked in", kBinName);
        for (const std::string& n : list_.notes) p.line_of("  " + n, kBinMuted);
    }

    bool key(const BinKey& k) override {
        if (k.key == 't' && k.shift) return table(), true;
        if (k.key == '/') {
            v_.host.ask("Filter the parts by name (nothing: all)", filter_, [this](const std::string& typed) { filter_ = typed, v_.refresh(BinView::kHead); });
            return true;
        }
        if (k.shift) return false;
        if (k.key == 'e') return write(), true;
        if (k.key != BinKey::kEnter) return false;
        if (k.ref < list_.parts.size()) open_ = open_ == k.ref ? BinPage::kNoRef : k.ref, v_.refresh(v_.page().of_ref(k.ref));
        return true;
    }

    void carry(const BinTab& tab) override { filter_ = static_cast<const Parts&>(tab).filter_; }

private:
    void read() {
        asked_ = busy_ = true;
        v_.host.work([this, file = v_.file, path = v_.path, name = v_.name](std::stop_token stop) -> std::function<void()> {
            SizeTree tree;
            std::string map;
            const bool mapped = !path.empty() && file->kind.find("executable") != std::string::npos && bin_map_of(path, *file, &tree, &map, stop);
            PartsList l = parts_of(*file, name, mapped ? &tree : nullptr, stop);
            return [this, l = std::move(l), map] { list_ = l, map_ = map, busy_ = false, again(); };
        });
    }

    void write() {
        if (busy_) return v_.host.say("The parts are still being read", 1);
        v_.host.choose("Write the parts list as", {"CycloneDX 1.5 (JSON)", "SPDX 2.3 (JSON)"}, [this](int i) {
            if (i < 0) return;
            const std::string time = now_utc(), tool = v_.host.version();
            v_.host.save(i ? "Write the parts list as SPDX to" : "Write the parts list as CycloneDX to", v_.name + (i ? ".spdx.json" : ".cdx.json"), i ? parts_spdx(list_, time, tool) : parts_cyclonedx(list_, time, tool));
        });
    }

    void table() {
        std::string t = "Name\tVersion\tKind\tLicence\tPackage URL\tCPE\tFound in\n";
        for (const ListedPart& q : list_.parts) {
            std::string where;
            for (const auto& f : q.found) where += (where.empty() ? "" : "; ") + f.first;
            t += bin_cell(q.name) + "\t" + bin_cell(q.version) + "\t" + (q.shared ? "shared library" : parts_is(q.is)) + "\t" + bin_cell(q.licence) + "\t" + q.purl + "\t" + q.cpe + "\t" + bin_cell(where) + "\n";
        }
        v_.host.table(v_.name + " parts", std::move(t));
    }

    PartsList list_;
    std::string map_, filter_;
    u32 open_ = BinPage::kNoRef;
    bool asked_ = false, busy_ = false;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_parts(BinView& v) { return std::make_unique<Parts>(v); }

}  // namespace blit
