#include "msgtree.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kProblems = 1000;
constexpr size_t kMostOpened = 20'000;  // open_all's lines
constexpr size_t kValueWide = 160;      // a value's bytes on its line
constexpr size_t kBriefWide = 72;
constexpr size_t kBytesShown = 4096;    // a run of bytes kept as hex

constexpr MsgFormat kFormats[] = {
    {"cbor", "CBOR", ".cbor ", "", msg_cbor_fits, msg_cbor_read},
    {"msgpack", "MessagePack", ".msgpack .msgpk .mpack .mpk ", "", msg_pack_fits, msg_pack_read},
    {"protobuf", "Protocol Buffers", ".pb .binpb .protobin .pbbin ", "", msg_proto_fits, msg_proto_read},
    {"protobuf-stream", "Protocol Buffers, each message after its length", ".pbs .pbstream .delimpb ", "", msg_proto_stream_fits, msg_proto_stream_read},
    {"proto", "Protocol Buffers by a .proto", "", ".proto", nullptr, msg_proto_read},
    {"proto-stream", "Protocol Buffers by a .proto, each message after its length", "", ".proto", nullptr, msg_proto_stream_read},
    {"kaitai", "Kaitai Struct", "", ".ksy", nullptr, msg_ksy_read},
};

std::string grouped(u64 n) {
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3;) s.insert(i -= 3, ",");
    return s;
}
std::string count_of(u64 n, const char* one, const char* many) { return grouped(n) + " " + (n == 1 ? one : many); }
std::string bytes_of(u64 n) { return count_of(n, "byte", "bytes"); }

// Whether a value is written as JSON writes it.
bool json_scalar(std::string_view v) {
    if (v == "true" || v == "false" || v == "null") return true;
    if (v.starts_with('-')) v.remove_prefix(1);
    const size_t whole = std::min(v.find_first_not_of("0123456789"), v.size());
    if (!whole || (whole > 1 && v[0] == '0')) return false;
    v.remove_prefix(whole);
    if (v.starts_with('.')) {
        const size_t part = std::min(v.find_first_not_of("0123456789", 1), v.size());
        if (part == 1) return false;
        v.remove_prefix(part);
    }
    if (v.starts_with('e')) {
        v.remove_prefix(v.size() > 1 && (v[1] == '-' || v[1] == '+') ? 2 : 1);
        return !v.empty() && v.find_first_not_of("0123456789") == std::string_view::npos;
    }
    return v.empty();
}

// At most `most` bytes of a value, whole characters, a … where it was cut.
std::string cut(std::string_view s, size_t most, bool quoted) {
    if (s.size() <= most) return std::string(s);
    while (most && (static_cast<u8>(s[most]) & 0xC0) == 0x80) --most;
    // (not in the middle of an escape)
    if (quoted)
        for (size_t i = 0; i < most; ++i)
            if (s[i] == '\\') {
                const size_t n = i + 1 < s.size() && s[i + 1] == 'u' ? 6 : 2;
                if (i + n > most) most = i;
                i += n - 1;
            }
    return std::string(s.substr(0, most)) + "\xE2\x80\xA6" + (quoted ? "\"" : "");
}

}  // namespace

std::span<const MsgFormat> msg_formats() { return kFormats; }

const MsgFormat* msg_format(std::string_view id) {
    for (const MsgFormat& f : kFormats)
        if (f.id == id) return &f;
    return nullptr;
}

const MsgFormat* msg_guess(std::string_view path, std::string_view bytes) {
    const std::string name = str_lower(path_base(path));
    const size_t dot = name.rfind('.');
    const std::string ending = dot == std::string::npos ? std::string() : name.substr(dot) + " ";
    const MsgFormat *named = nullptr, *best = nullptr;
    int most = 0;
    for (const MsgFormat& f : kFormats) {
        if (!f.fits) continue;
        if (!named && !ending.empty() && f.endings.find(ending) != std::string_view::npos) named = &f;
        const int n = f.fits(bytes);
        if (n > most) most = n, best = &f;
    }
    // (Its name says Protocol Buffers, its bytes that each message is after its length.)
    if (named && named->id == "protobuf" && best && best->id == "protobuf-stream") return best;
    return named ? named : best;
}

