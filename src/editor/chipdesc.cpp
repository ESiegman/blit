#include "chipdesc.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>

namespace blit {

namespace {

std::string upper(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return o;
}

// A rule's names, given a chip and what has been read of it.
class Scope final : public ChipScope {
public:
    Scope(const ChipPlan& plan, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask) : plan_(plan), rule_(*plan.rule), facts_(facts), reads_(reads), ask_(ask) {}

    void put(std::string_view n, u64 v) {
        for (auto& [had, value] : vars_)
            if (had == n) {
                value = v;
                return;
            }
        vars_.emplace_back(n, v);
    }
    void drop(std::string_view n) {
        std::erase_if(vars_, [&](const auto& v) { return v.first == n; });
    }
    // Named by an expression of the row's own ("set": null: it has none).
    void row(const ChipExpr* set) { set_ = set; }

    // The registers a region shows are those of region `n` from here on (-1: none is chosen).
    void choose(i64 n) { pick_ = n; }
    void banked() {
        for (const ChipExpr& e : rule_.shows)
            if (const ChipValue a = e.eval(*this); a.known()) shown_.push_back(a.v);
    }

    ChipValue name(std::string_view n) override {
        for (const auto& [had, value] : vars_)
            if (had == n) return {value};
        if (n == "r") return {kMayRead};
        if (n == "w") return {kMayWrite};
        if (n == "x") return {kMayRun};
        if (n == "irqs") return {facts_.irqs};
        if (n == "priority_bits") return {facts_.priority_bits};
        if (n == "word") {
            ChipValue v = core(kChipWordSize);
            return v.v *= 8, v;
        }
        if (n == "set") return set_ ? inner(*set_) : failed();
        if (const auto at = plan_.at.find(n); at != plan_.at.end()) return {at->second};
        for (const auto& [had, value] : rule_.let)
            if (had == n) return inner(value);
        return failed();
    }
    ChipValue word(u64 address) override {
        address &= ~u64{3};
        if (facts_.reads_change.contains(address)) return failed();  // (never one that reading changes)
        const ChipWord key{address, std::ranges::find(shown_, address) != shown_.end() ? pick_ : -1};
        if (ask_->used.size() < kMostWords) ask_->used.insert(key);
        else if (!ask_->used.contains(key)) return failed();
        const auto it = reads_.words.find(key);
        if (it == reads_.words.end()) return ask_->wanted.insert(key), ChipValue{0, ChipValue::kWanted};
        return it->second ? ChipValue{*it->second} : failed();
    }
    ChipValue core(const std::string& reg) override {
        const auto it = reads_.core.find(reg);
        if (it == reads_.core.end()) return ask_->core_wanted.insert(reg), ChipValue{0, ChipValue::kWanted};
        ask_->core_used |= it->second && reg != kChipWordSize;
        return it->second ? ChipValue{*it->second} : failed();
    }
    bool has_register(u64 address) override { return facts_.registers.contains(address); }

