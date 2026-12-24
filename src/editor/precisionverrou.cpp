// Verrou driven and read (precision.hpp). It tells no error by itself: it
// says where the leading digits of two numbers cancel, more than a number
// of bits asked for, and it rounds at random, everywhere or on lines named.
// So the program is run:
//
//   - as it is, twice: what it prints, the lines that calculate, the lines
//     that cancel, and which printed numbers differ from run to run anyway;
//   - with the cancellation asked for growing, for how much each line loses;
//   - rounded at random, a few times: which printed numbers do not hold;
//   - if some do not, rounded at random on fewer and fewer lines (delta
//     debugging) until those that spoil them are left;
//   - rounded at random on just those, for every number they spoil;
//   - as it is once more, for the calls that lead to them.
//
// A maths library's functions are Verrou's own then, and round as asked: the
// C library's are left alone by it, and an error made in sqrt() would be of
// no line. A line of such a function is told as the lines that call it.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>

#include "precision.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kSeeds = 5;           // (random runs before lines are said to do no harm)
constexpr int kMostRuns = 400;      // (of the search)
constexpr size_t kMostFound = 12;   // (sets of lines that spoil a result)
constexpr int kNever = 100000;      // (a cancellation of so many bits: none)
constexpr size_t kMostCalls = 4;    // (of a library's function, named)
constexpr double kBitsPerDigit = 3.321928;
constexpr std::string_view kLibrary = "interlibmath.cxx";  // Verrou's maths library

// The bits asked for, of a double's 53 and a float's 24. The last is more
// than either has: a result of 0.
constexpr std::array<int, 5> kDouble = {20, 30, 40, 50, 64};
constexpr std::array<int, 5> kFloat = {10, 14, 18, 22, 32};

struct SourceLine {
    std::string raw;  // as Verrou wrote it, and reads it
    PrecisionPlace at;
};

// Verrou's lists of lines: the file, the line and the function, a tab between.
std::vector<SourceLine> source_lines(std::string_view text) {
    std::vector<SourceLine> out;
    for (const std::string_view l : str_split(text, '\n')) {
        const std::vector<std::string_view> f = str_split(l, '\t');
        if (f.size() < 2 || f[0].empty()) continue;
        const int line = std::atoi(std::string(f[1]).c_str());
        if (line > 0) out.push_back({std::string(l), {std::string(f[0]), static_cast<u32>(line), f.size() > 2 ? std::string(f[2]) : std::string()}});
    }
    return out;
}

using LineKey = std::pair<std::string, u32>;
LineKey key_of(const PrecisionPlace& p) { return {std::string(path_base(p.file)), p.line}; }

// Valgrind's list of errors (--show-error-list=yes): how often each was
// made, and at which place.
struct Counted {
    std::string what;
    PrecisionPlace at;
    u64 times = 0;
};
std::vector<Counted> counted_errors(std::string_view log) {
    std::vector<Counted> out;
    Counted now;
    for (std::string_view l : str_split(log, '\n')) {
        if (!l.starts_with("==")) continue;
        const size_t end = l.find("==", 2);
        if (end == std::string_view::npos) continue;
        l = str_trim(l.substr(end + 2));
        if (l.find(" in context ") != std::string_view::npos) {
            std::string n(l.substr(0, l.find(' ')));
            std::erase(n, ',');
            now = {{}, {}, std::strtoull(n.c_str(), nullptr, 10)};
        } else if (now.times && now.what.empty() && l.ends_with(':')) {
            now.what = l.substr(0, l.size() - 1);
        } else if (now.times && l.starts_with("at 0x")) {
            // at 0x109190: main (/home/me/x.c:7)
            const size_t open = l.rfind(" ("), colon = l.rfind(':');
            const size_t name = l.find(": ");
            if (open != std::string_view::npos && colon != std::string_view::npos && colon > open && l.ends_with(')') && name < open) {
                now.at = {std::string(l.substr(open + 2, colon - open - 2)), static_cast<u32>(std::atoi(std::string(l.substr(colon + 1)).c_str())), std::string(l.substr(name + 2, open - name - 2))};
                out.push_back(now);
            }
            now = {};
        }
    }
    return out;
}

