#include "proton.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <unordered_map>
#include <vector>

#include "json.hpp"
#include "profile.hpp"
#include "profread.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kMetadata = "__proton_launch_metadata";  // (kernels Proton ran itself, to work out a launch's metrics)
bool is_metadata(std::string_view name) { return name == kMetadata || (name.starts_with(kMetadata) && name[kMetadata.size()] == ':'); }

// ---------------------------------------------------------------- MessagePack

class Unpack {
public:
    explicit Unpack(std::string_view b) : b_(b) {}
    bool read(std::string* out) { return value(out, 0) && at_ == b_.size(); }

private:
    bool take(size_t n, std::string_view* s) {
        if (n > b_.size() - at_) return false;
        *s = b_.substr(at_, n);
        at_ += n;
        return true;
    }
    bool number(size_t n, u64* v) {
        std::string_view s;
        if (!take(n, &s)) return false;
        *v = 0;
        for (const char c : s) *v = *v << 8 | static_cast<u8>(c);
        return true;
    }
    static void real(std::string* out, double d) {
        if (!std::isfinite(d)) return void(*out += "null");
        char b[40];
        std::snprintf(b, sizeof b, "%.17g", d);
        *out += b;
    }
    bool text(std::string* out, u64 n) {
        std::string_view s;
        if (!take(n, &s)) return false;
        json::quote(*out, s);
        return true;
    }
    bool items(std::string* out, u64 n, bool map, int deep) {
        if (deep > 600 || n > b_.size()) return false;
        *out += map ? '{' : '[';
        for (u64 i = 0; i < n; ++i) {
            if (i) *out += ',';
            if (map) {
                const size_t was = out->size();
                if (!value(out, deep + 1) || (*out)[was] != '"') return false;  // (a key that is not text: no JSON has it)
                *out += ':';
            }
            if (!value(out, deep + 1)) return false;
        }
        *out += map ? '}' : ']';
        return true;
    }
    bool value(std::string* out, int deep) {
        u64 t = 0, n = 0;
        if (!number(1, &t)) return false;
        if (t < 0x80) return *out += std::to_string(t), true;
        if (t < 0x90) return items(out, t & 15, true, deep);
        if (t < 0xa0) return items(out, t & 15, false, deep);
        if (t < 0xc0) return text(out, t & 31);
        if (t >= 0xe0) return *out += std::to_string(static_cast<int>(t) - 256), true;
        switch (t) {
            case 0xc0: return *out += "null", true;
            case 0xc2: return *out += "false", true;
            case 0xc3: return *out += "true", true;
            case 0xca: return number(4, &n) && (real(out, static_cast<double>(std::bit_cast<float>(static_cast<u32>(n)))), true);
            case 0xcb: return number(8, &n) && (real(out, std::bit_cast<double>(n)), true);
            case 0xcc: case 0xcd: case 0xce: case 0xcf: return number(size_t{1} << (t - 0xcc), &n) && (*out += std::to_string(n), true);
            case 0xd0: return number(1, &n) && (*out += std::to_string(static_cast<int>(static_cast<signed char>(n))), true);
            case 0xd1: return number(2, &n) && (*out += std::to_string(static_cast<int>(static_cast<short>(n))), true);
            case 0xd2: return number(4, &n) && (*out += std::to_string(static_cast<int>(n)), true);
            case 0xd3: return number(8, &n) && (*out += std::to_string(static_cast<i64>(n)), true);
            case 0xc4: case 0xd9: return number(1, &n) && text(out, n);
            case 0xc5: case 0xda: return number(2, &n) && text(out, n);
            case 0xc6: case 0xdb: return number(4, &n) && text(out, n);
            case 0xdc: return number(2, &n) && items(out, n, false, deep);
            case 0xdd: return number(4, &n) && items(out, n, false, deep);
            case 0xde: return number(2, &n) && items(out, n, true, deep);
            case 0xdf: return number(4, &n) && items(out, n, true, deep);
            default: return false;  // (an extension's: Proton writes none)
        }
    }
    std::string_view b_;
    size_t at_ = 0;
};

// ---------------------------------------------------------------- the frames

struct Frame {
    std::string_view name, file;
    u32 line = 0;
    bool kernel = false;  // (one with no place is looked for in Triton's cache)
};

// "/x/add.py:28@add" apart; any other name is a scope's or a kernel's.
Frame frame_of(std::string_view name) {
    const size_t at = name.rfind('@'), colon = at == std::string_view::npos ? at : name.rfind(':', at);
    if (colon == std::string_view::npos || colon == 0 || colon + 1 == at) return {name, {}};
    u32 line = 0;
    for (const char c : name.substr(colon + 1, at - colon - 1)) {
        if (!std::isdigit(static_cast<unsigned char>(c)) || line > 100'000'000) return {name, {}};
        line = line * 10 + static_cast<u32>(c - '0');
    }
    const std::string_view fn = name.substr(at + 1);
    return {fn.empty() ? name : fn, name.substr(0, colon), line};
}