bool msg_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop) {
    out->size = ask.bytes->size();
    out->from = out->to = std::min<u64>(ask.from, out->size);
    if (out->from == out->size) return *why = out->size ? "There is nothing after that byte" : "The file is empty", false;
    if (!ask.format->read(ask, out, why, stop)) return false;
    if (stop.stop_requested()) return *why = "Stopped", false;
    return !out->nodes.empty();
}

std::span<const std::string_view> msg_readings(u8 reads) {
    static constexpr std::string_view kVarint[] = {"whole number", "sint (zigzag)", "bool"};
    static constexpr std::string_view kFixed32[] = {"float", "whole number", "signed whole number"};
    static constexpr std::string_view kFixed64[] = {"double", "whole number", "signed whole number"};
    static constexpr std::string_view kLength[] = {"message", "text", "bytes", "packed varints", "packed 32-bit numbers", "packed 64-bit numbers"};
    static constexpr std::string_view kCbor[] = {"bytes", "text", "CBOR"};
    static constexpr std::string_view kMsgpack[] = {"bytes", "text", "MessagePack"};
    switch (reads) {
        case kReadVarint: return kVarint;
        case kReadFixed32: return kFixed32;
        case kReadFixed64: return kFixed64;
        case kReadLength: return kLength;
        case kReadCbor: return kCbor;
        case kReadMsgpack: return kMsgpack;
        default: return {};
    }
}

// ---------------------------------------------------------------- the tree

u32 MsgTree::add(u32 parent, std::string name, u64 at) {
    if (nodes.size() >= kMost) {
        // (One of no tree, for what is still being read to write in.)
        full = true;
        if (nodes.size() == kMost) nodes.emplace_back();
        return kMost;
    }
    const u32 n = static_cast<u32>(nodes.size());
    MsgNode& x = nodes.emplace_back();
    x.name = std::move(name);
    x.at = at;
    if (parent != MsgNode::kNone) attach(parent, n);
    return n;
}

void MsgTree::attach(u32 parent, u32 node) {
    if (node >= kMost) return;
    MsgNode& p = nodes[parent];
    if (p.last == MsgNode::kNone) p.first = node;
    else nodes[p.last].next = node;
    p.last = node;
    ++p.count;
    nodes[node].parent = parent;
}

void MsgTree::bad(u32 node, u64 at, std::string text) {
    if (node < nodes.size()) nodes[node].bad = true;
    if (problems.size() < kProblems) problems.push_back({node, at, std::move(text)});
}

void MsgTree::stop(u32 node, u64 at, std::string text) {
    if (problems.size() == kProblems) problems.pop_back();
    bad(node, at, std::move(text));
    stopped = static_cast<u32>(problems.size() - 1);
}

std::string MsgTree::path(u32 node) const {
    std::vector<std::string> parts;
    for (u32 n = node; n < nodes.size() && nodes[n].parent != MsgNode::kNone; n = nodes[n].parent) {
        std::string name = nodes[n].name;
        // (One of several of a name: which.)
        u32 same = 0, which = 0;
        if (nodes[nodes[n].parent].kind == MsgNode::kMap)
            for (u32 s = nodes[nodes[n].parent].first; s != MsgNode::kNone && same < 100'000; s = nodes[s].next) {
                if (s == n) which = same;
                same += nodes[s].name == name;
            }
        if (same > 1) name += "[" + std::to_string(which) + "]";
        parts.push_back(std::move(name));
    }
    std::string out;
    for (size_t i = parts.size(); i-- > 0;) out += (out.empty() || parts[i].starts_with('[') ? "" : ".") + parts[i];
    return out;
}

