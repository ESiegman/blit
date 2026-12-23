// The binary inspector's ABI tab (bininspect.hpp): this library against an
// older build of it, another file or what a chosen commit builds, as a
// program built against the older one sees it: what breaks it, what may,
// what does not, each with what changed and its line of source. What breaks
// is put in the Problems list too. The comparing is binabi.hpp's.
#include <algorithm>

#include "binabi.hpp"
#include "bininspect.hpp"
#include "fsio.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostLines = 6;  // (of one change, shown; the table has all)

class Abi : public BinAbiTab {
public:
    using BinAbiTab::BinAbiTab;

    std::string keys() const override {
        return "c an older file \xC2\xB7 g a commit \xC2\xB7 m the checker \xC2\xB7 Enter its source \xC2\xB7 o as it was \xC2\xB7 v " + std::string(all_ ? "only what breaks" : "all") + " \xC2\xB7 / filters \xC2\xB7 T as a table";
    }

    void put_file(const std::string& path, const std::string& name, const std::string& root) override {
        other_ = path, name_ = name.empty() ? std::string(path_base(path)) : name, root_ = root;
        filter_.clear();
        start();
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Abi&>(tab);
        checker_ = was.checker_, all_ = was.all_, filter_ = was.filter_;
        other_ = was.other_, name_ = was.name_, root_ = was.root_;
        r_ = was.r_;
        if (!other_.empty()) start();
    }

    void fill(BinPage& p) override {
        if (!busy_.empty() || !failed_.empty()) p.line_of(busy_.empty() ? failed_ : busy_, busy_.empty() ? kBinBad : kBinMuted);
        if (!r_) {
            if (busy_.empty() && failed_.empty()) {
                p.line_of("Whether a program built against an older build of " + v_.name + " still runs with this one", kBinPlain);
                p.end();
                p.line_of("  c  against another file: the older build", kBinMuted);
                p.line_of("  g  against a commit: blit builds it in a copy of the repository", kBinMuted);
            }
            checkers(p);
            return;
        }
        const AbiReport& r = *r_;
        p.add(name_ + " \xE2\x86\x92 " + v_.name + ": ", kBinAccent);
        p.add(abi_summary(r), r.count(AbiVerdict::kBreaks) ? kBinBad : kBinAccent);
        p.add("  by " + r.checker, kBinMuted), p.end();
        for (const std::string& n : r.notes) p.line_of(n, kBinMuted);
        for (const AbiVerdict v : {AbiVerdict::kBreaks, AbiVerdict::kMayBreak, AbiVerdict::kHarmless}) {
            if (!all_ && v == AbiVerdict::kHarmless) continue;
            std::vector<u32> in;
            for (u32 i = 0; i < r.changes.size(); ++i)
                if (r.changes[i].verdict == v && bin_has(r.changes[i].name, filter_)) in.push_back(i);
            if (in.empty()) continue;
            p.end();
            p.add(abi_verdict_name(v), v == AbiVerdict::kBreaks ? kBinBad : kBinName);
            p.add("  " + std::to_string(in.size()) + (filter_.empty() ? "" : " \xC2\xB7 \"" + filter_ + "\""), kBinMuted), p.end();
            for (const u32 i : in) change(p, r.changes[i], i);
        }
        if (!all_ && r.count(AbiVerdict::kHarmless)) p.end(), p.line_of(std::to_string(r.count(AbiVerdict::kHarmless)) + " harmless, left out: v shows them", kBinMuted);
    }

    bool key(const BinKey& k) override {
        if (k.key == 't' && k.shift) return r_ ? as_table() : void(), true;
        if (k.shift && k.key != '/') return false;
        switch (k.key) {
            case 'c':
                v_.host.ask_file("Check " + v_.name + " against the older build", [this](const std::string& path) {
                    if (!path.empty()) put_file(path, {}, {});
                });
                return true;
            case 'g': return v_.host.earlier(), true;
            case 'm': return choose(), true;
            case 'v': return all_ = !all_, v_.refresh(BinView::kHead), true;
            case '/':
                v_.host.ask("Filter what changed by name (nothing: all)", filter_, [this](const std::string& typed) { filter_ = typed, v_.refresh(BinView::kHead); });
                return true;
            case BinKey::kEnter:
            case 'o': break;
            default: return false;
        }
        if (!r_ || k.ref >= r_->changes.size()) return true;
        const AbiChange& c = r_->changes[k.ref];
        const bool old = k.key == 'o' || c.now.file.empty();
        const AbiPlace& at = old ? c.was : c.now;
        if (at.file.empty()) v_.host.say(c.name + (old && c.how == AbiChange::kAdded ? " is new" : ": its debug information does not say where it is written"), 1);
        else if (!v_.host.source(at.file, at.line, abi_plain(c))) v_.host.say(at.file + " is not here", 1);
        else if (old && k.key != 'o') v_.host.say(c.name + " is gone: this is where " + name_ + " had it");
        return true;
    }

private:
    static std::string abi_plain(const AbiChange& c) { return std::string(abi_bare_type(c.name)); }

    size_t checker() const {
        const auto& all = abi_checkers();
        if (checker_ < all.size()) return checker_;
        for (size_t i = 0; i < all.size(); ++i)
            if (abi_missing(all[i]).empty()) return i;
        return 0;
    }