// Who calls what calculates (--gen-backtrace): the stacks, as lists of
// addresses, and what is at each address.
struct Calls {
    std::map<std::string, std::vector<PrecisionPlace>, std::less<>> of;  // a library's function: where it is called
    std::map<LineKey, std::string> functions;                            // the function a line is in
};
Calls read_calls(std::string_view stacks, std::string_view addresses) {
    std::map<std::string, PrecisionPlace, std::less<>> at;
    for (const std::string_view l : str_split(addresses, '\n')) {
        // 67113364	small_root+43	root.c	7
        const std::vector<std::string_view> f = str_split(l, '\t');
        if (f.size() < 4) continue;
        at[std::string(f[0])] = {std::string(f[2]), static_cast<u32>(std::atoi(std::string(f[3]).c_str())), std::string(f[1].substr(0, f[1].rfind('+')))};
    }
    Calls c;
    for (const auto& [address, p] : at)
        if (p.line) c.functions.emplace(key_of(p), p.function);
    for (const std::string_view l : str_split(stacks, '\n')) {
        // 4:76373106,67113363,67113532,79376514
        std::string in;  // the library's function, as it was called
        for (const std::string_view address : str_split(l.substr(std::min(l.find(':'), l.size() - 1) + 1), ',')) {
            const auto p = at.find(address);
            if (p == at.end()) break;
            if (path_base(p->second.file) == kLibrary) {
                in = p->second.function;
                continue;
            }
            std::vector<PrecisionPlace>& calls = c.of[in];
            if (!in.empty() && std::ranges::none_of(calls, [&](const PrecisionPlace& o) { return key_of(o) == key_of(p->second); })) calls.push_back(p->second);
            break;
        }
    }
    return c;
}

class VerrouRun : public PrecisionRun {
public:
    explicit VerrouRun(PrecisionTarget t) : target_(std::move(t)) {}

    std::optional<PrecisionStep> next() override {
        const auto cancel = [](int d, int f) { return " --cc-gen-file=\"$d/cc\" --cc-threshold-double=" + std::to_string(d) + " --cc-threshold-float=" + std::to_string(f); };
        // Verrou asks Valgrind to keep the place of the instruction only where
        // memory is read; a cancellation would be of the line its block begins at.
        const std::string exact = "--rounding-mode=native --log-file=\"$d/log\"", each = " --px-default=allregs-at-each-insn --px-file-backed=allregs-at-each-insn", log = precision_part("log", "cat \"$d/log\""), cc = precision_part("cc", "cat \"$d/cc\"");
        switch (phase_) {
            case kExact:
                return step(exact + each + " --check-cancellation=yes --show-error-list=yes --error-limit=no --fullpath-after= --gen-source=\"$d/src\"" + cancel(kDouble[0], kFloat[0]),
                            log + cc + precision_part("src", "cat \"$d/src\""), {}, "looking for digits that cancel");
            case kAgain: return step(exact, log, {}, "running it again, to see what differs by itself");
            case kDoubles: return step(exact + each + cancel(kDouble[rung_], kNever), log + cc, {}, "looking for " + std::to_string(kDouble[rung_]) + " bits that cancel");
            case kFloats: return step(exact + each + cancel(kNever, kFloat[rung_]), log + cc, {}, "looking for " + std::to_string(kFloat[rung_]) + " bits that cancel in floats");
            case kShake: return step(shaken(), log, {}, "rounding every operation at random");
            case kSearch: return step(shaken() + " --source=\"$d/in\"", log, listed(trial_), "rounding " + std::to_string(trial_.size()) + (trial_.size() == 1 ? " line" : " lines") + " at random");
            case kConfirm: return step(shaken() + " --source=\"$d/in\"", log, listed(found_[confirmed_].lines), "seeing which results the lines found spoil");
            case kCalls:
                return step(exact + " --gen-backtrace=\"$d/back\"", log + precision_part("stacks", "cat \"$d\"/back/backInfo-*") + precision_part("addresses", "cat \"$d\"/back/backAddrInfo-*"), {},
                            "looking for the calls that lead there");
            case kDone: break;
        }
        return {};
    }