std::string MsgTree::json(u32 node) const {
    std::string out;
    auto put = [&](auto&& self, u32 n, int deep) -> void {
        const MsgNode& x = nodes[n];
        if (x.kind == MsgNode::kValue) {
            if (x.quoted || (!x.word && json_scalar(x.value))) out += x.value;
            else json::quote(out, x.value);
            return;
        }
        if (deep > 200) return void(out += "null");
        if (x.kind == MsgNode::kList) {
            out += '[';
            for (u32 c = x.first; c != MsgNode::kNone; c = nodes[c].next) {
                if (c != x.first) out += ',';
                self(self, c, deep + 1);
            }
            out += ']';
            return;
        }
        // (Several of a name are a list of them, where the first one is.)
        std::unordered_map<std::string_view, std::vector<u32>> of;
        for (u32 c = x.first; c != MsgNode::kNone; c = nodes[c].next)
            if (!nodes[c].later) of[nodes[c].name].push_back(c);
        out += '{';
        bool first = true;
        for (u32 c = x.first; c != MsgNode::kNone; c = nodes[c].next) {
            const auto it = of.find(nodes[c].name);
            if (it == of.end() || it->second.front() != c) continue;
            if (!first) out += ',';
            first = false;
            json::quote(out, nodes[c].name);
            out += ':';
            if (it->second.size() > 1) out += '[';
            for (size_t i = 0; i < it->second.size(); ++i) {
                if (i) out += ',';
                self(self, it->second[i], deep + 1);
            }
            if (it->second.size() > 1) out += ']';
        }
        out += '}';
    };
    if (node < nodes.size()) put(put, node, 0);
    return out;
}

u32 MsgTree::at_byte(u64 byte) const {
    u32 best = MsgNode::kNone;
    for (u32 i = 0; i < std::min<size_t>(nodes.size(), kMost); ++i) {
        const MsgNode& n = nodes[i];
        if (n.later || byte < n.at || byte - n.at >= n.len) continue;
        // (A child has its parent's bytes and a higher number; what is inside
        // an unpacked run has all of the run's, and is not told apart by them.)
        if (best == MsgNode::kNone || n.len < nodes[best].len || (n.len == nodes[best].len && !n.inside)) best = i;
    }
    return best;
}

// ---------------------------------------------------------------- values in words

std::string msg_bytes(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(std::min(bytes.size(), kBytesShown) * 3 + 3);
    for (size_t i = 0; i < bytes.size() && i < kBytesShown; ++i) {
        if (i) out += ' ';
        out += kHex[static_cast<u8>(bytes[i]) >> 4];
        out += kHex[static_cast<u8>(bytes[i]) & 15];
    }
    if (bytes.size() > kBytesShown) out += " \xE2\x80\xA6";
    return out;
}

std::string msg_text(std::string_view text) { return json::quoted(text); }

std::string msg_float(double v, bool single) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
    char buf[64];
    const double size = std::fabs(v);
    const auto how = size >= 1e-4 && size < 1e15 ? std::chars_format::fixed : std::chars_format::general;  // (100000.0, not 1e+05)
    const std::to_chars_result r = single ? std::to_chars(buf, buf + sizeof buf, static_cast<float>(v), how) : std::to_chars(buf, buf + sizeof buf, v, how);
    std::string s(buf, r.ptr);
    if (s.find_first_of(".e") == std::string::npos) s += ".0";
    return s;
}

