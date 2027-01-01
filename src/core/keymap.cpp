#include "keymap.hpp"

#include <algorithm>
#include <cstdlib>

#include "utf8.hpp"

namespace blit {

namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

bool same_name(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

const struct {
    const char* name;
    u8 kind;
    u32 ch;
} kNamed[] = {{"Esc", MapKey::kEsc, 0},       {"CR", MapKey::kEnter, 0},       {"Enter", MapKey::kEnter, 0},   {"Return", MapKey::kEnter, 0},
              {"BS", MapKey::kBackspace, 0},  {"Tab", MapKey::kTab, 0},        {"Left", MapKey::kLeft, 0},     {"Right", MapKey::kRight, 0},
              {"Up", MapKey::kUp, 0},         {"Down", MapKey::kDown, 0},      {"Home", MapKey::kHome, 0},     {"End", MapKey::kEnd, 0},
              {"Del", MapKey::kDelete, 0},    {"Delete", MapKey::kDelete, 0},  {"PageUp", MapKey::kPageUp, 0}, {"PageDown", MapKey::kPageDown, 0},
              {"Space", MapKey::kChar, ' '},  {"lt", MapKey::kChar, '<'},      {"Bar", MapKey::kChar, '|'},    {"Bslash", MapKey::kChar, '\\'}};

// A key's name without its modifiers: "Tab", "F5", or one character.
bool named_key(std::string_view name, MapKey* k) {
    for (const auto& x : kNamed)
        if (same_name(name, x.name)) {
            k->kind = x.kind;
            k->ch = x.ch;
            return true;
        }
    if (name.size() >= 2 && name.size() <= 3 && lower(name[0]) == 'f') {
        u32 n = 0;
        for (size_t i = 1; i < name.size(); ++i) {
            if (name[i] < '0' || name[i] > '9') return false;
            n = n * 10 + static_cast<u32>(name[i] - '0');
        }
        if (n < 1 || n > 24) return false;
        k->kind = MapKey::kFn;
        k->ch = n;
        return true;
    }
    const Decoded d = decode_utf8(reinterpret_cast<const u8*>(name.data()), name.size());
    if (name.empty() || d.len != name.size()) return false;
    k->kind = MapKey::kChar;
    k->ch = d.cp;
    return true;
}

// Shift is a modifier of a key held with Ctrl, Alt or Cmd, and of the keys
// that are not characters; of a character alone it is the character. With
// Ctrl a capital is the same key as the small letter, as in Vim (<C-S> is
// <C-s>; Shift is there only if it is written, <C-S-s>); with Alt or Cmd
// alone a capital is the letter with Shift (<M-J> is <M-S-j>).
void settle(MapKey* k) {
    if (k->kind != MapKey::kChar) return;
    const bool upper = k->ch >= 'A' && k->ch <= 'Z';
    if (k->mods & MapKey::kCtrl) {
        if (upper) k->ch += 32;
    } else if (k->mods & (MapKey::kAlt | MapKey::kCmd)) {
        if (upper) k->ch += 32, k->mods |= MapKey::kShift;
    } else if (k->mods & MapKey::kShift) {
        if (k->ch >= 'a' && k->ch <= 'z') k->ch -= 32;
        k->mods = static_cast<u8>(k->mods & ~MapKey::kShift);
    }
}

}  // namespace

bool parse_keys(std::string_view s, std::string_view leader, std::vector<MapKey>* out, std::string* err) {
    out->clear();
    for (size_t i = 0; i < s.size();) {
        const size_t close = s[i] == '<' ? s.find('>', i) : std::string_view::npos;
        if (close != std::string_view::npos && close > i + 1) {
            std::string_view name = s.substr(i + 1, close - i - 1);
            if (same_name(name, "leader")) {
                std::vector<MapKey> lead;
                if (!parse_keys(leader.empty() ? "\\" : leader, "\\", &lead, err)) return false;
                out->insert(out->end(), lead.begin(), lead.end());
                i = close + 1;
                continue;
            }
            MapKey k;
            // Modifiers: one letter and a dash each, in any order.
            while (name.size() > 2 && name[1] == '-') {
                const char m = lower(name[0]);
                const u8 bit = m == 'c' ? MapKey::kCtrl : (m == 'm' || m == 'a') ? MapKey::kAlt : m == 'd' ? MapKey::kCmd : m == 's' ? MapKey::kShift : 0;
                if (!bit) break;
                k.mods |= bit;
                name.remove_prefix(2);
            }
            if (!named_key(name, &k)) {
                if (err) *err = "unknown key <" + std::string(s.substr(i + 1, close - i - 1)) + "> (a \"<\" by itself is written <lt>)";
                return false;
            }
            settle(&k);
            out->push_back(k);
            i = close + 1;
            continue;
        }
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        MapKey k;
        k.ch = d.cp;
        if (k.ch == '\n' || k.ch == '\r') k.kind = MapKey::kEnter, k.ch = 0;
        else if (k.ch == '\t') k.kind = MapKey::kTab, k.ch = 0;
        else if (k.ch == 27) k.kind = MapKey::kEsc, k.ch = 0;
        out->push_back(k);
        i += d.len;
    }
    return true;
}

std::string key_notation(std::span<const MapKey> keys) {
    std::string out;
    for (const MapKey& k : keys) {
        std::string name;
        for (const auto& x : kNamed)
            if (name.empty() && x.kind == k.kind && x.ch == k.ch) name = x.name;
        if (k.kind == MapKey::kFn) name = "F" + std::to_string(k.ch);
        if (name.empty() && !k.mods) {
            append_utf8(&out, k.ch);
            continue;
        }
        out += '<';
        if (k.mods & MapKey::kCtrl) out += "C-";
        if (k.mods & MapKey::kAlt) out += "M-";
        if (k.mods & MapKey::kCmd) out += "D-";
        if (k.mods & MapKey::kShift) out += "S-";
        if (name.empty()) append_utf8(&out, k.ch);
        else out += name;
        out += '>';
    }
    return out;
}

u8 Keymaps::modes_of(std::string_view letters) {
    if (letters.empty()) return kNormal | kVisual | kPending;
    u8 m = 0;
    for (const char c : letters) {
        switch (c) {
            case 'n': m |= kNormal; break;
            case 'i': m |= kInsert; break;
            case 'v':
            case 'x': m |= kVisual; break;
            case 'o': m |= kPending; break;
            case 'c': m |= kCommand; break;
            default: return 0;
        }
    }
    return m;
}

std::vector<int> Keymaps::unused(std::vector<int> fns) const {
    std::ranges::sort(fns);
    const auto twice = std::ranges::unique(fns);
    fns.erase(twice.begin(), twice.end());
    std::erase_if(fns, [&](int fn) { return fn < 0 || std::ranges::any_of(maps_, [&](const Map& m) { return m.fn == fn; }) || std::ranges::any_of(under_, [&](const Under& u) { return u.map.fn == fn; }); });
    return fns;
}

u8 Keymaps::take_out(u8 modes, std::span<const MapKey> lhs, u64 buf, std::string_view context, const Who* who, bool removing, std::vector<int>* fns, std::string* over) {
    const auto these = [&](const Map& m) { return (m.modes & modes) && m.buf == buf && m.context == context && std::equal(m.lhs.begin(), m.lhs.end(), lhs.begin(), lhs.end()); };
    const auto rank = [&](const std::string& owner) { return who && who->rank_of ? who->rank_of(owner) : 0; };
    const auto own = [&](const Map& m) { return !who || m.owner == who->owner || (!who->via.empty() && m.owner == who->via); };
    // What it has under a higher owner's goes (made again, or taken out).
    u8 under = 0;
    if (who)
        std::erase_if(under_, [&](Under& u) {
            if (!these(u.map) || u.by == who->owner || (!own(u.map) && (who->rank > 0 || rank(u.map.owner) > 0))) return false;
            under |= u.map.modes & modes;
            u.map.modes = static_cast<u8>(u.map.modes & ~modes);
            if (u.map.modes) return false;
            fns->push_back(u.map.fn);
            return true;
        });
    u8 left = 0;
    for (size_t i = 0; i < maps_.size();) {
        Map& m = maps_[i];
        if (!these(m)) {
            ++i;
            continue;
        }
        u8 mine = m.modes & modes;
        if (who && !own(m) && !who->typed && rank(m.owner) > who->rank) {  // (not its to take, but where it had none of its own)
            const u8 keep = removing ? mine & under : mine;
            left |= keep;
            if (keep && over) *over = m.owner;
            mine = static_cast<u8>(mine & ~keep);
        } else if (who && !own(m) && who->rank > 0) {
            under_.push_back({m, who->owner, i});
            under_.back().map.modes = mine;
        }
        m.modes = static_cast<u8>(m.modes & ~mine);
        if (m.modes) {
            ++i;
            continue;
        }
        fns->push_back(m.fn);
        maps_.erase(maps_.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return left;
}

std::vector<int> Keymaps::remove(u8 modes, std::span<const MapKey> lhs, u64 buf, std::string_view context, const Who* who) {
    std::vector<int> fns;
    take_out(modes, lhs, buf, context, who, true, &fns, nullptr);
    index();
    return unused(std::move(fns));
}

std::vector<int> Keymaps::set(Map m, const Who* who) {
    // (Someone else's mapping of the same keys, or the user's own of another
    // line: noted, for the conflict report.)
    for (const Map& old : maps_)
        if ((old.modes & m.modes) && old.buf == m.buf && old.context == m.context && old.lhs == m.lhs &&
            (old.owner != m.owner || (m.owner.empty() && !m.where.empty() && !old.where.empty() && old.where != m.where))) {
            if (replaced_.size() >= 100) replaced_.erase(replaced_.begin());
            replaced_.push_back({m.lhs, static_cast<u8>(old.modes & m.modes), m.context, old.owner, m.owner, old.desc.empty() ? old.keys : old.desc, old.where, m.where});
        }
    std::vector<int> fns;
    std::string over;
    const u8 left = take_out(m.modes, m.lhs, m.buf, m.context, who, false, &fns, &over);
    if (left && !m.lhs.empty()) {  // (under the higher owner's, in those modes)
        under_.push_back({m, over, maps_.size()});
        under_.back().map.modes = left;
        m.modes = static_cast<u8>(m.modes & ~left);
    }
    if (!m.lhs.empty() && m.modes) maps_.push_back(std::move(m));
    index();
    return unused(std::move(fns));
}

std::vector<int> Keymaps::clear() {
    std::vector<int> fns;
    for (const Map& m : maps_) fns.push_back(m.fn);
    for (const Under& u : under_) fns.push_back(u.map.fn);
    maps_.clear();
    under_.clear();
    replaced_.clear();
    index();
    return unused(std::move(fns));
}

std::vector<int> Keymaps::clear_buf(u64 buf) {
    std::vector<int> fns;
    std::erase_if(maps_, [&](const Map& m) { return m.buf == buf && (fns.push_back(m.fn), true); });
    std::erase_if(under_, [&](const Under& u) { return u.map.buf == buf && (fns.push_back(u.map.fn), true); });
    index();
    return unused(std::move(fns));
}

std::vector<int> Keymaps::clear_owned(std::string_view owner, const std::function<int(std::string_view)>& rank_of) {
    const auto rank = [&](const std::string& who) { return rank_of ? rank_of(who) : 0; };
    std::vector<int> fns;
    std::erase_if(maps_, [&](const Map& m) { return m.owner == owner && (fns.push_back(m.fn), true); });
    std::vector<Under> back;
    std::erase_if(under_, [&](Under& u) {
        if (u.map.owner == owner) return fns.push_back(u.map.fn), true;
        if (u.by != owner) return false;
        back.push_back(std::move(u));
        return true;
    });
    std::ranges::stable_sort(back, {}, [&](const Under& u) { return rank(u.map.owner); });
    for (Under& u : back) {
        // (Where another's is there by now: under it if that ranks higher,
        // over it if lower; one's own made since is what there is.)
        for (size_t i = 0; i < maps_.size() && u.map.modes;) {
            Map& m = maps_[i];
            const u8 both = m.modes & u.map.modes;
            if (!both || m.buf != u.map.buf || m.context != u.map.context || m.lhs != u.map.lhs) {
                ++i;
                continue;
            }
            const int has = rank(m.owner), was = rank(u.map.owner);
            if (has < was) {
                under_.push_back({m, u.map.owner, i});
                under_.back().map.modes = both;
                m.modes = static_cast<u8>(m.modes & ~both);
                if (!m.modes) {
                    maps_.erase(maps_.begin() + static_cast<std::ptrdiff_t>(i));
                    continue;
                }
            } else {
                if (has > was) {
                    under_.push_back({u.map, m.owner, u.at});
                    under_.back().map.modes = both;
                }
                u.map.modes = static_cast<u8>(u.map.modes & ~both);
            }
            ++i;
        }
        if (!u.map.modes) {
            fns.push_back(u.map.fn);
            continue;
        }
        // (The rest of the same mapping, if only some of its modes were covered: one again.)
        const auto rest = std::ranges::find_if(maps_, [&](const Map& m) {
            return m.owner == u.map.owner && m.fn == u.map.fn && m.keys == u.map.keys && m.where == u.map.where && m.buf == u.map.buf && m.context == u.map.context && m.lhs == u.map.lhs;
        });
        if (rest != maps_.end()) rest->modes |= u.map.modes;
        else maps_.insert(maps_.begin() + static_cast<std::ptrdiff_t>(std::min(u.at, maps_.size())), std::move(u.map));
    }
    std::erase_if(replaced_, [&](const Replaced& r) { return r.now == owner || r.was == owner; });
    index();
    return unused(std::move(fns));
}

void Keymaps::index() {
    for (int m = 0; m < 5; ++m) first_[m][0] = first_[m][1] = 0, other_[m] = false;
    contexts_ = 0;
    for (const Map& map : maps_) {
        if (!map.context.empty()) {  // (looked at only where its context has the keyboard)
            ++contexts_;
            continue;
        }
        const MapKey& k = map.lhs.front();
        for (int m = 0; m < 5; ++m) {
            if (!(map.modes & (1u << m))) continue;
            if (k.kind == MapKey::kChar && k.mods == 0 && k.ch < 128) first_[m][k.ch >> 6] |= 1ull << (k.ch & 63);
            else other_[m] = true;
        }
    }
}

Keymaps::Match Keymaps::match(u8 mode, std::span<const MapKey> typed, const Map** exact, u64 buf, std::string_view context) const {
    bool is = false, more = false, own = false;
    for (const Map& m : maps_) {
        if (m.context != context || (context.empty() && !(m.modes & mode)) || m.lhs.size() < typed.size() || (m.buf && m.buf != buf)) continue;
        if (!std::equal(typed.begin(), typed.end(), m.lhs.begin())) continue;
        if (m.lhs.size() == typed.size()) {
            is = true;
            if (exact && (!own || m.buf)) *exact = &m, own = m.buf != 0;  // (the buffer's own over everyone's)
        } else {
            more = true;
        }
    }
    return is ? (more ? kBoth : kExact) : more ? kPrefix : kNone;
}

}  // namespace blit
