// CBOR read and written (cbor.hpp).
#include "cbor.hpp"

#include <algorithm>
#include <limits>

namespace blit {

namespace {

constexpr int kDeepest = 16;
constexpr u8 kBreak = 0xFF;

void head(std::string& out, u8 major, u64 n) {
    const u8 m = static_cast<u8>(major << 5);
    int bytes = 0;
    if (n < 24) out += static_cast<char>(m | n);
    else if (n <= 0xFF) out += static_cast<char>(m | 24), bytes = 1;
    else if (n <= 0xFFFF) out += static_cast<char>(m | 25), bytes = 2;
    else if (n <= 0xFFFFFFFF) out += static_cast<char>(m | 26), bytes = 4;
    else out += static_cast<char>(m | 27), bytes = 8;
    for (int i = bytes; i-- > 0;) out += static_cast<char>(n >> (8 * i) & 0xFF);
}

struct Reader {
    std::string_view in;

    bool byte(u8* b) {
        if (in.empty()) return false;
        *b = static_cast<u8>(in.front());
        in.remove_prefix(1);
        return true;
    }
    // A head's number (open: its length is not said, a break ends it).
    bool number(u8 low, u64* n, bool* open) {
        *open = false;
        if (low < 24) return *n = low, true;
        if (low == 31) return *n = 0, *open = true, true;
        if (low > 27) return false;
        const size_t bytes = size_t{1} << (low - 24);
        if (in.size() < bytes) return false;
        *n = 0;
        for (size_t i = 0; i < bytes; ++i) *n = *n << 8 | static_cast<u8>(in[i]);
        in.remove_prefix(bytes);
        return true;
    }
    bool ended() {  // (a break next: taken)
        if (in.empty() || static_cast<u8>(in.front()) != kBreak) return false;
        in.remove_prefix(1);
        return true;
    }
    bool string(u64 n, bool open, u8 major, std::string* out) {
        if (!open) {
            if (n > in.size()) return false;
            out->append(in.substr(0, n));
            in.remove_prefix(n);
            return true;
        }
        while (!ended()) {
            u8 b = 0;
            if (!byte(&b) || b >> 5 != major || !number(b & 31, &n, &open) || open || n > in.size()) return false;
            out->append(in.substr(0, n));
            in.remove_prefix(n);
        }
        return true;
    }
    bool value(Cbor* out, int deep) {
        u8 b = 0;
        if (deep > kDeepest || !byte(&b)) return false;
        const u8 major = b >> 5, low = b & 31;
        u64 n = 0;
        bool open = false;
        if (!number(low, &n, &open)) return false;
        const i64 most = std::numeric_limits<i64>::max();
        const i64 v = n > static_cast<u64>(most) ? most : static_cast<i64>(n);
        switch (major) {
            case 0:
            case 1:
                out->kind = Cbor::kInt;
                out->number = major == 0 ? v : -1 - v;
                return !open;
            case 2:
            case 3:
                out->kind = major == 2 ? Cbor::kBytes : Cbor::kText;
                return string(n, open, major, &out->text);
            case 4:
                out->kind = Cbor::kArray;
                for (u64 i = 0; open ? !ended() : i < n; ++i)
                    if (!value(&out->items.emplace_back(), deep + 1)) return false;
                return true;
            case 5:
                out->kind = Cbor::kMap;
                for (u64 i = 0; open ? !ended() : i < n; ++i) {
                    Cbor key, of;
                    if (!value(&key, deep + 1) || !value(&of, deep + 1)) return false;
                    if (key.kind == Cbor::kText) out->keys.push_back(std::move(key.text)), out->items.push_back(std::move(of));
                }
                return true;
            case 6: return !open && value(out, deep + 1);  // (a tag: what it is on)
            default:
                if (open) return false;  // (a break where none is due)
                out->kind = low == 20 || low == 21 ? Cbor::kBool : low == 22 || low == 23 ? Cbor::kNull : Cbor::kOther;
                out->number = low == 21;
                return true;
        }
    }
};

}  // namespace

const Cbor* Cbor::find(std::string_view key) const {
    const auto at = std::ranges::find(keys, key);
    return at == keys.end() ? nullptr : &items[static_cast<size_t>(at - keys.begin())];
}

i64 Cbor::num(std::string_view key, i64 otherwise) const {
    const Cbor* const v = find(key);
    return v && v->kind == kInt ? v->number : otherwise;
}

bool Cbor::yes(std::string_view key) const {
    const Cbor* const v = find(key);
    return v && v->kind == kBool && v->number;
}

std::string Cbor::str(std::string_view key) const {
    const Cbor* const v = find(key);
    return v ? v->text : std::string();
}

bool cbor_read(std::string_view* in, Cbor* out) {
    Reader r{*in};
    *out = {};
    if (!r.value(out, 0)) return *out = {}, false;
    *in = r.in;
    return true;
}

void cbor_int(std::string& out, i64 v) {
    if (v < 0) head(out, 1, static_cast<u64>(-1 - v));
    else head(out, 0, static_cast<u64>(v));
}
void cbor_text(std::string& out, std::string_view s) { head(out, 3, s.size()), out += s; }
void cbor_bytes(std::string& out, std::string_view s) { head(out, 2, s.size()), out += s; }
void cbor_bool(std::string& out, bool v) { out += static_cast<char>(v ? 0xF5 : 0xF4); }
void cbor_map(std::string& out, size_t members) { head(out, 5, members); }

}  // namespace blit