    bool take(std::string_view out, std::string* why) override {
        std::map<std::string, std::string> parts = precision_parts(out);
        if (*why = precision_failed(parts); !why->empty()) {
            if (phase_ == kCalls) return why->clear(), phase_ = kDone, true;  // (an older one: the lines are known without)
            if (why->find("nknown option") != std::string::npos) *why += ". Verrou 2.6 or newer is needed";
            return false;
        }
        ++runs_;
        const std::vector<PrintedNumber> said = printed_numbers(parts["out"]);
        switch (phase_) {
            case kExact: exact(parts, said); break;
            case kAgain:
                for (size_t i = 0; i < std::max(said.size(), exact_.size()); ++i)
                    if (i >= said.size() || i >= exact_.size() || said[i].text != exact_[i].text) differs_.insert(i);
                if (!differs_.empty()) notes_.push_back(std::to_string(differs_.size()) + " of the numbers printed differ from run to run by themselves, and are left out.");
                phase_ = cancels_.empty() ? kShake : kDoubles, rung_ = 1;
                break;
            case kDoubles:
            case kFloats: climb(parts["cc"]); break;
            case kShake: shake(said); break;
            case kSearch:
                tried(said);
                if (phase_ == kDone && !found_.empty()) phase_ = kConfirm, seed_ = 0;
                break;
            case kConfirm:
                worst_of(&found_[confirmed_].spoils, spoiled(said));
                if (++seed_ < kSeeds) break;
                seed_ = 0;
                if (++confirmed_ == found_.size()) phase_ = kCalls;
                break;
            case kCalls: calls_ = read_calls(parts["stacks"], parts["addresses"]), phase_ = kDone; break;
            case kDone: break;
        }
        if (phase_ == kShake && (exact_.empty() || differs_.size() >= exact_.size())) {
            notes_.push_back(exact_.empty() ? "The program prints no numbers, so there is no result to follow back: only cancellations are shown."
                                            : "Every number printed differs from run to run by itself, so there is no result to follow back: only cancellations are shown.");
            phase_ = kDone;
        }
        return true;
    }

    PrecisionReport report() override {
        PrecisionReport r;
        r.notes = notes_;
        for (const Cancel& c : cancels_) {
            PrecisionLoss l;
            l.at = c.at, l.kind = PrecisionLoss::kCancels, l.bits = c.bits, l.to_zero = c.zero, l.times = c.times;
            r.losses.push_back(std::move(l));
        }
        std::map<size_t, std::vector<size_t>> causes;  // (by printed number)
        for (const Found& f : found_) {
            double most = 0;
            for (const auto& [n, hold] : f.spoils) most = std::max(most, lost(n, hold));
            const auto add = [&](PrecisionPlace at, const std::string& called) {
                for (const auto& [n, hold] : f.spoils) causes[n].push_back(r.losses.size());
                PrecisionLoss l;
                l.at = std::move(at), l.kind = PrecisionLoss::kRounds, l.bits = most, l.called = called;
                r.losses.push_back(std::move(l));
            };
            for (const size_t i : f.lines) {
                PrecisionPlace at = lines_[i].at;
                // (The function Verrou names is the one its block of
                // instructions begins in: a caller's, now and then.)
                if (const auto in = calls_.functions.find(key_of(at)); in != calls_.functions.end()) at.function = in->second;
                const auto calls = path_base(at.file) == kLibrary ? calls_.of.find(at.function) : calls_.of.end();
                if (calls == calls_.of.end() || calls->second.empty()) {
                    add(at, "");
                    continue;
                }
                const std::vector<PrecisionPlace>& all = calls->second;
                for (size_t k = 0; k < std::min(all.size(), kMostCalls); ++k) add(all[k], at.function);
                if (all.size() > 1) r.notes.push_back(at.function + "() is called on " + std::to_string(all.size()) + " lines" + (all.size() > kMostCalls ? ", not all of them listed" : "") + ": which of them spoils a result was not tried.");
            }
        }
        std::map<size_t, i32> bad = bad_;
        for (const Found& f : found_) worst_of(&bad, f.spoils);
        for (const auto& [n, hold] : bad) {
            PrecisionResult x;
            if (n < exact_.size()) {
                x.value = exact_[n].text, x.nth = static_cast<u32>(n) + 1;
                x.digits = exact_[n].digits, x.digits_hold = hold, x.bits = lost(n, hold);
            } else {
                x.kind = PrecisionResult::kOther;
            }
            if (const auto at = causes.find(n); at != causes.end()) x.causes = at->second;
            r.results.push_back(std::move(x));
        }
        precision_sort(&r);
        return r;
    }

private:
    enum Phase : u8 { kExact, kAgain, kDoubles, kFloats, kShake, kSearch, kConfirm, kCalls, kDone };
    struct Cancel {
        PrecisionPlace at;
        double bits = 0;
        bool zero = false;
        bool of_double = false;
        u64 times = 0;
    };
    struct Found {
        std::vector<size_t> lines;
        std::map<size_t, i32> spoils;  // a printed number, and its digits that hold
    };