    void checkers(BinPage& p) const {
        const auto& all = abi_checkers();
        p.end();
        for (size_t i = 0; i < all.size(); ++i) {
            const std::string lacks = abi_missing(all[i]);
            p.add(std::string("  ") + (i == checker() ? "\xE2\x97\x8F " : "\xE2\x97\x8B ") + all[i].name, i == checker() ? kBinAccent : kBinPlain);
            p.add(lacks.empty() ? "  installed" : "  " + lacks + " is not installed (" + all[i].install + ")", kBinMuted);
            p.end();
        }
    }

    void change(BinPage& p, const AbiChange& c, u32 i) {
        static constexpr const char* kHow[] = {"removed", "changed", "added"};
        const AbiPlace& at = c.now.file.empty() ? c.was : c.now;
        p.add("  " + bin_pad(kHow[c.how], 9), kBinMuted), p.add(c.name);
        if (!at.file.empty()) p.add("  " + std::string(path_base(at.file)) + ":" + std::to_string(at.line), kBinMuted);
        p.end(i);
        const bool more = c.details.size() > kMostLines;
        for (size_t d = 0; d < c.details.size() && d < (more ? kMostLines - 1 : kMostLines); ++d) p.line_of("      " + c.details[d], kBinPlain, i);
        if (more) p.line_of("      and " + std::to_string(c.details.size() - kMostLines + 1) + " more (T has them all)", kBinMuted, i);
        if (c.users.empty()) return;
        std::string users = "      used by ";
        for (size_t u = 0; u < c.users.size() && u < 3; ++u) users += (u ? ", " : "") + c.users[u];
        if (c.users.size() > 3) users += " and " + std::to_string(c.users.size() - 3) + " more";
        p.line_of(users, kBinMuted, i);
    }

    void choose() {
        std::vector<std::string> rows;
        for (const AbiChecker& c : abi_checkers()) {
            const std::string lacks = abi_missing(c);
            rows.push_back(std::string(c.name) + (lacks.empty() ? "" : "  \xC2\xB7 " + lacks + " is not installed"));
        }
        v_.host.choose("Check the ABI with", std::move(rows), [this](int i) {
            if (i < 0) return;
            checker_ = static_cast<size_t>(i);
            if (!other_.empty()) start();
            else if (v_.front() == "ABI") v_.refresh();
        });
    }

    void start() {
        const u64 asked = ++asked_;
        const AbiChecker& c = abi_checkers()[checker()];
        busy_ = "Comparing with " + name_ + ", by " + c.name + "\xE2\x80\xA6", failed_.clear();
        if (v_.front() == "ABI") v_.refresh();
        AbiSide now{v_.path, v_.name, v_.file, v_.host.root()}, was{other_, name_ == v_.name ? "the older " + name_ : name_, nullptr, root_.empty() ? v_.host.root() : root_};
        v_.host.work([this, asked, &c, now = std::move(now), was = std::move(was), dir = v_.host.scratch()](std::stop_token stop) mutable -> std::function<void()> {
            std::string why, bytes;
            BinInput in;
            in.path = was.path, in.name = std::string(path_base(was.path));
            std::shared_ptr<const AbiReport> r;
            if (fs_read_whole(was.path, &bytes, &why, u64{4} << 30, stop)) {
                in.bytes = std::make_shared<const std::string>(std::move(bytes)), was.file = bin_read(std::move(in), &why);
                if (was.file) r = abi_check(c, was, now, dir, stop, &why);
                else why = was.name + ": " + why;
            } else {
                why = was.path + ": " + why;
            }
            return [this, asked, r, why, older = was.name] {
                if (asked != asked_) return;
                busy_.clear();
                r_ = r, failed_ = r ? "" : why;
                if (v_.front() == "ABI") v_.refresh(BinView::kHead);
                if (!r) return v_.host.say(why, 1);
                v_.host.problems("ABI of " + v_.name, abi_problems(*r, older));
                v_.host.say(v_.name + " against " + older + ": " + abi_summary(*r), r->count(AbiVerdict::kBreaks) ? 1 : 0);
            };
        });
    }

    void as_table() const {
        static constexpr const char* kHow[] = {"removed", "changed", "added"};
        static constexpr const char* kWhat[] = {"function", "variable", "type"};
        const auto joined = [](const std::vector<std::string>& of) {
            std::string s;
            for (const std::string& x : of) s += (s.empty() ? "" : "; ") + x;
            return bin_cell(std::move(s));
        };
        const auto place = [](const AbiPlace& p) { return p.file.empty() ? std::string() : bin_cell(p.file) + ":" + std::to_string(p.line); };
        std::string t = "Verdict\tChange\tKind\tName\tWhat changed\tUsed by\tSource\tSource before\tSymbol\n";
        for (const AbiChange& c : r_->changes)
            t += std::string(abi_verdict_name(c.verdict)) + "\t" + kHow[c.how] + "\t" + kWhat[c.what] + "\t" + bin_cell(c.name) + "\t" + joined(c.details) + "\t" + joined(c.users) + "\t" + place(c.now) + "\t" + place(c.was) + "\t" + bin_cell(c.symbol) + "\n";
        v_.host.table("ABI: " + name_ + " \xE2\x86\x92 " + v_.name, std::move(t));
    }

    std::shared_ptr<const AbiReport> r_;
    std::string other_, name_, root_;  // the older build: its file, what it is called, its sources' folder
    std::string busy_, failed_, filter_;
    size_t checker_ = ~size_t{0};      // (past the last: the first that is installed)
    bool all_ = true;
    u64 asked_ = 0;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_abi(BinView& v) { return std::make_unique<Abi>(v); }

}  // namespace blit