// What is measured, the finest first.
struct Measure {
    std::string_view metric, kind, unit;
    bool inclusive;  // (a scope's holds what the scopes in it have)
};
constexpr Measure kMeasures[] = {
    {"num_samples", "gpusamples", "samples", false},
    {"cycles", "gpucycles", "cycles", false},
    {"time (ns)", "gpu", "ns", false},
    {"cpu_time (ns)", "time", "ns", true},
};
constexpr const Measure& kTime = kMeasures[2];

class Reader {
public:
    Reader(const std::map<std::string, std::pair<std::string, u32>>& kernels, Profile* p) : kernels_(kernels), p_(*p) {}

    bool tree(const json::Value& root, std::string* why) {
        const json::Value top = root.at(0);
        for (const Measure& m : kMeasures)
            if (!m_ && any(top, m.metric)) m_ = &m;
        if (!m_) return *why = "nothing measured in it (Proton found no GPU to profile, or no kernel ran while it did)", false;
        if (const std::string_view name = top["frame"]["name"].str(); !name.empty() && name != "ROOT") stack_.push_back(frame_of(name));
        for (const json::Value c : top["children"]) node(c, std::string_view(m_->kind) == "time" ? "CPU" : "GPU");
        return finish(why);
    }

    bool trace(const json::Value& root, std::string* why) {
        m_ = &kTime;
        std::unordered_map<i64, std::string> lanes;
        for (const json::Value e : root["traceEvents"])
            if (e["name"].str() == "thread_name") lanes[e["tid"].integer()] = e["args"]["name"].str();
        double t0 = INFINITY, t1 = -INFINITY;
        for (const json::Value e : root["traceEvents"]) {
            if (e["cat"].str() != "kernel" || e["ph"].str() != "X") continue;
            stack_.clear();
            bool own = true;
            for (const json::Value f : e["args"]["call_stack"]) {
                if (is_metadata(f.str())) own = false;
                if (f.str() != "ROOT") stack_.push_back(frame_of(f.str()));
            }
            if (!own) continue;
            if (stack_.empty()) stack_.push_back(frame_of(e["name"].str()));
            const i64 tid = e["tid"].integer();
            const auto lane = lanes.find(tid);
            const double ts = e["ts"].number() * 1e-6, dur = e["dur"].number();
            t0 = std::min(t0, ts), t1 = std::max(t1, ts + dur * 1e-6);
            stack_.back().kernel = true;
            add(static_cast<u64>(std::llround(std::max(0.0, dur) * 1e3)), 1, lane == lanes.end() ? "GPU" : lane->second, ts);
        }
        if (t1 > t0) seconds_ = t1 - t0;
        return finish(why);
    }

private:
    static bool any(const json::Value& n, std::string_view metric) {
        if (is_metadata(n["frame"]["name"].str())) return false;
        if (n["metrics"][metric].number() > 0) return true;
        for (const json::Value c : n["children"])
            if (any(c, metric)) return true;
        return false;
    }
    // What the scopes right under a node have of an inclusive measure.
    double under(const json::Value& n) const {
        double sum = 0;
        for (const json::Value c : n["children"]) {
            const double own = c["metrics"][m_->metric].number();
            sum += own > 0 ? own : under(c);
        }
        return sum;
    }

    void node(const json::Value& n, const std::string& above) {
        const std::string_view name = n["frame"]["name"].str();
        if (is_metadata(name)) return;
        const json::Value of = n["metrics"];
        std::string lane = above;
        if (const std::string_view type = of["device_type"].str(); !type.empty())
            lane = (std::ranges::all_of(type, [](char c) { return c >= '0' && c <= '9'; }) ? std::string("GPU") : std::string(type)) + " " + std::string(of["device_id"].str());
        kernel_ns_ += of[kTime.metric].number();
        // (A kernel's own lines are under its name, each with that name again: they stand in its place.)
        Frame f = frame_of(name);
        f.kernel = of[kTime.metric].exists() || of["num_samples"].exists();
        const bool again = !f.file.empty() && !stack_.empty() && stack_.back().file.empty() && stack_.back().name == f.name;
        const Frame was = again ? stack_.back() : Frame{};
        if (again) stack_.back() = f;
        else stack_.push_back(f);
        double w = of[m_->metric].number();
        if (m_->inclusive && w > 0) w -= under(n);
        if (w >= 1) {
            add(static_cast<u64>(std::llround(w)), std::max<i64>(1, of["count"].integer(1)), lane, -1);
            if (m_->metric == "num_samples") stalls(of, static_cast<u64>(std::llround(w)));
        }
        for (const json::Value c : n["children"]) node(c, lane);
        if (again) stack_.back() = was;
        else stack_.pop_back();
    }