std::string msg_time(i64 seconds, u32 nanos) {
    // (Days to a date: Howard Hinnant's civil_from_days.)
    i64 days = seconds / 86400, left = seconds % 86400;
    if (left < 0) left += 86400, --days;
    if (days < -719'468 || days > 2'932'896) return {};  // (years 0 to 9999)
    const i64 z = days + 719'468, era = z / 146'097, doe = z - era * 146'097;
    const i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146'096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const int day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1), month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9), year = static_cast<int>(yoe + era * 400 + (month <= 2));
    char buf[80];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02d", year, month, day, static_cast<int>(left / 3600), static_cast<int>(left / 60 % 60), static_cast<int>(left % 60));
    std::string s = buf;
    if (nanos && nanos < 1'000'000'000) {
        std::snprintf(buf, sizeof buf, ".%09u", nanos);
        std::string_view f = buf;
        while (f.ends_with('0')) f.remove_suffix(1);
        s += f;
    }
    return s + "Z";
}

std::string msg_value(const MsgNode& n, size_t most) { return cut(n.value, most, n.quoted); }

std::string msg_cut(u64 there, u64 of) {
    if (of == 1) return "cut short: its one byte is missing";
    return "cut short: " + std::to_string(there) + " of its " + std::to_string(of) + " bytes are there";
}

bool msg_printable(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const u8 c = static_cast<u8>(s[i]);
        if (c < 0x80) {
            if ((c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c == 0x7f) return false;
            ++i;
            continue;
        }
        const size_t n = c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        u32 v = c & (0x7Fu >> n);
        for (size_t k = 1; k < n; ++k) {
            const u8 b = static_cast<u8>(s[i + k]);
            if ((b & 0xC0) != 0x80) return false;
            v = v << 6 | (b & 63u);
        }
        if (v < 0xA0 || (n == 3 && (v < 0x800 || (v >= 0xD800 && v < 0xE000))) || (n == 4 && (v < 0x10000 || v > 0x10FFFF))) return false;
        i += n;
    }
    return true;
}

// ---------------------------------------------------------------- the page

MsgPage::MsgPage(std::shared_ptr<MsgTree> tree, std::string title) : tree_(std::move(tree)), title_(std::move(title)) {
    if (!tree_->nodes.empty()) open_.insert(0);
    // (Where it stopped is in view.)
    if (tree_->stopped < tree_->problems.size()) reveal(tree_->problems[tree_->stopped].node);
}

void MsgPage::carry(const MsgPage& was) {
    // (Down both trees at once, each open node by its name and which of that name it is.)
    auto both = [&](auto&& self, u32 a, u32 b) -> void {
        open_.insert(b);
        if (const auto it = was.shown_.find(a); it != was.shown_.end()) shown_[b] = it->second;
        std::unordered_map<std::string, std::vector<u32>> olds;
        for (u32 c = was.tree()[a].first; c != MsgNode::kNone; c = was.tree()[c].next) olds[was.tree()[c].name].push_back(c);
        std::unordered_map<std::string, size_t> met;
        for (u32 c = tree()[b].first; c != MsgNode::kNone; c = tree()[c].next) {
            const auto it = olds.find(tree()[c].name);
            const size_t k = met[tree()[c].name]++;
            if (it != olds.end() && k < it->second.size() && was.open(it->second[k])) self(self, it->second[k], c);
        }
    };
    if (!was.tree().nodes.empty() && !tree().nodes.empty()) both(both, 0, 0);
}

MsgPage::Shown MsgPage::shown(u32 node) const {
    const auto it = shown_.find(node);
    return it == shown_.end() ? Shown{} : it->second;
}

void MsgPage::show_more(u32 node, More where) {
    Shown s = shown(node);
    if (where == kBefore) s.from -= std::min(s.from, kShown);
    if (where == kAfter) s.to += kShown;
    shown_[node] = s;
}

void MsgPage::set_open(u32 node, bool on) {
    if (!on) {
        // (What is under it closes too.)
        std::erase_if(open_, [&](u32 n) {
            while (n != MsgNode::kNone && n != node) n = tree()[n].parent;
            return n == node;
        });
    } else if (tree()[node].kind != MsgNode::kValue) {
        open_.insert(node);
    }
}

void MsgPage::open_all(u32 node) {
    size_t lines = 0;
    std::vector<u32> todo{node};
    for (size_t i = 0; i < todo.size() && lines < kMostOpened; ++i) {
        const u32 n = todo[i];
        if (tree()[n].kind == MsgNode::kValue) continue;
        open_.insert(n);
        lines += std::min(tree()[n].count, shown(n).to - shown(n).from);
        for (u32 c = tree()[n].first; c != MsgNode::kNone; c = tree()[c].next)
            if (tree()[c].kind != MsgNode::kValue && !tree()[c].later) todo.push_back(c);
    }
}

void MsgPage::close_all() { open_ = {0}; }

void MsgPage::reveal(u32 node) {
    if (node >= tree().nodes.size()) return;
    for (u32 n = node; tree()[n].parent != MsgNode::kNone; n = tree()[n].parent) {
        const u32 up = tree()[n].parent;
        open_.insert(up);
        // (It may be past the children shown.)
        u32 k = 0;
        for (u32 c = tree()[up].first; c != n && c != MsgNode::kNone; c = tree()[c].next) ++k;
        if (const Shown s = shown(up); k < s.from || k >= s.to) shown_[up] = {k - std::min(k, kShown / 2), k + kShown / 2};
    }
}

i64 MsgPage::line_of(u32 node) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].node == node && !rows_[i].more) return static_cast<i64>(i);
    return -1;
}