    // One of the rule's own expressions, or a row's; `otherwise` where there is none.
    ChipValue is(std::string_view key, u64 otherwise, const std::map<std::string, ChipExpr, std::less<>>* row = nullptr) {
        if (row)
            if (const auto it = row->find(key); it != row->end()) return it->second.eval(*this);
        const auto it = rule_.is.find(key);
        return it != rule_.is.end() ? it->second.eval(*this) : ChipValue{otherwise};
    }
    std::vector<std::string> said(const std::vector<ChipNote>& notes) {
        std::vector<std::string> out;
        for (const ChipNote& n : notes)
            if (n.when.empty() || n.when.eval(*this).yes()) out.push_back(n.say.say(*this));
        return out;
    }

private:
    static constexpr size_t kMostWords = 16384;
    static ChipValue failed() { return {0, ChipValue::kFailed}; }
    ChipValue inner(const ChipExpr& e) {
        if (deep_ >= 32) return failed();
        ++deep_;
        const ChipValue v = e.eval(*this);
        return --deep_, v;
    }
    const ChipPlan& plan_;
    const ChipRule& rule_;
    const ChipFacts& facts_;
    const ChipReads& reads_;
    ChipAsk* ask_;
    std::vector<std::pair<std::string, u64>> vars_;
    std::vector<u64> shown_;
    const ChipExpr* set_ = nullptr;
    i64 pick_ = -1;
    int deep_ = 0;
};

// How many of a rule there are on this chip (its contexts, its channels):
// those whose "if" holds, one after another, `t` left as it was for none.
template <typename F>
void for_each_of(const ChipRule& rule, Scope& s, F&& f) {
    for (u32 t = 0; t < rule.most; ++t) {
        s.put("t", t);
        if (!rule.each.empty() && !rule.each.eval(s).yes()) continue;
        f(rule.each_name.empty() ? std::string() : rule.each_name.say(s));
    }
    s.drop("t");
}

}  // namespace

ChipFacts::ChipFacts(const RegIndex* of) : chip(of) {
    if (!chip) return;
    const Svd& svd = chip->svd();
    priority_bits = svd.nvic_bits <= 8 ? svd.nvic_bits : 0;
    if (!svd.interrupts.empty()) irqs = svd.interrupts.back().value + 1;
    for (const SvdPeripheral& p : svd.peripherals)
        for (const SvdRegister& r : p.registers) {
            registers.insert(r.address);
            if (r.read_clears) reads_change.insert(r.address & ~u64{3});
        }
}

std::string ChipFacts::interrupt(i64 n) const {
    const SvdInterrupt* i = chip && n >= 0 ? chip->svd().interrupt(static_cast<u32>(n)) : nullptr;
    return i ? i->name : std::string();
}

std::string ChipFacts::peripherals(u64 start, u64 end) const {
    if (!chip) return {};
    std::vector<const SvdPeripheral*> in;
    for (const SvdPeripheral& p : chip->svd().peripherals)
        if (p.base >= start && p.base < end) in.push_back(&p);
    std::ranges::stable_sort(in, {}, &SvdPeripheral::base);
    if (in.empty()) return {};
    if (in.size() <= 2) return in[0]->name + (in.size() > 1 ? ", " + in[1]->name : "");
    return in.front()->name + " to " + in.back()->name + ", " + std::to_string(in.size()) + " in all";
}

std::vector<ChipPlan> chip_plans(const std::vector<const ChipRule*>& rules, ChipRule::Kind kind, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask) {
    std::vector<ChipPlan> out;
    for (const ChipRule* rule : rules) {
        if (rule->kind != kind) continue;
        ChipPlan plan;
        plan.rule = rule;
        bool fits = true;
        for (const ChipRule::Register& r : rule->registers) {
            std::optional<u64> at;
            for (const std::string& name : r.at) {
                const size_t mark = std::min(name.find('@'), name.size()), dot = name.find('.');
                if (facts.chip) {
                    if (dot < mark) {
                        if (const SvdRegister* in = facts.chip->named(name.substr(0, dot), name.substr(dot + 1, mark - dot - 1))) at = in->address;
                    } else {
                        for (const SvdPeripheral& p : facts.chip->svd().peripherals)
                            if (!at && upper(p.name) == upper(name.substr(0, mark))) at = p.base;
                    }
                }
                if (!at && mark < name.size()) at = std::strtoull(name.c_str() + mark + 1, nullptr, 0);
                if (at) break;
            }
            if (at) plan.at.emplace(r.name, *at);
            else if (!r.optional) fits = false;
        }
        if (!fits) continue;
        Scope s(plan, facts, reads, ask);
        const ChipValue ok = s.is("if", 1);
        if (ok.state == ChipValue::kWanted) return {};
        if (!ok.yes()) continue;
        out.push_back(std::move(plan));
        if (kind != ChipRule::kRing) break;
    }
    return out;
}

// ---------------------------------------------------------------- interrupts

bool chip_preempts(const ChipRule& rule, const ChipIrq& a, const ChipIrq& b) {
    if (a.never || b.never) return false;
    return rule.high_first ? a.level > b.level : a.level < b.level;
}

ChipIrqs chip_irqs(const ChipPlan& plan, bool all, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask) {
    ChipIrqs out;
    out.rule = plan.rule;
    const ChipRule& rule = *plan.rule;
    Scope s(plan, facts, reads, ask);
    for_each_of(rule, s, [&](const std::string& name) {
        ChipIrqs::Target target;
        target.name = name;
        // (Whether it is enabled comes first: the rest is read of those alone.)
        const auto take = [&](ChipIrq irq, const std::map<std::string, ChipExpr, std::less<>>* row) {
            const ChipValue enabled = s.is("enabled", 1, row);
            if (enabled.state == ChipValue::kFailed) ++out.unread;
            if (!enabled.known() || (!enabled.v && !all)) return;
            irq.enabled = enabled.v;
            const auto set = row ? row->find("set") : rule.is.find("set");
            const bool has_set = !row || set != row->end();
            s.row(has_set ? &set->second : nullptr);
            const ChipValue level = s.is("level", 0, row), pending = s.is("pending", 0, row), active = s.is("active", 0, row);
            const ChipValue priority = has_set || (row && row->contains("priority")) ? s.is("priority", static_cast<u64>(level.v), row) : level;
            const ChipValue order = has_set ? s.is("order", 0, row) : ChipValue{};
            irq.never = has_set && s.is("never", 0, row).yes();
            if (has_set) irq.held = s.said(rule.held);
            s.row(nullptr);
            if (level.state == ChipValue::kFailed || priority.state == ChipValue::kFailed) ++out.unread;
            if (!level.known() || !priority.known() || !order.known()) return;
            irq.level = static_cast<i64>(level.v), irq.priority = priority.v, irq.order = order.v;
            irq.pending = pending.yes(), irq.active = active.yes();
            target.irqs.push_back(std::move(irq));
        };
        const auto row_or_none = [&](std::string_view key) -> const ChipExpr* {
            const auto it = rule.is.find(key);
            return it == rule.is.end() ? nullptr : &it->second;
        };
        for (const ChipRule::Fixed& f : rule.fixed) {
            // (What the controller says of its own lines is not theirs.)
            std::map<std::string, ChipExpr, std::less<>> own = f.is;
            ChipIrq irq;
            irq.number = f.number, irq.name = f.name, irq.own = true;
            for (const char* k : {"enabled", "pending", "active"})
                if (!own.contains(k)) {
                    std::string why;
                    own[k].parse(std::string_view(k) == "enabled" ? "1" : "0", &why);
                }
            take(std::move(irq), &own);
        }
        const ChipExpr* const first = row_or_none("first");
        const ChipValue from = first ? first->eval(s) : ChipValue{}, to = s.is("end", 0);
        if (from.state == ChipValue::kFailed || to.state == ChipValue::kFailed) ++out.unread;
        if (from.known() && to.known())
            for (u64 n = from.v; n < std::min<u64>(to.v, 1024); ++n) {
                s.put("n", n);
                ChipIrq irq;
                irq.number = static_cast<i64>(n), irq.name = facts.interrupt(irq.number);
                if (irq.name.empty()) irq.name = "IRQ " + std::to_string(n);
                take(std::move(irq), nullptr);
            }
        s.drop("n");
        std::ranges::stable_sort(target.irqs, [&](const ChipIrq& a, const ChipIrq& b) {
            if (a.enabled != b.enabled) return a.enabled;
            if (a.never != b.never) return b.never;
            if (a.level != b.level) return rule.high_first ? a.level > b.level : a.level < b.level;
            return a.order != b.order ? a.order < b.order : a.number < b.number;
        });
        target.notes = s.said(rule.notes);
        out.targets.push_back(std::move(target));
    });
    return out;
}

// ---------------------------------------------------------------- protection

std::optional<u64> chip_select(const ChipPlan& plan, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask) {
    if (plan.rule->select.empty()) return std::nullopt;
    Scope s(plan, facts, reads, ask);
    const ChipValue v = plan.rule->select.eval(s);
    return v.known() ? std::optional<u64>(v.v) : std::nullopt;
}

ChipProtection chip_protection(const ChipPlan& plan, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask) {
    ChipProtection out;
    out.rule = plan.rule;
    const ChipRule& rule = *plan.rule;
    Scope s(plan, facts, reads, ask);
    s.banked();
    const ChipValue on = s.is("on", 0), count = s.is("count", 0), space = s.is("space", 32);
    out.unread += !on.known() + !count.known() + !space.known();
    if (out.unread) return out;
    out.on = on.v, out.count = std::min<u64>(count.v, 256);
    const u64 end = space.v >= 63 ? u64{1} << 63 : u64{1} << space.v;
    const auto access_of = [&](size_t mode, const ChipExpr& e) {
        const ChipValue v = e.eval(s);
        if (v.state == ChipValue::kFailed && mode == 0) ++out.unread;
        return static_cast<u8>(v.known() ? v.v & 7 : 0);
    };
    for (size_t n = 0; n < out.count; ++n) {
        s.choose(static_cast<i64>(n)), s.put("n", n);
        s.drop("start");
        const ChipValue is_on = s.is("region", 0);
        if (is_on.state == ChipValue::kFailed) ++out.unread;
        if (!is_on.yes()) continue;
        ChipProtection::Region r;
        r.n = n;
        const ChipValue start = s.is("start", 0);
        s.put("start", start.v);
        const ChipValue size = s.is("size", 0), parts = s.is("parts", 1), off = s.is("off", 0);
        if (!start.known() || !size.known() || !parts.known() || !off.known()) {
            out.unread += start.state != ChipValue::kWanted && size.state != ChipValue::kWanted;
            continue;
        }
        r.start = std::min(start.v, end), r.end = size.v > end - r.start ? end : r.start + size.v;
        for (size_t m = 0; m < rule.access.size(); ++m) r.access.push_back(access_of(m, rule.access[m].second));
        r.says = s.said(rule.says);
        const u64 cut = std::clamp<u64>(parts.v, 1, 64), part = size.v / cut;
        for (u64 k = 0; k < cut; ++k) {
            const u64 a = std::min(r.start + k * part, r.end), b = k + 1 == cut ? r.end : std::min(a + part, r.end);
            if (off.v >> k & 1 || a >= b) continue;
            if (!r.covers.empty() && r.covers.back().second == a) r.covers.back().second = b;
            else r.covers.emplace_back(a, b);
        }
        out.regions.push_back(std::move(r));
    }
    s.choose(-1), s.drop("n"), s.drop("start");

    // The address space cut where anything begins or ends; each piece the one that decides there.
    struct Place {
        u64 start = 0, end = 0;
        std::vector<u8> access;
    };
    std::vector<Place> spans;
    std::set<u64> edges{0, end};
    for (const ChipRule::Span& p : rule.spans) {
        const ChipValue a = p.start.eval(s), n = p.size.eval(s);
        Place at{std::min(a.v, end), 0, {}};
        at.end = n.v > end - at.start ? end : at.start + n.v;
        for (size_t m = 0; m < p.access.size(); ++m) at.access.push_back(access_of(m, p.access[m]));
        edges.insert(at.start), edges.insert(at.end);
        spans.push_back(std::move(at));
    }
    if (out.on)
        for (const ChipProtection::Region& r : out.regions)
            for (const auto& [a, b] : r.covers) edges.insert(a), edges.insert(b);
    const auto span_at = [&](u64 a, bool over) {
        for (size_t i = 0; i < spans.size(); ++i)
            if (rule.spans[i].over == over && a >= spans[i].start && a < spans[i].end) return static_cast<int>(i);
        return -1;
    };
    for (auto it = edges.begin(); std::next(it) != edges.end(); ++it) {
        ChipProtection::Piece p;
        p.start = *it, p.end = *std::next(it);
        p.span = span_at(p.start, true);
        size_t by = 0;
        for (size_t i = 0; p.span < 0 && out.on && i < out.regions.size(); ++i) {
            if (!std::ranges::any_of(out.regions[i].covers, [&](const auto& c) { return p.start >= c.first && p.start < c.second; })) continue;
            if (++by == 1 || rule.wins == ChipRule::kLast) p.region = static_cast<int>(i);
        }
        p.clash = by > 1 && rule.wins == ChipRule::kNone;
        if (p.span < 0 && p.region < 0) p.span = span_at(p.start, false);
        if (p.clash) p.region = -1;
        if (p.region >= 0) p.access = out.regions[static_cast<size_t>(p.region)].access, out.regions[static_cast<size_t>(p.region)].decides = true;
        else if (p.span >= 0 && !p.clash) p.access = spans[static_cast<size_t>(p.span)].access;
        p.access.resize(rule.access.size());
        if (!out.pieces.empty()) {
            ChipProtection::Piece& was = out.pieces.back();
            // (One with the piece before it, unless another region begins or ends between them.)
            const auto covered = [&](u64 a) {
                std::vector<size_t> in;
                for (size_t i = 0; i < out.regions.size(); ++i)
                    if (std::ranges::any_of(out.regions[i].covers, [&](const auto& c) { return a >= c.first && a < c.second; })) in.push_back(i);
                return in;
            };
            if (was.region == p.region && was.span == p.span && was.clash == p.clash && was.access == p.access && covered(was.start) == covered(p.start)) {
                was.end = p.end;
                continue;
            }
        }
        out.pieces.push_back(std::move(p));
    }
    out.notes = s.said(rule.notes);
    return out;
}

// ---------------------------------------------------------------- rings

namespace {

ChipRing ring_from(const ChipRule& rule, Scope& s, u64 head) {
    ChipRing out;
    out.rule = &rule, out.head = head;
    s.put("head", head), s.put("at", head), s.put("i", 0);
    const ChipValue size = s.is("size", 0);
    out.size = size.v;
    s.put("size", size.v);
    const ChipValue count = s.is("count", kChipRingMost);
    const size_t most = std::min<u64>(count.known() ? count.v : kChipRingMost, kChipRingMost);
    if (rule.is.contains("now"))
        if (const ChipValue now = s.is("now", 0); now.known()) out.now = now.v;
    std::map<u64, size_t> seen;
    out.end = ChipRing::kCut;
    for (u64 at = head; out.entries.size() < most;) {
        seen.emplace(at, out.entries.size());
        s.put("at", at), s.put("i", out.entries.size());
        ChipRing::Entry e;
        e.at = at;
        const ChipValue owner = s.is("owner", 0), next = s.is("next", 0);
        e.read = owner.known(), e.hardware = owner.yes();
        if (rule.is.contains("buffer"))
            if (const ChipValue v = s.is("buffer", 0); v.known()) e.buffer = v.v;
        if (rule.is.contains("length"))
            if (const ChipValue v = s.is("length", 0); v.known()) e.length = v.v;
        if (e.read) e.says = s.said(rule.says);
        out.hardware += e.hardware;
        out.entries.push_back(std::move(e));
        if (!owner.known() || !next.known()) {
            out.end = ChipRing::kUnread;
            break;
        }
        if (!next.v) {
            out.end = ChipRing::kEnds;
            break;
        }
        if (const auto was = seen.find(next.v); was != seen.end()) {
            out.end = was->second ? ChipRing::kJoins : ChipRing::kCloses, out.joins = was->second;
            break;
        }
        at = next.v;
    }
    out.notes = s.said(rule.notes);
    return out;
}

}  // namespace

std::vector<ChipRing> chip_rings(const ChipPlan& plan, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask) {
    std::vector<ChipRing> out;
    if (!plan.rule->is.contains("head")) return out;
    Scope s(plan, facts, reads, ask);
    for_each_of(*plan.rule, s, [&](const std::string& name) {
        const ChipValue head = s.is("head", 0);
        if (!head.yes()) return;
        out.push_back(ring_from(*plan.rule, s, head.v));
        out.back().name = plan.rule->name + (name.empty() ? "" : ", " + name);
        for (const char* v : {"head", "at", "i", "size"}) s.drop(v);
    });
    return out;
}

ChipRing chip_ring(const ChipPlan& plan, u64 head, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask) {
    Scope s(plan, facts, reads, ask);
    ChipRing r = ring_from(*plan.rule, s, head);
    r.name = plan.rule->name;
    return r;
}

}  // namespace blit
