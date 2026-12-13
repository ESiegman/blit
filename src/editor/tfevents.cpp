#include "tfevents.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>

namespace blit {

namespace {

// Protobuf's wire format, as far as an Event needs.
struct Wire {
    std::string_view s;
    size_t at = 0;
    bool ok = true;
    bool done() const { return !ok || at >= s.size(); }
    u64 varint() {
        u64 v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (at >= s.size()) return ok = false, 0;
            const u8 b = static_cast<u8>(s[at++]);
            v |= static_cast<u64>(b & 0x7f) << shift;
            if (!(b & 0x80)) return v;
        }
        return ok = false, 0;
    }
    template <class T>
    T fixed() {
        T v{};
        if (at + sizeof v > s.size()) return ok = false, v;
        std::memcpy(&v, s.data() + at, sizeof v);
        at += sizeof v;
        return v;
    }
    std::string_view bytes() {
        const u64 n = varint();
        if (!ok || n > s.size() - at) return ok = false, std::string_view();
        const std::string_view out = s.substr(at, n);
        at += n;
        return out;
    }
    void skip(u32 type) {
        switch (type) {
            case 0: varint(); break;
            case 1: fixed<u64>(); break;
            case 2: bytes(); break;
            case 5: fixed<u32>(); break;
            default: ok = false;
        }
    }
};

// A TensorProto that is one number: its float or double (val fields, or
// its content's bytes), by its dtype (1 float, 2 double; 19 half is left).
bool tensor_value(std::string_view t, double* v) {
    Wire w{t};
    u64 dtype = 0;
    bool got = false;
    while (!w.done()) {
        const u64 key = w.varint();
        const u32 field = static_cast<u32>(key >> 3), type = static_cast<u32>(key & 7);
        if (field == 1 && type == 0) dtype = w.varint();
        else if (field == 4 && type == 2) {  // tensor_content
            const std::string_view c = w.bytes();
            if (c.size() == 4) {
                float f;
                std::memcpy(&f, c.data(), 4);
                *v = f, got = true;
            } else if (c.size() == 8) {
                double d;
                std::memcpy(&d, c.data(), 8);
                *v = d, got = true;
            }
        } else if (field == 5 && type == 2) {  // float_val, packed
            const std::string_view c = w.bytes();
            if (c.size() >= 4) {
                float f;
                std::memcpy(&f, c.data(), 4);
                *v = f, got = true;
            }
        } else if (field == 5 && type == 5) {
            *v = w.fixed<float>(), got = true;
        } else if (field == 6 && type == 2) {  // double_val, packed
            const std::string_view c = w.bytes();
            if (c.size() >= 8) {
                double d;
                std::memcpy(&d, c.data(), 8);
                *v = d, got = true;
            }
        } else if (field == 6 && type == 1) {
            *v = w.fixed<double>(), got = true;
        } else {
            w.skip(type);
        }
    }
    return got && w.ok && (dtype == 0 || dtype == 1 || dtype == 2);
}

// An Event: its time and step, and its summary's scalar values.
void event(std::string_view e, std::vector<TfScalar>* out) {
    Wire w{e};
    double wall = 0;
    i64 step = 0;
    std::vector<std::string_view> summaries;
    while (!w.done()) {
        const u64 key = w.varint();
        const u32 field = static_cast<u32>(key >> 3), type = static_cast<u32>(key & 7);
        if (field == 1 && type == 1) wall = w.fixed<double>();
        else if (field == 2 && type == 0) step = static_cast<i64>(w.varint());
        else if (field == 5 && type == 2) summaries.push_back(w.bytes());
        else w.skip(type);
    }
    for (const std::string_view s : summaries) {
        Wire sw{s};
        while (!sw.done()) {
            const u64 key = sw.varint();
            if ((key >> 3) != 1 || (key & 7) != 2) {
                sw.skip(static_cast<u32>(key & 7));
                continue;
            }
            Wire vw{sw.bytes()};
            TfScalar x;
            x.wall = wall, x.step = step;
            bool got = false;
            while (!vw.done()) {
                const u64 k = vw.varint();
                const u32 field = static_cast<u32>(k >> 3), type = static_cast<u32>(k & 7);
                if (field == 1 && type == 2) x.tag = std::string(vw.bytes());
                else if (field == 2 && type == 5) x.value = vw.fixed<float>(), got = true;
                else if (field == 8 && type == 2) got = tensor_value(vw.bytes(), &x.value) || got;
                else vw.skip(type);
            }
            if (got && vw.ok && !x.tag.empty()) out->push_back(std::move(x));
        }
    }
}

std::string csv_field(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string out = "\"";
    for (const char c : s) out += c == '"' ? std::string("\"\"") : std::string(1, c);
    return out + "\"";
}

}  // namespace

bool tf_scalars(std::string_view bytes, std::vector<TfScalar>* out, std::string* why) {
    // A record: its length (8 bytes), the length's CRC (4), the data, its CRC (4).
    for (size_t at = 0; at < bytes.size();) {
        if (bytes.size() - at < 12) break;  // (cut short: still being written)
        u64 n;
        std::memcpy(&n, bytes.data() + at, 8);
        if (n > bytes.size()) {
            if (at == 0) return *why = "not TensorBoard's events (TFRecords)", false;
            break;
        }
        if (bytes.size() - at - 12 < n + 4) break;
        event(bytes.substr(at + 12, n), out);
        at += 12 + n + 4;
    }
    return true;
}

std::string tf_table_csv(const std::vector<TfRun>& runs) {
    std::vector<std::string> columns;
    std::map<std::string, size_t> column_of;
    std::map<i64, std::vector<std::string>> rows;
    for (const TfRun& r : runs)
        for (const TfScalar& x : r.scalars) {
            const std::string name = runs.size() == 1 ? x.tag : r.name + "/" + x.tag;
            auto [it, fresh] = column_of.try_emplace(name, columns.size());
            if (fresh) columns.push_back(name);
            std::vector<std::string>& row = rows[x.step];
            if (row.size() <= it->second) row.resize(it->second + 1);
            char b[40];
            std::snprintf(b, sizeof b, "%.9g", x.value);
            row[it->second] = b;
        }
    std::string out = "step";
    for (const std::string& c : columns) out += "," + csv_field(c);
    out += "\n";
    for (const auto& [step, row] : rows) {
        out += std::to_string(step);
        for (size_t i = 0; i < columns.size(); ++i) out += "," + (i < row.size() ? row[i] : std::string());
        out += "\n";
    }
    return out;
}

}  // namespace blit