std::string MsgPage::brief(u32 node) const {
    const MsgNode& x = tree()[node];
    const bool map = x.kind == MsgNode::kMap;
    std::string s = map ? "{" : "[";
    u32 n = 0, all = 0;
    for (u32 c = x.first; c != MsgNode::kNone && n < 12; c = tree()[c].next) {
        const MsgNode& k = tree()[c];
        if (k.later) continue;
        std::string v = k.kind == MsgNode::kValue || !k.value.empty() ? cut(k.value, 28, k.quoted) : k.kind == MsgNode::kMap ? "{\xE2\x80\xA6}" : "[\xE2\x80\xA6]";
        if (map) v = k.name + ": " + v;
        if (s.size() + v.size() > kBriefWide) break;
        s += (n ? ", " : "") + v;
        ++n;
    }
    for (u32 c = x.first; c != MsgNode::kNone && all <= n; c = tree()[c].next) all += !tree()[c].later;
    if (all > n) s += n ? ", \xE2\x80\xA6" : "\xE2\x80\xA6";
    return s + (map ? "}" : "]");
}

void MsgPage::row(Text& t, u32 node, u32 depth) {
    const MsgNode& x = tree()[node];
    auto put = [&](std::string_view s, u8 style) {
        if (s.empty()) return;
        t.off.push_back(static_cast<u32>(t.text.size()));
        t.style.push_back(style);
        t.text += s;
    };
    char at[32];
    // (Its first byte; a value worked out from others has none.)
    if (x.len || x.kind != MsgNode::kValue) std::snprintf(at, sizeof at, "%08llx%c ", static_cast<unsigned long long>(x.at), x.inside ? '~' : ' ');
    else std::snprintf(at, sizeof at, "%10s", "");
    put(at, kMsgQuiet);
    const bool group = x.kind != MsgNode::kValue || x.later;
    put(std::string(depth * 2, ' ') + (!group ? "  " : open(node) ? "\xE2\x96\xBE " : "\xE2\x96\xB8 "), kMsgQuiet);
    put(x.name, x.bad ? kMsgBad : kMsgName);
    if (x.kind != MsgNode::kValue) {
        if (!x.value.empty()) put(": " + cut(x.value, kValueWide, x.quoted), kMsgPlain);
        else if (!open(node)) put("  " + brief(node), kMsgPlain);
        put("  " + (x.type.empty() ? "" : x.type + ", ") + count_of(x.count, x.kind == MsgNode::kMap ? "field" : "item", x.kind == MsgNode::kMap ? "fields" : "items"), kMsgQuiet);
    } else {
        if (!x.value.empty()) put(": " + cut(x.value, kValueWide, x.quoted), kMsgPlain);
        if (!x.type.empty()) put("  " + x.type, kMsgQuiet);
    }
    if (x.bad)
        for (const MsgTree::Problem& p : tree().problems)
            if (p.node == node) {
                put("  " + p.text, kMsgBad);
                break;
            }
    t.text += '\n';
    rows_.push_back({node, kNoMore});
}

