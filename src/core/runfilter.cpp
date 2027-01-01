// A filter of the Recent Runs feed (runfilter.hpp).
#include "runfilter.hpp"

#include <algorithm>
#include <utility>

#include "fuzzy.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

enum Field : u32 { kStatus, kKind, kName, kCommand, kCommit, kBranch, kFolder, kTook, kAge, kErrors, kWarnings, kPinned };
constexpr std::pair<std::string_view, Field> kFields[] = {
    {"status", kStatus}, {"kind", kKind},     {"name", kName},     {"command", kCommand}, {"cmd", kCommand}, {"commit", kCommit},     {"branch", kBranch},
    {"folder", kFolder}, {"dir", kFolder}, {"took", kTook},     {"age", kAge},         {"errors", kErrors}, {"warnings", kWarnings}, {"pinned", kPinned}};
constexpr std::string_view kFieldWords = "status, kind, name, command, commit, branch, folder, took, age, errors, warnings, pinned";
constexpr size_t kFewestHex = 4;

using T = FilterTest;

const std::pair<std::string_view, Field>* field_of(std::string_view name) {
    const std::string small = small_letters(name);
    const auto* const it = std::ranges::find(kFields, std::string_view(small), &std::pair<std::string_view, Field>::first);
    return it == std::end(kFields) ? nullptr : it;
}

bool ordered(T::Op op) { return op == T::kLt || op == T::kLe || op == T::kGt || op == T::kGe; }

class RunNames final : public FilterNames {
public:
    bool head = false;

    bool any_name() const override { return false; }
    bool known(std::string_view name) override { return field_of(name) != nullptr; }
    int alone(T* t, std::string*) override {
        if (t->small != "pinned") return 0;
        t->op = T::kHas, t->field = kPinned;
        return 1;
    }
    bool field(T* t, std::string* why) override {
        const auto* const f = field_of(t->name);
        if (!f) return *why = "A run has no \"" + t->name + "\". It has " + std::string(kFieldWords), false;
        t->field = f->second;
        switch (f->second) {
            case kStatus:
                if (t->op != T::kEq || t->numeric) return true;  // (a number: its exit status)
                if (t->small == "passed" || t->small == "done" || t->small == "success") t->small = "ok";
                if (t->small == "fail" || t->small == "failure" || t->small == "error") t->small = "failed";
                if (t->small == "ok" || t->small == "failed" || t->small == "stopped") return true;
                return *why = "A run's status is ok, failed or stopped, or the number it exited with", false;
            case kKind: {
                if (t->op != T::kEq || std::ranges::find(run_kinds(), t->small) != run_kinds().end()) return true;
                std::string all;
                for (const std::string_view k : run_kinds()) all += (all.empty() ? "" : ", ") + std::string(k);
                return *why = "A run's kind is one of " + all, false;
            }
            case kCommit:
                if (ordered(t->op)) return *why = "Commits are compared with == or !=", false;
                if (t->op != T::kEq) return true;
                if (t->small == "head") return head = true;
                if (t->small.size() >= kFewestHex && std::ranges::all_of(t->small, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })) return true;
                return *why = "A commit is HEAD, or the first letters of its hash, " + std::to_string(kFewestHex) + " or more", false;
            case kTook:
            case kAge: {
                if (t->op != T::kEq && !ordered(t->op)) return true;
                double s = 0;
                if (!run_seconds_read(t->value, &s)) return *why = "Not a length of time: " + t->value + " (90, 1.5s, 20m, 2h, 3d)", false;
                t->numeric = CellNumber::read(std::to_string(s), &t->num);
                return true;
            }
            case kErrors:
            case kWarnings:
                if (t->numeric || (t->op != T::kEq && !ordered(t->op))) return true;
                return *why = "Not a number: " + t->value, false;
            case kPinned:
                if (t->op == T::kEq && (t->small == "yes" || t->small == "no" || t->small == "true" || t->small == "false")) {
                    t->small = t->small == "yes" || t->small == "true" ? "yes" : "no";
                    return true;
                }
                return *why = "pinned is yes or no", false;
            default: return true;
        }
    }
};

bool holds(const T& t, const FeedRun& r, const std::string& head, i64 now) {
    const auto number = [&](double v) {
        CellNumber n;
        n.v = v;
        return t.numeric && (t.op == T::kEq || ordered(t.op)) ? t.holds_order(n.compare(t.num)) : t.holds(std::to_string(static_cast<i64>(v)));
    };
    if (t.op == T::kText) return t.in(r.name) || t.in(r.cmd) || t.in(r.kind) || t.in(r.summary) || t.in(run_status_word(r)) || t.in(r.branch) || (!r.commit.empty() && r.commit.starts_with(t.small));
    switch (t.field) {
        case kStatus:
            if (t.numeric) return !r.stopped && number(r.status);
            if (t.op == T::kEq) return run_status_word(r) == t.small;
            return t.holds(run_status_word(r));
        case kKind: return t.holds(r.kind);
        case kName: return t.holds(r.name);
        case kCommand: return t.holds(r.cmd);
        case kCommit:
            if (t.op != T::kEq) return t.holds(r.commit);
            if (t.small == "head") return !head.empty() && r.commit == head;
            return r.commit.starts_with(t.small);
        case kBranch: return t.holds(r.branch);
        case kFolder: return t.holds(r.dir);
        case kTook: return number(r.seconds);
        case kAge: return number(static_cast<double>(std::max<i64>(0, now - r.ended)));
        case kErrors: return number(r.errors);
        case kWarnings: return number(r.warnings);
        case kPinned: return t.op == T::kHas ? r.pinned : r.pinned == (t.small == "yes");
        default: return false;
    }
}

}  // namespace

const std::vector<std::string_view>& run_kinds() {
    static const std::vector<std::string_view> kinds = {"build", "flash", "sim", "bench", "test", "sweep", "mpi", "check", "profile", "run"};
    return kinds;
}

std::string_view run_status_word(const FeedRun& r) { return r.stopped ? "stopped" : r.status == 0 ? "ok" : "failed"; }

bool run_seconds_read(std::string_view typed, double* seconds) {
    std::string_view s = str_trim(typed);
    static constexpr std::pair<std::string_view, double> kUnits[] = {{"ms", 1e-3}, {"min", 60}, {"s", 1}, {"m", 60}, {"h", 3600}, {"d", 86400}};
    double unit = 1;
    for (const auto& [word, is] : kUnits)
        if (s.ends_with(word)) {
            s.remove_suffix(word.size()), unit = is;
            break;
        }
    CellNumber n;
    if (!CellNumber::read(str_trim(s), &n) || n.v < 0) return false;
    *seconds = n.v * unit;
    return true;
}

bool RunFilter::read(std::string_view typed, RunFilter* out, std::string* why) {
    RunFilter f;
    f.text_ = str_trim(typed);
    RunNames names;
    if (!FieldFilter::read(f.text_, names, &f.tree_, why)) return false;
    f.asks_head_ = names.head;
    *out = std::move(f);
    return true;
}

bool RunFilter::pass(const FeedRun& r, const std::string& head, i64 now) const {
    return tree_.pass([&](const FilterTest& t) { return holds(t, r, head, now); });
}

}  // namespace blit