    PrecisionStep step(const std::string& options, const std::string& after, std::string input, std::string doing) {
        return {precision_script(target_, "verrou", "--libm=instrumented " + options, after), std::move(input), std::move(doing)};
    }
    std::string listed(const std::vector<size_t>& lines) const {
        std::string list;
        for (const size_t i : lines) list += lines_[i].raw + "\n";
        return list;
    }
    std::string shaken() const { return "--rounding-mode=random --vr-seed=" + std::to_string(seed_ + 1) + " --log-file=\"$d/log\""; }
    double lost(size_t n, i32 hold) const { return n < exact_.size() ? (exact_[n].digits - hold) * kBitsPerDigit : 0; }

    void exact(std::map<std::string, std::string>& parts, const std::vector<PrintedNumber>& said) {
        exact_ = said;
        lines_ = source_lines(parts["src"]);
        std::map<LineKey, Counted> counted;
        const Counted* nan = nullptr;
        const std::vector<Counted> errors = counted_errors(parts["log"]);
        for (const Counted& c : errors) {
            if (c.what == "NaN" && !nan) nan = &c;
            if (c.what != "Cancellation") continue;
            Counted& k = counted[key_of(c.at)];
            k.times += c.times, k.at = c.at;
        }
        if (nan) notes_.push_back("A NaN is made at " + std::string(path_base(nan->at.file)) + ":" + std::to_string(nan->at.line) + ".");
        for (const SourceLine& l : source_lines(parts["cc"])) {
            Cancel c{l.at, static_cast<double>(kFloat[0]), false, false, 0};
            if (const auto k = counted.find(key_of(l.at)); k != counted.end()) c.times = k->second.times, c.at.file = k->second.at.file;
            if (std::ranges::none_of(cancels_, [&](const Cancel& o) { return key_of(o.at) == key_of(c.at); })) cancels_.push_back(std::move(c));
        }
        if (const std::string status(str_trim(parts["status"])); status != "0") notes_.push_back("The program ended with status " + status + ".");
        if (lines_.empty()) notes_.push_back("The program has no line numbers (or calculates nothing): build it with -g to see which lines lose precision.");
        phase_ = kAgain;
    }

    // One rung of the ladder: the lines still named cancel that many bits.
    // Doubles first; then floats, if some line may be one.
    void climb(const std::string& cc) {
        const bool doubles = phase_ == kDoubles;
        const std::array<int, 5>& bits = doubles ? kDouble : kFloat;
        const std::vector<SourceLine> still = source_lines(cc);
        for (const SourceLine& l : still)
            for (Cancel& c : cancels_) {
                if (key_of(c.at) != key_of(l.at) || (!doubles && c.of_double)) continue;
                if (doubles) c.of_double = true;
                if (rung_ + 1 == bits.size()) c.zero = true;
                else c.bits = bits[rung_];
            }
        if (!still.empty() && ++rung_ < bits.size()) return;
        rung_ = 1;
        phase_ = doubles && std::ranges::any_of(cancels_, [](const Cancel& c) { return !c.of_double; }) ? kFloats : kShake;
    }

    // The printed numbers that lost more than half of their digits, against
    // the exact run's.
    std::map<size_t, i32> spoiled(const std::vector<PrintedNumber>& said) const {
        std::map<size_t, i32> out;
        for (size_t i = 0; i < std::min(said.size(), exact_.size()); ++i) {
            if (differs_.contains(i)) continue;
            if (const i32 hold = digits_that_hold(exact_[i], said[i]); hold * 2 < exact_[i].digits) out[i] = hold;
        }
        if (said.size() != exact_.size() && differs_.empty()) out[exact_.size()] = 0;  // (more numbers, or fewer)
        return out;
    }
    static void worst_of(std::map<size_t, i32>* all, const std::map<size_t, i32>& more) {
        for (const auto& [n, hold] : more) {
            const auto [at, fresh] = all->emplace(n, hold);
            if (!fresh) at->second = std::min(at->second, hold);
        }
    }