MsgPage::Text MsgPage::fill() {
    Text t;
    rows_.clear();
    unread_.clear();
    auto line = [&](std::string_view s, u8 style) {
        t.off.push_back(static_cast<u32>(t.text.size()));
        t.style.push_back(style);
        t.text += s;
        t.text += '\n';
        rows_.push_back({MsgNode::kNone, kNoMore});
    };
    const MsgTree& tr = tree();
    line(title_, kMsgName);
    const u64 all = tr.size - tr.from, read = tr.to - tr.from;
    const std::string where = tr.from ? " from " + hex_u64(tr.from) + " on" : "";
    if (tr.stopped < tr.problems.size()) {
        const MsgTree::Problem& p = tr.problems[tr.stopped];
        const std::string in = tr.path(p.node);
        line(read < all ? "Read " + grouped(read) + " of " + bytes_of(all) + where + ", up to " + hex_u64(tr.to) : "All " + bytes_of(all) + where + " read, and it ends too soon", kMsgBad);
        line("Stopped at " + hex_u64(p.at) + (in.empty() ? "" : ", in " + in) + ": " + p.text, kMsgBad);
        // (What went wrong first is often why.)
        const MsgTree::Problem& first = tr.problems.front();
        if (tr.stopped) line("First wrong at " + hex_u64(first.at) + ", in " + tr.path(first.node) + ": " + first.text, kMsgBad);
    } else if (tr.full) {
        line("Read as far as " + hex_u64(tr.to) + ": " + count_of(MsgTree::kMost, "value", "values") + " is the most one tree has", kMsgBad);
        line("The rest can be read from a byte of the hex view on (r)", kMsgBad);
    } else if (!tr.problems.empty()) {
        const MsgTree::Problem& p = tr.problems.front();
        line(count_of(tr.problems.size(), "value", "values") + " could not be read", kMsgBad);
        line("The first at " + hex_u64(p.at) + ", in " + tr.path(p.node) + ": " + p.text, kMsgBad);
    } else if (read < all && tr.elsewhere) {
        line("Its fields in order are the first " + bytes_of(read) + " of " + bytes_of(all) + where + ", up to " + hex_u64(tr.to), kMsgQuiet);
        line("The rest is read where it is, as it is opened", kMsgQuiet);
    } else if (read < all) {
        line("Read " + bytes_of(read) + where + ", to its end at " + hex_u64(tr.to), kMsgQuiet);
        line(all - read == 1 ? "The byte after it is not part of it" : "The " + bytes_of(all - read) + " after it are not part of it", kMsgQuiet);
    } else {
        line("All " + bytes_of(all) + where + " read", kMsgQuiet);
    }
    auto walk = [&](auto&& self, u32 n, u32 depth) -> void {
        row(t, n, depth);
        if (!open(n)) return;
        const Shown s = shown(n);
        auto rest = [&](u32 count, More side) {
            line(std::string(10 + (depth + 1) * 2, ' ') + "\xE2\x80\xA6 " + grouped(count) + (side == kBefore ? " before" : " more") + " (Enter shows them)", kMsgQuiet);
            rows_.back() = {n, side};
        };
        if (s.from && s.from < tr[n].count) rest(s.from, kBefore);
        u32 k = 0;
        for (u32 c = tr[n].first; c != MsgNode::kNone; c = tr[c].next, ++k) {
            if (k < s.from) continue;
            if (k == s.to) {
                rest(tr[n].count - k, kAfter);
                break;
            }
            if (tr[c].later && (unread_.empty() || unread_.back() != n)) unread_.push_back(n);
            self(self, c, depth + 1);
        }
    };
    if (!tr.nodes.empty()) walk(walk, 0, 0);
    return t;
}

}  // namespace blit