    // Why the samples of a line stood still, for the code's tab (K on an instruction of that line).
    void stalls(const json::Value& of, u64 samples) {
        const Frame& f = stack_.back();
        if (f.file.empty()) return;
        InsnSamples& s = (*isa_)[std::string(f.file)][f.line][""];
        s.samples += samples;
        for (const json::Value m : of) {
            constexpr std::string_view kStalled = "stalled_";
            if (m.key().starts_with(kStalled) && m.number() > 0) s.stalls[std::string(m.key().substr(kStalled.size()))] += static_cast<u64>(m.number());
        }
    }

    // What was measured at the stack as it is, its last frame the innermost.
    void add(u64 weight, i64 count, const std::string& lane, double time) {
        frames_.clear();
        for (size_t i = stack_.size(); i-- > 0;) {
            const Frame& f = stack_[i];
            Profile::Frame to{f.name, f.file, f.file, f.line};
            if (f.kernel && f.file.empty()) {
                const auto k = kernels_.find(std::string(f.name.ends_with(".kd") ? f.name.substr(0, f.name.size() - 3) : f.name));
                if (k != kernels_.end()) to.module = to.file = k->second.first, to.line = k->second.second;
            }
            frames_.push_back(to);
        }
        const u64 id = lanes_.try_emplace(lane, lanes_.size() + 1).first->second;
        p_.add(frames_, weight, id, lane, time);
        launches_ += static_cast<u64>(count);
        // (How often it ran, at its definition and at the line that launched it.)
        for (size_t i = 0; m_ == &kTime && i < frames_.size() && i < 2; ++i)
            if (const Profile::Frame& f = frames_[i]; !f.file.empty() && f.line) p_.lines[std::string(f.file)][f.line].hits += static_cast<u64>(count);
    }

    bool finish(std::string* why) {
        if (!p_.samples) return *why = "no kernel ran while Proton was recording", false;
        p_.kind = m_->kind;
        p_.unit = m_->unit;
        p_.backend = "Proton";
        p_.samples = m_->kind == "gpusamples" ? p_.weight : launches_;
        p_.seconds = seconds_ > 0 ? seconds_ : m_->unit == "ns" ? static_cast<double>(p_.weight) * 1e-9 : kernel_ns_ * 1e-9;
        if (!isa_->empty()) p_.isa = std::move(isa_);
        bool placed = false;
        p_.own_said = true;
        for (size_t i = 1; i < p_.funcs.size(); ++i) {
            // (A scope and a kernel are the program's own, wherever they are from.)
            ProfileFunc& f = p_.funcs[i];
            f.own = f.file.empty() || !python_library(f.file);
            placed |= !f.file.empty();
        }
        if (!placed) p_.note = "no source lines in it: Triton's cache here has none of its kernels; proton.start(..., context=\"python\") keeps the Python that launched them";
        return true;
    }

    const std::map<std::string, std::pair<std::string, u32>>& kernels_;
    Profile& p_;
    const Measure* m_ = nullptr;
    std::vector<Frame> stack_;
    std::vector<Profile::Frame> frames_;
    std::map<std::string, u64> lanes_;
    std::shared_ptr<IsaSamples> isa_ = std::make_shared<IsaSamples>();
    u64 launches_ = 0;
    double seconds_ = 0, kernel_ns_ = 0;
};

std::string_view after(std::string_view t, char open) {
    t = str_trim(t, " \t\r\n");
    return t.starts_with(open) ? str_trim(t.substr(1), " \t\r\n") : std::string_view();
}

bool is_msgpack(std::string_view b) {
    return b.size() > 8 && static_cast<u8>(b[0]) > 0x90 && static_cast<u8>(b[0]) < 0xa0 && static_cast<u8>(b[1]) == 0x83 && b.substr(2, 6) == "\xa5" "frame";
}

}  // namespace

std::string msgpack_json(std::string_view bytes) {
    std::string out;
    return Unpack(bytes).read(&out) ? out : std::string();
}

bool proton_profile(std::string_view b) {
    if (is_msgpack(b)) return true;
    // A list whose first is a node of the tree: its frame, its metrics and its children, in any order.
    if (const std::string_view first = after(after(b.substr(0, 256), '['), '{'); !first.empty())
        return first.starts_with("\"children\"") || first.starts_with("\"frame\"") || first.starts_with("\"metrics\"");
    return !after(b.substr(0, 256), '{').empty() && b.find("\"traceEvents\"") != std::string_view::npos && b.find("\"call_stack\"") != std::string_view::npos;
}

bool parse_proton(std::string bytes, const std::map<std::string, std::pair<std::string, u32>>& kernels, Profile* out, std::string* why) {
    if (is_msgpack(bytes) && (bytes = msgpack_json(bytes)).empty()) return *why = "its MessagePack is cut short", false;
    json::Doc doc;
    if (!doc.parse(std::move(bytes))) return *why = "not JSON at " + doc.error_where(), false;
    const json::Value root = doc.root();
    Reader r(kernels, out);
    if (root.is_array()) return r.tree(root, why);
    if (root["traceEvents"].is_array()) return r.trace(root, why);
    return *why = "not Proton's", false;
}

}  // namespace blit