    void shake(const std::vector<PrintedNumber>& said) {
        worst_of(&bad_, spoiled(said));
        if (++seed_ < kSeeds) return;
        seed_ = 0;
        if (bad_.empty()) notes_.push_back("The numbers printed keep at least half of their digits when every operation is rounded at random.");
        if (bad_.empty() || lines_.empty()) return void(phase_ = kDone);
        phase_ = kSearch;
        for (size_t i = 0; i < lines_.size(); ++i) left_.push_back(i);
        trial_ = left_, whole_ = true;
    }

    // ---- delta debugging: trial_ is on trial; core_ is known to spoil a
    // result, and is cut into parts_ pieces, tried alone and then left out.

    void tried(const std::vector<PrintedNumber>& said) {
        ++searched_;
        const std::map<size_t, i32> bad = spoiled(said);
        if (bad.empty() && ++seed_ < kSeeds) return;  // (another seed)
        seed_ = 0;
        judge(bad);
        while (phase_ == kSearch && trial_.empty()) judge({});  // (a cut with nothing in it)
        if (phase_ == kSearch && searched_ >= kMostRuns) {
            notes_.push_back("The search for the lines was stopped after " + std::to_string(runs_) + " runs: there may be more of them.");
            if (!core_.empty()) keep();
            phase_ = kDone;
        }
    }

    void judge(const std::map<size_t, i32>& bad) {
        if (whole_) {
            whole_ = false;
            if (bad.empty()) {
                if (found_.empty()) notes_.push_back("Rounding the lines known here at random spoils no result: the error comes from code with no line numbers.");
                return void(phase_ = kDone);
            }
            core_ = trial_, spoils_ = bad, pieces_ = 2, piece_ = 0, without_ = false;
            return cut();
        }
        if (!bad.empty()) {
            core_ = trial_, spoils_ = bad;
            pieces_ = without_ ? std::max<size_t>(pieces_ - 1, 2) : 2;
            piece_ = 0, without_ = false;
            return cut();
        }
        if (++piece_ < pieces_) return cut();
        piece_ = 0;
        if (!without_ && pieces_ > 2) return without_ = true, cut();
        without_ = false;
        if (pieces_ < core_.size()) return pieces_ = std::min(pieces_ * 2, core_.size()), cut();
        keep();
        // (What else does? The rest, without them.)
        if (left_.empty() || found_.size() >= kMostFound) return void(phase_ = kDone);
        trial_ = left_, whole_ = true;
    }

    void cut() {
        if (core_.size() == 1) {  // (nothing left to cut)
            pieces_ = piece_ = 1, without_ = false;
            keep();
            if (left_.empty() || found_.size() >= kMostFound) return void(phase_ = kDone);
            trial_ = left_, whole_ = true;
            return;
        }
        const size_t a = core_.size() * piece_ / pieces_, b = core_.size() * (piece_ + 1) / pieces_;
        trial_.clear();
        for (size_t i = 0; i < core_.size(); ++i)
            if ((i >= a && i < b) != without_) trial_.push_back(core_[i]);
    }

    void keep() {
        std::erase_if(left_, [&](size_t i) { return std::ranges::find(core_, i) != core_.end(); });
        if (core_.size() > 1) {
            std::string all;
            for (const size_t i : core_) all += (all.empty() ? "" : ", ") + (path_base(lines_[i].at.file) == kLibrary ? lines_[i].at.function + "()" : precision_at(lines_[i].at));
            notes_.push_back("Only together do these lines spoil a result: " + all + ".");
        }
        found_.push_back({core_, spoils_});
        core_.clear();
    }

    PrecisionTarget target_;
    Phase phase_ = kExact;
    size_t rung_ = 1;
    int seed_ = 0, runs_ = 0, searched_ = 0;
    std::vector<PrintedNumber> exact_;
    std::set<size_t> differs_;
    std::vector<SourceLine> lines_;
    std::vector<Cancel> cancels_;
    std::map<size_t, i32> bad_;
    std::vector<size_t> left_, trial_, core_;
    std::map<size_t, i32> spoils_;
    bool whole_ = false, without_ = false;
    size_t pieces_ = 2, piece_ = 0;
    std::vector<Found> found_;
    size_t confirmed_ = 0;  // (of found_: its numbers seen with every seed)
    Calls calls_;
    std::vector<std::string> notes_;
};

}  // namespace

std::unique_ptr<PrecisionRun> verrou_run(const PrecisionTarget& target) { return std::make_unique<VerrouRun>(target); }

}  // namespace blit
