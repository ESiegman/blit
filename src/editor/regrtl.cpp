// A register's signals in a design, by their names (regrtl.hpp).
#include "regrtl.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "svreg.hpp"

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

// A register's names, as a signal's is made of them: the peripheral's
// (timer0, and timer as timer0 and timer1 are two of), its own.
struct Named {
    std::vector<std::string> of;
    std::string reg;
};
Named named(const RegSpace::At& a) {
    Named n;
    n.of.push_back(lower(a.peripheral->name));
    std::string family = n.of[0];
    while (!family.empty() && std::isdigit(static_cast<unsigned char>(family.back()))) family.pop_back();
    while (!family.empty() && family.back() == '_') family.pop_back();
    if (family.size() > 1 && family != n.of[0]) n.of.push_back(family);
    n.reg = lower(a.reg->name.substr(a.reg->name.rfind('.') == std::string::npos ? 0 : a.reg->name.rfind('.') + 1));
    n.reg = n.reg.substr(0, n.reg.find('['));
    return n;
}

// Whether `name` has `word` as a word or words of its own ("u_timer0": timer0).
bool has_word(std::string_view name, std::string_view word) {
    for (size_t at = name.find(word); at != std::string_view::npos; at = name.find(word, at + 1)) {
        const size_t end = at + word.size();
        if ((at == 0 || !std::isalnum(static_cast<unsigned char>(name[at - 1]))) && (end == name.size() || !std::isalnum(static_cast<unsigned char>(name[end])))) return true;
    }
    return false;
}

struct Fit {
    int fit = 0;             // 0: it is not named for it
    bool whose = false;      // (its name has the peripheral's)
    const SvdField* field = nullptr;
};
Fit fit_of(const std::vector<std::string>& names, const Named& n, const SvdRegister& r) {
    const auto one = [&](std::string_view s, const SvdField* f, const std::string& tail) {
        Fit x;
        const int own = f ? 1 : 2;
        if (s == tail) return x.fit = own, x.field = f, x;
        for (size_t k = 0; k < n.of.size(); ++k) {
            const std::string full = n.of[k] + "_" + tail;
            if (s == full || (s.size() > full.size() && s.ends_with(full) && s[s.size() - full.size() - 1] == '_')) return x.fit = own + (k ? 2 : 4), x.whose = true, x.field = f, x;
        }
        return x;
    };
    Fit best;
    for (const std::string& s : names) {
        if (const Fit x = one(s, nullptr, n.reg); x.fit > best.fit) best = x;
        for (const SvdField& f : r.fields) {
            // (Its own name, without the register's and the peripheral's: TWD_CTRL_EN is CTRL's EN.)
            std::string field = lower(f.name);
            for (const std::string& p : n.of)
                if (field.size() > p.size() + 1 && field.starts_with(p + "_")) field.erase(0, p.size() + 1);
            if (field.size() > n.reg.size() + 1 && field.starts_with(n.reg + "_")) field.erase(0, n.reg.size() + 1);
            if (const Fit x = one(s, &f, n.reg + "_" + field); x.fit > best.fit) best = x;
        }
    }
    return best;
}

// The modules a peripheral's registers are likely in: named for it, or
// with an instance that is.
std::set<std::string> modules_of(const HdlIndex& ix, const Named& n) {
    std::set<std::string> out;
    const auto is = [&](const std::string& name) { return std::ranges::any_of(n.of, [&, l = lower(name)](const std::string& p) { return has_word(l, p); }); };
    for (const auto& [name, m] : ix.modules) {
        if (is(name)) out.insert(name);
        for (const HdlInstance& i : m.instances)
            if (is(i.name)) out.insert(i.module);
    }
    return out;
}

}  // namespace

std::vector<std::string> reg_modules(const HdlIndex& ix, const SvdPeripheral& p) {
    static const SvdRegister none{};
    const std::set<std::string> all = modules_of(ix, named({&p, &none}));
    return {all.begin(), all.end()};
}

int reg_named(const RegSpace::At& at, std::string_view signal, const SvdField** field) {
    if (!at) return 0;
    const Fit f = fit_of(reg_signal_names(signal), named(at), *at.reg);
    *field = f.field;
    return f.fit;
}

std::vector<RegSignal> reg_signals(const HdlIndex& ix, const RegSpace::At& at, size_t most) {
    std::vector<RegSignal> out;
    if (!at) return out;
    const Named n = named(at);
    const std::set<std::string> likely = modules_of(ix, n);
    bool sure = false;
    std::vector<bool> known;
    for (const auto& [name, m] : ix.modules)
        for (const auto& [signal, place] : m.signals) {
            const Fit f = fit_of(reg_signal_names(signal), n, *at.reg);
            if (!f.fit) continue;
            const bool port = std::ranges::any_of(m.ports, [&](const HdlPort& p) { return p.name == signal; });
            const bool is = f.whose || likely.contains(name);
            // (The register itself before a port that carries it.)
            out.push_back({name, signal, place, f.field, 2 * (f.fit + (likely.contains(name) ? 4 : 0)) - port});
            known.push_back(is);
            sure |= is;
        }
    // (A "ctrl" of a module that says nothing of the timer only where no other is.)
    if (sure) {
        size_t k = 0;
        std::erase_if(out, [&](const RegSignal&) { return !known[k++]; });
    }
    std::ranges::stable_sort(out, std::greater{}, &RegSignal::fit);
    if (out.size() > most) out.resize(most);
    return out;
}

std::vector<RegSpace::At> reg_of_signal(const HdlIndex& ix, const RegSpace& space, std::string_view module, std::string_view signal, std::string_view path) {
    const std::vector<std::string> names = reg_signal_names(signal);
    const std::string there = lower(path);
    struct Found {
        RegSpace::At at;
        int fit = 0;
    };
    std::vector<Found> found;
    for (const SvdPeripheral& p : space.svd()->peripherals) {
        if (p.registers.empty()) continue;
        std::optional<bool> likely;
        const bool on_path = has_word(there, lower(p.name));
        for (const SvdRegister& r : p.registers) {
            const RegSpace::At at{&p, &r};
            const Named n = named(at);
            const Fit f = fit_of(names, n, r);
            if (!f.fit) continue;
            if (!likely) likely = modules_of(ix, n).contains(std::string(module));
            found.push_back({at, f.fit + (*likely ? 8 : 0) + (on_path ? 16 : 0)});
        }
    }
    int best = 0;
    for (const Found& f : found) best = std::max(best, f.fit);
    std::vector<RegSpace::At> out;
    for (const Found& f : found)
        if (f.fit == best) out.push_back(f.at);
    return out;
}

}  // namespace blit
