// A file read by a Kaitai Struct description (ksyfile.hpp) into a tree
// (msgtree.hpp). `seq` is read as the file is opened; an instance when the
// type it is of is opened, or an expression needs it, as Kaitai's own
// readers do: it may be anywhere in the file, and lead to others without end.
#include <algorithm>
#include <bit>
#include <cmath>
#include <deque>
#include <unordered_map>

#include <zlib.h>

#include "encoding.hpp"
#include "ksyfile.hpp"
#include "msgtree.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 100;                  // types in types, and expressions that need others
constexpr size_t kUnpackMost = 256u << 20;     // bytes one zlib run may come to
constexpr u32 kNone = MsgNode::kNone;

using Names = std::map<i64, std::string>;

// A value an expression works with.
struct Val {
    enum Kind : u8 { kNothing, kInt, kFloat, kBool, kText, kBytes, kArray, kObject, kIo } kind = kNothing;
    bool past = false;           // kInt: it is past an i64 (its bits are a u64's)
    const Names* names = nullptr;  // kInt: its enum's
    i64 n = 0;
    double real = 0;
    std::string_view s;          // kText (UTF-8), kBytes
    u32 ref = 0;                 // kArray, kObject, kIo: which
    u64 took = 0;                // a field's: how many bytes it was read from

    static Val of(i64 n) { return {kInt, false, nullptr, n, 0, {}, 0, 0}; }
    static Val of(u64 n) { return {kInt, (n >> 63) != 0, nullptr, static_cast<i64>(n), 0, {}, 0, 0}; }
    static Val yes(bool b) { return {kBool, false, nullptr, b, 0, {}, 0, 0}; }
    static Val number(double d) { return {kFloat, false, nullptr, 0, d, {}, 0, 0}; }
    static Val text(std::string_view s) { return {kText, false, nullptr, 0, 0, s, 0, 0}; }
    static Val bytes(std::string_view s) { return {kBytes, false, nullptr, 0, 0, s, 0, 0}; }
    double as_real() const { return kind == kFloat ? real : past ? static_cast<double>(static_cast<u64>(n)) : static_cast<double>(n); }
};

// A run of bytes read one after another: the file, a part of it, or what was unpacked.
struct Io {
    std::string_view data;
    u64 base = 0;         // where it is in the file
    bool inside = false;  // it was unpacked: from the bytes at base, `packed` of them
    u64 packed = 0;
    u64 pos = 0;
    u8 bits = 0;          // the byte whose bits are being read, and how many of them are left
    int bits_left = 0;

    u64 left() const { return data.size() - pos; }
    bool eof() const { return pos >= data.size() && !bits_left; }
};

struct Object {
    const KsType* type = nullptr;
    u32 parent = kNone, io = 0, node = kNone;
    int big = -1;  // the order of its bytes: 0 little, 1 big, -1 none said
    u64 start = 0, end = 0;
    std::vector<Val> seq, instances, params;
    enum State : u8 { kNotYet, kDoing, kDone, kFailed };
    std::vector<u8> seq_state, state;  // (the instances')
    std::vector<u32> nodes;            // the instances'
};

class Ksy : public MsgMore {
public:
    Ksy(MsgTree& t, std::shared_ptr<const std::string> bytes, std::shared_ptr<const KsFile> file, u64 from, std::stop_token stop)
        : t_(&t), bytes_(std::move(bytes)), file_(std::move(file)), stop_(std::move(stop)) {
        Io& io = ios_.emplace_back();
        io.data = std::string_view(*bytes_).substr(from);
        io.base = from;
    }

    void read() {
        const KsType& type = file_->root;
        const u32 root = t_->add(kNone, type.id.empty() ? "file" : type.id, ios_[0].base);
        (*t_)[root].def = 1;
        u32 made = kNone;
        const bool good = object(type, kNone, 0, root, {}, &made);
        (*t_)[root].type.clear();
        if (!good && !halted()) t_->stop(fault_.node == kNone ? root : fault_.node, fault_.at, fault_.text);
        fault_ = {};
        if (!halted()) instances(made);
        t_ = nullptr;
        stop_ = {};
    }

    void open(MsgTree& t, u32 node, std::stop_token stop) override {
        t_ = &t, stop_ = std::move(stop);
        fault_ = {};
        if (node < t.nodes.size() && t[node].ref) instances(t[node].ref - 1);
        t_ = nullptr, stop_ = {};
    }

private:
    struct Fault {
        u32 node = kNone;
        u64 at = 0;
        std::string text;
    };
    // What an expression is worked out among.
    struct Around {
        u32 object;
        const Val* it = nullptr;  // _
        const Val* on = nullptr;  // _on
        i64 index = -1;           // _index
    };

    bool halted() const { return t_->full || stop_.stop_requested(); }
    // (The first thing wrong is what is told; those it is met by on the way out add nothing.)
    bool fail(std::string text) {
        if (fault_.text.empty()) fault_.text = std::move(text);
        return false;
    }
    bool fail_at(u32 node, u64 at, std::string text) {
        if (fault_.node == kNone) fault_.node = node, fault_.at = at;
        return fail(std::move(text));
    }
    // A fault in a part whose end is known: told, and gone on after.
    void contain(u32 node, u64 at) {
        if (!halted()) t_->bad(fault_.node == kNone ? node : fault_.node, fault_.node == kNone ? at : fault_.at, fault_.text);
        fault_ = {};
    }

    static u64 place(const Io& io, u64 pos) { return io.inside ? io.base : io.base + pos; }
    void span(u32 node, const Io& io, u64 from, u64 to) {
        MsgNode& n = (*t_)[node];
        n.at = place(io, from);
        n.len = io.inside ? io.packed : to - from;
        n.inside = io.inside;
    }
    std::string_view keep(std::string s) { return owned_.emplace_back(std::move(s)); }

    // ------------------------------------------------------------ names

    // The type of a name as it is written in a type: in it, in those around it, in those imported.
    const KsType* type_of(const KsType* in, std::string_view name) const {
        const size_t colon = name.find("::");
        const std::string_view first = name.substr(0, colon);
        const KsType* found = nullptr;
        for (const KsType* t = in; t && !found; t = t->outer) {
            if (const auto it = t->types.find(first); it != t->types.end()) found = it->second.get();
            else if (!t->outer && t->id == first) found = t;
        }
        if (const auto it = file_->imported.find(first); !found && it != file_->imported.end()) found = &it->second->root;
        while (found && name.find("::") != std::string_view::npos) {
            name.remove_prefix(name.find("::") + 2);
            const auto it = found->types.find(name.substr(0, name.find("::")));
            found = it == found->types.end() ? nullptr : it->second.get();
        }
        return found;
    }
    const Names* names_of(const KsType* in, std::string_view name) const {
        const size_t colon = name.rfind("::");
        if (colon != std::string_view::npos) {
            in = type_of(in, name.substr(0, colon));
            const auto it = in ? in->enums.find(name.substr(colon + 2)) : decltype(in->enums.find(name)){};
            return in && it != in->enums.end() ? &it->second : nullptr;
        }
        for (; in; in = in->outer)
            if (const auto it = in->enums.find(name); it != in->enums.end()) return &it->second;
        return nullptr;
    }

    // ------------------------------------------------------------ expressions

    static bool same(const Val& a, const Val& b) {
        if (a.kind == Val::kFloat || b.kind == Val::kFloat) return a.as_real() == b.as_real();
        const bool words = a.kind == Val::kText || a.kind == Val::kBytes;
        if (words != (b.kind == Val::kText || b.kind == Val::kBytes)) return false;
        if (words) return a.s == b.s;
        if (a.kind == Val::kObject || b.kind == Val::kObject) return a.kind == b.kind && a.ref == b.ref;
        return a.n == b.n && a.past == b.past;
    }
    static bool less(const Val& a, const Val& b) {
        if (a.kind == Val::kText || a.kind == Val::kBytes) return a.s < b.s;
        if (a.kind == Val::kFloat || b.kind == Val::kFloat) return a.as_real() < b.as_real();
        if (a.past != b.past) return b.past ? true : false;
        return a.past ? static_cast<u64>(a.n) < static_cast<u64>(b.n) : a.n < b.n;
    }
    static const char* word(const Val& v) {
        static constexpr const char* kWords[] = {"nothing", "a number", "a number", "true or false", "text", "bytes", "a list", "a type", "a stream"};
        return kWords[v.kind];
    }

    bool number(const KsExpr& e, const Around& a, i64* n, const char* what) {
        Val v;
        if (!eval(e, a, &v)) return false;
        if (v.kind != Val::kInt && v.kind != Val::kBool) return fail(std::string(what) + " is " + word(v) + ", not a whole number");
        if (v.past) return fail(std::string(what) + " is past what can be: " + std::to_string(static_cast<u64>(v.n)));
        return *n = v.n, true;
    }
    bool yes(const KsExpr& e, const Around& a, bool* b) {
        Val v;
        if (!eval(e, a, &v)) return false;
        if (v.kind != Val::kBool && v.kind != Val::kInt) return fail(std::string("it is ") + word(v) + ", not true or false");
        return *b = v.n != 0, true;
    }

    bool eval(const KsExpr& e, const Around& a, Val* out) {
        if (++deep_ > kDeepest * 2) return --deep_, fail("nested too deep");
        const bool good = eval_in(e, a, out);
        --deep_;
        return good;
    }

    bool eval_in(const KsExpr& e, const Around& a, Val* out) {
        switch (e.op) {
            case KsExpr::kInt: return *out = e.past ? Val::of(static_cast<u64>(e.number)) : Val::of(e.number), true;
            case KsExpr::kFloat: return *out = Val::number(e.real), true;
            case KsExpr::kBool: return *out = Val::yes(e.number != 0), true;
            case KsExpr::kText: return *out = Val::text(e.text), true;
            case KsExpr::kArray: {
                std::vector<Val> all(e.args.size());
                std::string bytes;
                for (size_t i = 0; i < all.size(); ++i) {
                    if (!eval(e.args[i], a, &all[i])) return false;
                    if (all[i].kind == Val::kInt && !all[i].past && all[i].n >= 0 && all[i].n < 256) bytes += static_cast<char>(all[i].n);
                }
                if (bytes.size() == all.size()) return *out = Val::bytes(keep(std::move(bytes))), true;  // (a list of bytes is bytes)
                out->kind = Val::kArray, out->ref = static_cast<u32>(arrays_.size());
                arrays_.push_back(std::move(all));
                return true;
            }
            case KsExpr::kJoin: {
                std::string s;
                for (const KsExpr& p : e.args) {
                    Val v;
                    if (!eval(p, a, &v)) return false;
                    s += in_words(v);
                }
                return *out = Val::text(keep(std::move(s))), true;
            }
            case KsExpr::kName: return name(e.name, a, out);
            case KsExpr::kEnum: {
                if (const auto it = enums_.find(&e); it != enums_.end()) return *out = it->second, true;
                const Names* names = names_of(objects_[a.object].type, e.name);
                if (!names) return fail("there is no enum " + e.name);
                const auto it = std::ranges::find(*names, e.text, &Names::value_type::second);
                if (it == names->end()) return fail("the enum " + e.name + " has no " + e.text);
                *out = Val::of(it->first);
                out->names = names;
                enums_.emplace(&e, *out);
                return true;
            }
            case KsExpr::kMember: {
                Val v;
                return eval(e.args[0], a, &v) && member(v, e.name, {}, out);
            }
            case KsExpr::kCall: {
                std::vector<Val> all(e.args.size());
                for (size_t i = 0; i < all.size(); ++i)
                    if (!eval(e.args[i], a, &all[i])) return false;
                const Val v = all.front();
                all.erase(all.begin());
                return member(v, e.name, all, out);
            }
            case KsExpr::kIndex: {
                Val v;
                i64 i = 0;
                if (!eval(e.args[0], a, &v) || !number(e.args[1], a, &i, "an index")) return false;
                const size_t size = v.kind == Val::kArray ? arrays_[v.ref].size() : v.kind == Val::kBytes ? v.s.size() : 0;
                if (v.kind != Val::kArray && v.kind != Val::kBytes) return fail(std::string(word(v)) + " has no [" + std::to_string(i) + "]");
                if (i < 0 || static_cast<u64>(i) >= size) return fail("there is no [" + std::to_string(i) + "] of " + std::to_string(size));
                *out = v.kind == Val::kArray ? arrays_[v.ref][static_cast<size_t>(i)] : Val::of(static_cast<i64>(static_cast<u8>(v.s[static_cast<size_t>(i)])));
                return true;
            }
            case KsExpr::kCast:
                if (!eval(e.args[0], a, out)) return false;
                if (e.name == "bytes" && out->kind == Val::kText) out->kind = Val::kBytes;
                return true;
            case KsExpr::kSizeOf:
            case KsExpr::kBitSizeOf: {
                u64 bits = 0;
                if (!size_named(objects_[a.object].type, e.name, &bits, 0)) return fail("the size of " + e.name + " is not always the same");
                return *out = Val::of(static_cast<i64>(e.op == KsExpr::kSizeOf ? (bits + 7) / 8 : bits)), true;
            }
            case KsExpr::kPick: {
                bool b = false;
                return yes(e.args[0], a, &b) && eval(e.args[b ? 1 : 2], a, out);
            }
            case KsExpr::kBoth:
            case KsExpr::kEither: {
                bool b = false;
                if (!yes(e.args[0], a, &b)) return false;
                if (b == (e.op == KsExpr::kBoth) && !yes(e.args[1], a, &b)) return false;
                return *out = Val::yes(b), true;
            }
            case KsExpr::kNot: {
                bool b = false;
                if (!yes(e.args[0], a, &b)) return false;
                return *out = Val::yes(!b), true;
            }
            case KsExpr::kMinus:
            case KsExpr::kInvert: {
                if (!eval(e.args[0], a, out)) return false;
                if (out->kind == Val::kFloat && e.op == KsExpr::kMinus) return out->real = -out->real, true;
                if (out->kind != Val::kInt) return fail(std::string(word(*out)) + " where a number belongs");
                *out = Val::of(e.op == KsExpr::kMinus ? static_cast<i64>(0 - static_cast<u64>(out->n)) : ~out->n);
                return true;
            }
            default: {
                Val x, y;
                return eval(e.args[0], a, &x) && eval(e.args[1], a, &y) && two(e.op, x, y, out);
            }
        }
    }

    bool two(KsExpr::Op op, const Val& x, const Val& y, Val* out) {
        auto words = [](const Val& v) { return v.kind == Val::kText || v.kind == Val::kBytes; };
        auto numbers = [](const Val& v) { return v.kind == Val::kInt || v.kind == Val::kFloat || v.kind == Val::kBool; };
        if (op == KsExpr::kEq || op == KsExpr::kNotEq) return *out = Val::yes(same(x, y) == (op == KsExpr::kEq)), true;
        if (!(numbers(x) && numbers(y)) && !(words(x) && words(y) && (op == KsExpr::kAdd || (op >= KsExpr::kLess && op <= KsExpr::kMoreEq)))) return fail(std::string(word(x)) + " and " + word(y) + " where two numbers belong");
        switch (op) {
            case KsExpr::kLess: return *out = Val::yes(less(x, y)), true;
            case KsExpr::kLessEq: return *out = Val::yes(!less(y, x)), true;
            case KsExpr::kMore: return *out = Val::yes(less(y, x)), true;
            case KsExpr::kMoreEq: return *out = Val::yes(!less(x, y)), true;
            default: break;
        }
        if (words(x)) {
            *out = x;
            out->s = keep(std::string(x.s) + std::string(y.s));
            return true;
        }
        if (x.kind == Val::kFloat || y.kind == Val::kFloat) {
            const double p = x.as_real(), q = y.as_real();
            switch (op) {
                case KsExpr::kAdd: return *out = Val::number(p + q), true;
                case KsExpr::kSub: return *out = Val::number(p - q), true;
                case KsExpr::kMul: return *out = Val::number(p * q), true;
                case KsExpr::kDiv: return *out = Val::number(p / q), true;
                case KsExpr::kMod: return *out = Val::number(p - q * std::floor(p / q)), true;
                default: return fail("a number with a point where a whole one belongs");
            }
        }
        const u64 p = static_cast<u64>(x.n), q = static_cast<u64>(y.n);
        const bool past = x.past || y.past;
        auto made = [&](u64 v) { return *out = past ? Val::of(v) : Val::of(static_cast<i64>(v)), true; };
        switch (op) {
            case KsExpr::kAdd: return made(p + q);
            case KsExpr::kSub: return x.past && y.past && p < q ? (*out = Val::of(static_cast<i64>(p - q)), true) : made(p - q);
            case KsExpr::kMul: return made(p * q);
            case KsExpr::kAnd: return made(p & q);
            case KsExpr::kOr: return made(p | q);
            case KsExpr::kXor: return made(p ^ q);
            case KsExpr::kShl: return *out = q > 63 ? Val::of(i64{0}) : x.n >= 0 || x.past ? Val::of(p << q) : Val::of(static_cast<i64>(p << q)), true;
            case KsExpr::kShr: return *out = x.past ? Val::of(q > 63 ? u64{0} : p >> q) : Val::of(x.n >> std::min<u64>(q, 63)), true;
            case KsExpr::kDiv:
            case KsExpr::kMod: {
                if (!q) return fail("divided by 0");
                if (past) return made(op == KsExpr::kDiv ? p / q : p % q);
                if (y.n == -1) return *out = Val::of(op == KsExpr::kDiv ? static_cast<i64>(0 - p) : i64{0}), true;
                // (Rounded down, and what is left over as its divisor's sign has it.)
                const i64 d = x.n / y.n, m = x.n % y.n;
                const bool down = m && (m < 0) != (y.n < 0);
                return *out = Val::of(op == KsExpr::kDiv ? d - down : down ? m + y.n : m), true;
            }
            default: return fail("no such operator");
        }
    }

    bool name(const std::string& n, const Around& a, Val* out) {
        const Object& o = objects_[a.object];
        if (n[0] == '_') {
            if (n == "_") return a.it ? (*out = *a.it, true) : fail("_ is nothing here");
            if (n == "_on") return a.on ? (*out = *a.on, true) : fail("_on is nothing here");
            if (n == "_index") return a.index >= 0 ? (*out = Val::of(a.index), true) : fail("_index is nothing here");
            if (n == "_is_le") return *out = Val::yes(o.big == 0), true;
        }
        Val self;
        self.kind = Val::kObject, self.ref = a.object;
        return member(self, n, {}, out);
    }

    bool member(const Val& v, const std::string& n, const std::vector<Val>& args, Val* out) {
        auto no = [&] { return fail(std::string(word(v)) + " has no " + n); };
        auto whole = [&](size_t i, i64* k) { return i < args.size() && args[i].kind == Val::kInt && !args[i].past ? (*k = args[i].n, true) : fail(n + " takes a whole number"); };
        if (n == "_sizeof" && v.took) return *out = Val::of(static_cast<i64>(v.took)), true;
        switch (v.kind) {
            case Val::kObject: return of_object(v.ref, n, out);
            case Val::kInt:
                if (n == "to_s") return *out = Val::text(keep(v.past ? std::to_string(static_cast<u64>(v.n)) : std::to_string(v.n))), true;
                if (n == "to_i") return *out = v, out->names = nullptr, true;
                return no();
            case Val::kFloat:
                if (n == "to_i") return std::abs(v.real) < 9e18 ? (*out = Val::of(static_cast<i64>(v.real)), true) : fail("a number too large for to_i");
                return no();
            case Val::kBool: return n == "to_i" ? (*out = Val::of(v.n), true) : no();
            case Val::kIo: {
                const Io& io = ios_[v.ref];
                if (n == "pos") return *out = Val::of(static_cast<i64>(io.pos)), true;
                if (n == "size") return *out = Val::of(static_cast<i64>(io.data.size())), true;
                if (n == "eof") return *out = Val::yes(io.eof()), true;
                return no();
            }
            case Val::kArray:
            case Val::kBytes: {
                const size_t size = v.kind == Val::kArray ? arrays_[v.ref].size() : v.s.size();
                if (n == "size" || n == "length") return *out = Val::of(static_cast<i64>(size)), true;
                if (n == "to_s" && v.kind == Val::kBytes) return *out = Val::text(utf8(v.s, args.empty() ? "UTF-8" : std::string(args[0].s))), true;
                auto at = [&](size_t i) { return v.kind == Val::kArray ? arrays_[v.ref][i] : Val::of(static_cast<i64>(static_cast<u8>(v.s[i]))); };
                if (n != "first" && n != "last" && n != "min" && n != "max") return no();
                if (!size) return fail("the " + n + " of an empty list");
                size_t best = n == "last" ? size - 1 : 0;
                if (n == "min" || n == "max")
                    for (size_t i = 1; i < size; ++i)
                        if (n == "min" ? less(at(i), at(best)) : less(at(best), at(i))) best = i;
                return *out = at(best), true;
            }
            case Val::kText: {
                if (n == "to_i") {
                    i64 base = 10;
                    if (!args.empty() && !whole(0, &base)) return false;
                    if (base < 2 || base > 36) return fail("to_i of base " + std::to_string(base));
                    const std::string s(v.s);
                    char* end = nullptr;
                    const long long k = std::strtoll(s.c_str(), &end, static_cast<int>(base));
                    return s.empty() || *end ? fail(msg_text(v.s.substr(0, 40)) + " is no whole number") : (*out = Val::of(static_cast<i64>(k)), true);
                }
                if (n == "to_b") return *out = Val::bytes(v.s), true;
                // (Its characters, each at its first byte.)
                std::vector<u32> chars;
                for (size_t i = 0; i < v.s.size(); ++i)
                    if ((static_cast<u8>(v.s[i]) & 0xC0) != 0x80) chars.push_back(static_cast<u32>(i));
                if (n == "length") return *out = Val::of(static_cast<i64>(chars.size())), true;
                chars.push_back(static_cast<u32>(v.s.size()));
                if (n == "reverse") {
                    std::string s;
                    for (size_t i = chars.size() - 1; i-- > 0;) s += v.s.substr(chars[i], chars[i + 1] - chars[i]);
                    return *out = Val::text(keep(std::move(s))), true;
                }
                if (n == "substring") {
                    i64 from = 0, to = 0;
                    if (!whole(0, &from) || !whole(1, &to)) return false;
                    const i64 last = static_cast<i64>(chars.size()) - 1;
                    from = std::clamp<i64>(from, 0, last), to = std::clamp<i64>(to, from, last);
                    const u32 b = chars[static_cast<size_t>(from)];
                    return *out = Val::text(v.s.substr(b, chars[static_cast<size_t>(to)] - b)), true;
                }
                return no();
            }
            case Val::kNothing: break;
        }
        return fail(n + " of something that is not there");
    }

    bool of_object(u32 obj, const std::string& n, Val* out) {
        const Object& o = objects_[obj];
        if (n[0] == '_') {
            Val v;
            if (n == "_root") return v.kind = Val::kObject, v.ref = 0, *out = v, true;
            if (n == "_parent") return o.parent == kNone ? fail("the first type has no _parent") : (v.kind = Val::kObject, v.ref = o.parent, *out = v, true);
            if (n == "_io") return v.kind = Val::kIo, v.ref = o.io, *out = v, true;
            if (n == "_sizeof") return *out = Val::of(static_cast<i64>(o.end - o.start)), true;
        }
        for (size_t i = 0; i < o.type->params.size(); ++i)
            if (o.type->params[i].first == n) return *out = o.params[i], true;
        for (size_t i = 0; i < o.type->seq.size(); ++i)
            if (o.type->seq[i].id == n) return o.seq_state[i] == Object::kDone ? (*out = o.seq[i], true) : fail(n + (o.seq_state[i] == Object::kFailed ? " could not be read" : " is not read yet"));
        for (size_t i = 0; i < o.type->instances.size(); ++i)
            if (o.type->instances[i].id == n) return instance(obj, i) && (*out = objects_[obj].instances[i], true);
        return fail("there is no " + n + " in " + (o.type->id.empty() ? "it" : o.type->id));
    }

    std::string in_words(const Val& v) const {
        switch (v.kind) {
            case Val::kInt:
                if (v.names)
                    if (const auto it = v.names->find(v.n); it != v.names->end()) return it->second;
                return v.past ? std::to_string(static_cast<u64>(v.n)) : std::to_string(v.n);
            case Val::kFloat: return msg_float(v.real);
            case Val::kBool: return v.n ? "true" : "false";
            case Val::kText: return std::string(v.s);
            case Val::kBytes: return msg_bytes(v.s.substr(0, 64));
            default: return word(v);
        }
    }

    // The size of a type, where it is always the same.
    bool size_named(const KsType* in, const std::string& name, u64* bits, int deep) const {
        if (name.size() >= 2 && (name[0] == 'u' || name[0] == 's' || name[0] == 'f') && name[1] >= '1' && name[1] <= '8' && (name.size() == 2 || name.size() == 4)) return *bits += static_cast<u64>(name[1] - '0') * 8, true;
        if (name.size() >= 2 && name[0] == 'b' && name[1] >= '0' && name[1] <= '9' && name.find_first_not_of("0123456789lbe", 1) == std::string::npos) return *bits += std::strtoull(name.c_str() + 1, nullptr, 10), true;
        const KsType* t = type_of(in, name);
        if (!t || deep > 20) return false;
        for (const KsAttr& a : t->seq) {
            if (a.only_if || a.repeat != KsAttr::kOnce || a.on || a.size_eos || a.has_terminator) return false;
            if (a.has_contents) *bits = (*bits + 7) / 8 * 8 + a.contents.size() * 8;
            else if (a.size && a.size->op == KsExpr::kInt) *bits = (*bits + 7) / 8 * 8 + static_cast<u64>(a.size->number) * 8;
            else if (a.size || a.type.name.empty()) return false;
            else {
                if (a.type.kind != KsTypeRef::kBits) *bits = (*bits + 7) / 8 * 8;
                if (!size_named(t, a.type.name, bits, deep + 1)) return false;
            }
        }
        return true;
    }

    // Bytes in an encoding, as UTF-8 (one not known: as it is where it is UTF-8, else each byte a character).
    std::string_view utf8(std::string_view s, const std::string& encoding) {
        const std::string e = str_lower(encoding);
        std::string out;
        if (e == "utf-16le" || e == "utf-16be") {
            if (encoding_decode(s, e == "utf-16le" ? Encoding::kUtf16Le : Encoding::kUtf16Be, &out)) return keep(std::move(out));
            return s;
        }
        if (e == "utf-32le" || e == "utf-32be") {
            for (size_t i = 0; i + 4 <= s.size(); i += 4) {
                u32 c = 0;
                for (size_t k = 0; k < 4; ++k) c |= static_cast<u32>(static_cast<u8>(s[i + k])) << (8 * (e == "utf-32le" ? k : 3 - k));
                std::string pair;
                if (c > 0xFFFF && c <= 0x10FFFF) c -= 0x10000, pair = {static_cast<char>(c >> 10 & 255), static_cast<char>(0xD8 | c >> 18), static_cast<char>(c & 255), static_cast<char>(0xDC | (c >> 8 & 3))};
                else pair = {static_cast<char>(c & 255), static_cast<char>(c >> 8 & 255)};
                std::string one;
                if (encoding_decode(pair, Encoding::kUtf16Le, &one)) out += one;
            }
            return keep(std::move(out));
        }
        if (e == "utf-8" || e == "ascii" || e == "us-ascii" || e.empty() || !utf8_stray_bytes(s, true)) return s;
        return encoding_decode(s, Encoding::kLatin1, &out) ? keep(std::move(out)) : s;
    }

    // ------------------------------------------------------------ reading

    // A type read from where its stream is, into a node made for it.
    bool object(const KsType& type, u32 parent, u32 io, u32 node, std::vector<Val> params, u32* made) {
        const u32 id = *made = static_cast<u32>(objects_.size());
        Object& o = objects_.emplace_back();
        o.type = &type, o.parent = parent, o.io = io, o.node = node, o.start = o.end = ios_[io].pos;
        o.seq.resize(type.seq.size()), o.seq_state.assign(type.seq.size(), Object::kNotYet);
        o.instances.resize(type.instances.size()), o.nodes.assign(type.instances.size(), kNone), o.state.assign(type.instances.size(), Object::kNotYet);
        o.params = std::move(params);
        MsgNode& n = (*t_)[node];
        n.kind = MsgNode::kMap;
        n.type = type.id;
        n.ref = id + 1;
        bool good = true;
        if (const size_t given = o.params.size(); given != type.params.size()) o.params.resize(type.params.size()), good = fail(type.id + " takes " + std::to_string(type.params.size()) + " values, not " + std::to_string(given));
        if (++deep_ > kDeepest) good = fail("types nested deeper than " + std::to_string(kDeepest));
        good = good && order(id);
        for (size_t i = 0; good && i < type.seq.size(); ++i) {
            const KsAttr& a = type.seq[i];
            if (halted()) {
                good = false;
                break;
            }
            if (a.type.kind != KsTypeRef::kBits || a.on) ios_[io].bits_left = 0;
            const u32 before = (*t_)[node].last;
            good = field(id, a, a.id.empty() ? "_unnamed" + std::to_string(i) : a.id, kNone, &o.seq[i], &o.seq_state[i]);
            o.end = ios_[io].pos;
            if (!good && (*t_)[node].last == before) fail_at(node, place(ios_[io], ios_[io].pos), {});  // (before it had a node of its own)
            if (!looking_) t_->to = std::max(t_->to, place(ios_[io], ios_[io].pos));
        }
        --deep_;
        // Its instances, to be read when they are asked for.
        for (size_t i = 0; i < type.instances.size(); ++i) {
            const KsAttr& a = type.instances[i];
            if (o.nodes[i] != kNone) {
                t_->attach(node, o.nodes[i]);
                continue;
            }
            const u32 k = o.nodes[i] = t_->add(node, a.id, place(ios_[io], o.start));
            (*t_)[k].later = true;
            (*t_)[k].type = "read when it is opened";
            described(k, a, type);
        }
        if (good && type.words) {
            Val v;
            if (eval(*type.words, {id}, &v) && v.kind == Val::kText) (*t_)[node].value = msg_text(v.s), (*t_)[node].quoted = true;
            fault_ = {};
        }
        return good;
    }
    void described(u32 node, const KsAttr& a, const KsType& type) {
        (*t_)[node].def = a.line;
        (*t_)[node].def_file = type.file->number;
    }

    // Which order an object's bytes are in.
    bool order(u32 id) {
        Object& o = objects_[id];
        const KsType* t = o.type;
        while (t && t->order == KsType::kNotSaid) t = t->outer;
        if (!t) return o.big = -1, true;
        if (t->order != KsType::kPicked) return o.big = t->order == KsType::kBig, true;
        if (t != o.type) return o.big = o.parent == kNone ? -1 : objects_[o.parent].big, true;
        Val on;
        if (!eval(*t->order_on, {id}, &on)) return false;
        for (const auto& [e, big] : t->order_cases) {
            Val v;
            if (!eval(e, {id, nullptr, &on}, &v)) return false;
            if (same(on, v)) return o.big = big, true;
        }
        return o.big = t->order_otherwise, o.big >= 0 || fail("no endian for " + in_words(on));
    }

    void instances(u32 obj) {
        for (size_t i = 0; i < objects_[obj].type->instances.size() && !halted(); ++i) {
            if (objects_[obj].state[i] != Object::kNotYet) continue;
            const u32 node = objects_[obj].nodes[i];
            if (!instance(obj, i)) contain(node, (*t_)[node].at);
        }
    }

    bool instance(u32 obj, size_t i) {
        Object& o = objects_[obj];
        const KsAttr& a = o.type->instances[i];
        if (o.state[i] == Object::kDone) return true;
        if (o.state[i] != Object::kNotYet) return fail(a.id + (o.state[i] == Object::kDoing ? " needs itself" : " could not be read"));
        if (++deep_ > kDeepest) return --deep_, fail("nested too deep");
        o.state[i] = Object::kDoing;
        ++looking_;
        if (o.nodes[i] == kNone) {
            // (Asked for while its type is still being read: it takes its place after the fields.)
            o.nodes[i] = t_->add(kNone, a.id, place(ios_[o.io], o.start));
            (*t_)[o.nodes[i]].parent = o.node;
            described(o.nodes[i], a, *o.type);
        }
        const u32 io = o.io;
        const Io was = ios_[io];
        (*t_)[o.nodes[i]].later = false;
        (*t_)[o.nodes[i]].type.clear();
        u8 state = Object::kNotYet;
        const bool good = field(obj, a, a.id, o.nodes[i], &o.instances[i], &state);
        ios_[io].pos = was.pos, ios_[io].bits = was.bits, ios_[io].bits_left = was.bits_left;
        --looking_;
        --deep_;
        o.state[i] = good ? Object::kDone : Object::kFailed;
        return good;
    }

    // A field or an instance, all of its repeats. `node`: an instance's; a
    // field's is made here, once it is known to be there.
    bool field(u32 obj, const KsAttr& a, const std::string& name, u32 node, Val* out, u8* state) {
        Around in{obj};
        if (a.only_if) {
            bool there = true;
            if (!yes(*a.only_if, in, &there)) return false;
            if (!there) {
                if (node != kNone) (*t_)[node].type = "not there";
                return *state = Object::kDone, true;
            }
        }
        const KsType& type = *objects_[obj].type;
        if (a.value) {
            if (node == kNone) node = t_->add(objects_[obj].node, name, place(ios_[objects_[obj].io], ios_[objects_[obj].io].pos)), described(node, a, type);  // (one in a `seq`: no compiler takes it)
            if (!eval(*a.value, in, out)) return fail_at(node, (*t_)[node].at, {});
            if (!named(type, a, out)) return false;
            show(node, *out, "worked out");
            return *state = Object::kDone, true;
        }
        u32 io = objects_[obj].io;
        if (a.io) {
            Val v;
            if (!eval(*a.io, in, &v)) return false;
            if (v.kind != Val::kIo) return fail(std::string("io is ") + word(v) + ", not a stream");
            io = v.ref;
        }
        const Io was = ios_[io];
        if (a.pos) {
            i64 pos = 0;
            if (!number(*a.pos, in, &pos, "pos")) return node == kNone ? false : fail_at(node, (*t_)[node].at, {});
            if (pos < 0 || static_cast<u64>(pos) > ios_[io].data.size()) return fail_at(node == kNone ? objects_[obj].node : node, place(ios_[io], 0), "it is at " + std::to_string(pos) + ", past the end (" + std::to_string(ios_[io].data.size()) + " bytes)");
            ios_[io].pos = static_cast<u64>(pos);
            ios_[io].bits_left = 0;
        }
        const bool bits = a.type.kind == KsTypeRef::kBits && !a.on;
        const u64 from = ios_[io].pos - (bits && ios_[io].bits_left ? 1 : 0);
        if (node == kNone) {
            node = t_->add(objects_[obj].node, name, 0);
            described(node, a, type);
        }
        span(node, ios_[io], from, from);
        bool good = true;
        if (a.repeat == KsAttr::kOnce) {
            good = one(in, a, io, node, out);
            *state = good ? Object::kDone : Object::kFailed;
        } else {
            i64 times = 0;
            if (a.repeat == KsAttr::kTimes && !number(*a.times, in, &times, "repeat-expr")) return fail_at(node, place(ios_[io], from), {});
            (*t_)[node].kind = MsgNode::kList;
            const u32 list = static_cast<u32>(arrays_.size());
            arrays_.emplace_back();
            out->kind = Val::kArray, out->ref = list;
            *state = Object::kDone;  // (what is read of it so far may be looked at)
            for (i64 i = 0; good; ++i) {
                if (halted()) return false;
                if (a.repeat == KsAttr::kTimes ? i >= times : a.repeat == KsAttr::kToEnd && ios_[io].eof()) break;
                in.index = i;
                Val v;
                const u64 at = ios_[io].pos - (bits && ios_[io].bits_left ? 1 : 0);
                const int left = ios_[io].bits_left;
                const u32 n = t_->add(node, "[" + std::to_string(i) + "]", 0);
                span(n, ios_[io], at, at);
                described(n, a, type);
                good = one(in, a, io, n, &v);
                arrays_[list].push_back(v);
                span(node, ios_[io], from, ios_[io].pos);
                if (!good) break;
                if (a.repeat == KsAttr::kUntil) {
                    bool done = false;
                    in.it = &v;
                    if (!yes(*a.until, in, &done)) return fail_at(node, place(ios_[io], at), {});
                    in.it = nullptr;
                    if (done) break;
                }
                if (a.repeat != KsAttr::kTimes && ios_[io].pos == at && ios_[io].bits_left == left) good = fail_at(n, place(ios_[io], at), "it reads no bytes, and would be read again without end");
                if (!looking_) t_->to = std::max(t_->to, place(ios_[io], ios_[io].pos));
            }
        }
        if (good) out->took = ios_[io].pos - from;
        if (good && a.repeat == KsAttr::kOnce && !ios_[io].inside) (*t_)[node].len = std::max((*t_)[node].len, ios_[io].pos - from);
        if (a.pos && io == objects_[obj].io) ios_[io].pos = was.pos, ios_[io].bits = was.bits, ios_[io].bits_left = was.bits_left;
        else if (a.io) ios_[io].pos = was.pos, ios_[io].bits = was.bits, ios_[io].bits_left = was.bits_left;
        return good;
    }

    // A value's enum.
    bool named(const KsType& type, const KsAttr& a, Val* v) {
        if (a.enumeration.empty() || (v->kind != Val::kInt && v->kind != Val::kBool)) return true;
        v->names = names_of(&type, a.enumeration);
        v->kind = Val::kInt;
        return v->names || fail("there is no enum " + a.enumeration);
    }

    void show(u32 node, const Val& v, std::string type) {
        MsgNode& n = (*t_)[node];
        n.kind = MsgNode::kValue;
        switch (v.kind) {
            case Val::kInt: {
                const std::string number = v.past ? std::to_string(static_cast<u64>(v.n)) : std::to_string(v.n);
                if (v.names) {
                    const auto it = v.names->find(v.n);
                    n.value = it == v.names->end() ? number : it->second;
                    n.word = it != v.names->end();
                    type += it == v.names->end() ? ", no name for it" : ", " + number;
                } else {
                    n.value = number;
                }
                if (v.n > 9 || v.past) type += ", " + hex_u64(static_cast<u64>(v.n));
                break;
            }
            case Val::kFloat:
            case Val::kBool: n.value = in_words(v); break;
            case Val::kText: n.value = msg_text(v.s), n.quoted = true; break;
            case Val::kBytes: n.word = true, n.value = msg_bytes(v.s), type += (type.empty() ? "" : ", ") + std::to_string(v.s.size()) + (v.s.size() == 1 ? " byte" : " bytes"); break;
            case Val::kArray: {
                // (One worked out: its items, those that are values.)
                const std::vector<Val> all = arrays_[v.ref];
                n.kind = MsgNode::kList, n.type = type;
                for (size_t i = 0; i < all.size() && !halted(); ++i) {
                    const u32 k = t_->add(node, "[" + std::to_string(i) + "]", (*t_)[node].at);
                    show(k, all[i], {});
                }
                return;
            }
            case Val::kObject: {
                const u32 at = objects_[v.ref].node;
                n.value = at < t_->nodes.size() ? t_->path(at) : "";
                if (n.value.empty()) n.value = objects_[v.ref].type->id;
                type = "the same as";
                break;
            }
            case Val::kIo: n.value = "a stream"; break;
            case Val::kNothing: n.value = "nothing"; break;
        }
        (*t_)[node].type = std::move(type);
    }

    // `n` bytes: all, or as many as there are (*cut).
    std::string_view take(Io& io, u64 n, bool* cut) {
        *cut = n > io.left();
        const std::string_view s = io.data.substr(io.pos, std::min(n, io.left()));
        io.pos += s.size();
        return s;
    }
    std::string short_of(const Io& io, u64 want, u64 there) const {
        return "it wants " + std::to_string(want) + (want == 1 ? " byte, and " : " bytes, and ") + std::to_string(there) + (there == 1 ? " is" : " are") + " left" + (&io == &ios_[0] ? " in the file" : "");
    }

    // One value of a field, into its node.
    bool one(Around in, const KsAttr& a, u32 at_io, u32 node, Val* out) {
        Io& io = ios_[at_io];
        const Object& o = objects_[in.object];
        const KsType& type = *o.type;
        const KsTypeRef* ref = &a.type;
        const u64 from = io.pos;
        const u64 at = place(io, from);
        Val on;
        if (a.on) {
            io.bits_left = 0;
            static const KsTypeRef kPlain;
            ref = a.otherwise ? a.otherwise.get() : &kPlain;
            if (!eval(*a.on, in, &on)) return fail_at(node, at, {});
            in.on = &on;
            for (const auto& [e, t] : a.cases) {
                Val v;
                if (!eval(e, in, &v)) return fail_at(node, at, {});
                if (same(on, v)) {
                    ref = &t;
                    break;
                }
            }
        }
        bool cut = false;
        auto wrong = [&](std::string why) {
            span(node, io, from, std::max(io.pos, std::min<u64>(from + 1, io.data.size())));
            return fail_at(node, at, std::move(why));
        };
        const bool raw = a.size || a.size_eos || a.has_terminator || ref->kind == KsTypeRef::kBytes || ref->kind == KsTypeRef::kStr || ref->kind == KsTypeRef::kStrz || a.process.kind != KsProcess::kNone;
        std::string shown = ref->name;
        if (a.has_contents) {
            const std::string_view s = take(io, a.contents.size(), &cut);
            *out = Val::bytes(s);
            show(node, *out, "always the same");
            if (s != a.contents) return wrong(cut ? short_of(io, a.contents.size(), s.size()) : "it is not " + (msg_printable(a.contents) ? msg_text(a.contents) : msg_bytes(a.contents)));
        } else if (ref->kind == KsTypeRef::kUnsigned || ref->kind == KsTypeRef::kSigned || ref->kind == KsTypeRef::kFloat) {
            const int big = ref->order == KsTypeRef::kOwn ? o.big : ref->order == KsTypeRef::kBig;
            if (big < 0 && ref->size > 1) return wrong("a " + ref->name + " needs an endian (le or be)");
            const std::string_view s = take(io, ref->size, &cut);
            if (cut) return wrong(short_of(io, ref->size, s.size()));
            u64 v = 0;
            for (size_t i = 0; i < s.size(); ++i) v |= static_cast<u64>(static_cast<u8>(s[i])) << (8 * (big == 1 ? s.size() - 1 - i : i));
            if (ref->kind == KsTypeRef::kFloat) *out = Val::number(ref->size == 8 ? std::bit_cast<double>(v) : static_cast<double>(std::bit_cast<float>(static_cast<u32>(v))));
            else if (ref->kind == KsTypeRef::kUnsigned) *out = Val::of(v);
            else *out = Val::of(static_cast<i64>(v << (64 - 8 * ref->size)) >> (64 - 8 * ref->size));
            if (!named(type, a, out)) return wrong({});
            show(node, *out, shown);
            if (ref->kind == KsTypeRef::kFloat && ref->size == 4) (*t_)[node].value = msg_float(out->real, true);
        } else if (ref->kind == KsTypeRef::kBits) {
            const bool little = ref->order == KsTypeRef::kOwn ? type.bits_little : ref->order == KsTypeRef::kLittle;
            const u64 first = io.pos - (io.bits_left ? 1 : 0);
            u64 v = 0;
            for (u32 i = 0; i < ref->size; ++i) {
                if (!io.bits_left) {
                    if (!io.left()) return span(node, io, first, io.pos), fail_at(node, place(io, first), "it wants " + std::to_string(ref->size) + " bits, and " + std::to_string(i) + " are left");
                    io.bits = static_cast<u8>(io.data[io.pos++]);
                    io.bits_left = 8;
                }
                const u64 bit = little ? io.bits >> (8 - io.bits_left) & 1u : io.bits >> (io.bits_left - 1) & 1u;
                --io.bits_left;
                v = little ? v | bit << i : v << 1 | bit;
            }
            *out = ref->size == 1 && a.enumeration.empty() ? Val::yes(v != 0) : Val::of(v);
            if (!named(type, a, out)) return wrong({});
            show(node, *out, shown);
            span(node, io, first, io.pos);
            return check(in, a, node, *out, place(io, first));
        } else if (!raw) {
            const KsType* t = nullptr;
            std::vector<Val> args;
            if (!user(in, *ref, type, &t, &args)) return wrong({});
            u32 made = kNone;
            const bool good = object(*t, owner(in, a), at_io, node, std::move(args), &made);
            out->kind = Val::kObject, out->ref = made;
            span(node, io, from, io.pos);
            if (!good) return fail_at(node, at, {});
        } else {
            return packed(in, a, *ref, at_io, node, out);
        }
        span(node, io, from, io.pos);
        return check(in, a, node, *out, at);
    }

    // The _parent a field's type has: what it is a field of, or what `parent` says (kNone: a mistake there).
    u32 owner(const Around& in, const KsAttr& a) {
        if (a.parent_none) return kNone;
        Val v;
        if (!a.parent) return in.object;
        if (eval(*a.parent, in, &v) && v.kind == Val::kObject) return v.ref;
        fault_ = {};
        return in.object;
    }
    bool user(const Around& in, const KsTypeRef& ref, const KsType& type, const KsType** t, std::vector<Val>* args) {
        *t = type_of(&type, ref.name);
        if (!*t) return fail("there is no type " + ref.name + (file_->root.file->imports.empty() ? "" : ", nor an import of its name that was found"));
        args->resize(ref.args.size());
        for (size_t i = 0; i < args->size(); ++i)
            if (!eval(ref.args[i], in, &(*args)[i])) return false;
        return true;
    }

    // A run of bytes whose length is said, or that is ended by a byte: as
    // it is, as text, or as a type of its own with nothing past it.
    bool packed(Around in, const KsAttr& a, const KsTypeRef& ref, u32 at_io, u32 node, Val* out) {
        Io& io = ios_[at_io];
        const KsType& type = *objects_[in.object].type;
        const u64 from = io.pos, at = place(io, from);
        const std::string encoding = a.encoding.empty() ? type.encoding : a.encoding;
        std::string terminator = a.terminator;
        const bool ends = a.has_terminator || ref.kind == KsTypeRef::kStrz;
        if (ends && terminator.empty()) {
            const std::string e = str_lower(encoding);
            terminator.assign(e.starts_with("utf-16") ? 2 : e.starts_with("utf-32") ? 4 : 1, '\0');
        }
        bool cut = false;
        std::string short_by;
        std::string_view s;
        auto ended = [&](std::string_view b) {  // where its terminator is (a wide one: at a whole character)
            size_t k = b.find(terminator);
            while (k != std::string_view::npos && k % terminator.size()) k = b.find(terminator, k + 1);
            return k;
        };
        if (a.size || a.size_eos || !ends) {
            u64 want = io.left();
            if (a.size) {
                i64 n = 0;
                Val v;
                if (!eval(*a.size, in, &v)) return fail_at(node, at, {});
                // (What is not there has no size: Kaitai's sqlite3.ksy counts on it.)
                if (v.kind != Val::kNothing && !number(*a.size, in, &n, "size")) return fail_at(node, at, {});
                if (n < 0) return fail_at(node, at, "its size is " + std::to_string(n));
                want = static_cast<u64>(n);
            } else if (!a.size_eos) {
                return fail_at(node, at, ref.kind == KsTypeRef::kBytes ? "bytes, and nothing says how many" : "a " + ref.name + ", and nothing says how long");
            }
            s = take(io, want, &cut);
            if (cut) short_by = short_of(io, want, s.size());
            if (a.pad_right >= 0)
                while (s.ends_with(static_cast<char>(a.pad_right))) s.remove_suffix(1);
            if (ends)
                if (const size_t k = ended(s); k != std::string_view::npos) s = s.substr(0, k + (a.include ? terminator.size() : 0));
        } else {
            const std::string_view rest = io.data.substr(io.pos);
            const size_t k = ended(rest);
            if (k == std::string_view::npos) {
                s = rest;
                io.pos = io.data.size();
                cut = a.eos_error;
                short_by = "it does not end: there is no " + msg_bytes(terminator) + " after it";
            } else {
                s = rest.substr(0, k + (a.include ? terminator.size() : 0));
                io.pos += k + (a.consume ? terminator.size() : 0);
            }
        }
        span(node, io, from, io.pos);
        std::string note;
        Io inner;
        inner.data = s;
        inner.base = io.inside ? io.base : io.base + from;  // (its start, whatever was cut off its end)
        inner.inside = io.inside, inner.packed = io.packed;
        if (a.process.kind != KsProcess::kNone) {
            std::string made;
            if (!unpacked(in, a.process, s, &made)) return *out = Val::bytes(s), show(node, *out, {}), fail_at(node, at, {});
            note = a.process.name + " of " + std::to_string(s.size()) + " bytes";
            inner.data = s = keep(std::move(made));
            inner.base = at, inner.inside = true, inner.packed = (*t_)[node].len;
        }
        bool good = true;
        if (ref.kind == KsTypeRef::kUser) {
            const KsType* t = nullptr;
            std::vector<Val> args;
            if (!user(in, ref, type, &t, &args)) return fail_at(node, at, {});
            const u32 sub = static_cast<u32>(ios_.size());
            ios_.push_back(inner);
            // (Its children are inside what was unpacked; it is not.)
            u32 made = kNone;
            good = object(*t, owner(in, a), sub, node, std::move(args), &made);
            out->kind = Val::kObject, out->ref = made;
            MsgNode& n = (*t_)[node];
            n.type += (note.empty() ? "" : ", " + note);
            if (good && !cut && ios_[sub].left() && !(*t_)[node].bad) (*t_)[node].type += ", " + std::to_string(ios_[sub].left()) + " of its " + std::to_string(s.size()) + " bytes not read by it";
        } else if (ref.kind == KsTypeRef::kStr || ref.kind == KsTypeRef::kStrz) {
            *out = Val::text(utf8(s, encoding));
            show(node, *out, ref.name + (encoding.empty() ? "" : " " + encoding) + (note.empty() ? "" : ", " + note));
        } else if (ref.kind == KsTypeRef::kBytes) {
            *out = Val::bytes(s);
            show(node, *out, note);
        } else {
            return fail_at(node, at, "a " + ref.name + " has a size of its own");
        }
        if (cut) return fail_at(node, at, short_by);
        if (!good) {
            // (Its size says where what follows it is.)
            if (halted()) return false;
            contain(node, at);
            return true;
        }
        return check(in, a, node, *out, at);
    }

    bool unpacked(const Around& in, const KsProcess& p, std::string_view s, std::string* out) {
        if (p.kind == KsProcess::kOther) return fail("it is packed by " + p.name + ", which only a program of its own can undo");
        if (p.kind == KsProcess::kZlib) {
            z_stream z{};
            if (inflateInit(&z) != Z_OK) return fail("zlib could not be started");
            z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(s.data()));
            z.avail_in = static_cast<uInt>(s.size());
            std::vector<char> buf(65536);
            int rc = Z_OK;
            while (rc == Z_OK && out->size() < kUnpackMost && !stop_.stop_requested()) {
                z.next_out = reinterpret_cast<Bytef*>(buf.data());
                z.avail_out = static_cast<uInt>(buf.size());
                rc = inflate(&z, Z_NO_FLUSH);
                out->append(buf.data(), buf.size() - z.avail_out);
            }
            inflateEnd(&z);
            if (rc == Z_STREAM_END) return true;
            return fail(rc == Z_OK ? "it unpacks to more than 256 MB" : "its zlib data is damaged " + std::to_string(out->size()) + " bytes in");
        }
        Val v;
        if (!eval(p.args[0], in, &v)) return false;
        *out = s;
        if (p.kind == KsProcess::kXor) {
            const std::string key = v.kind == Val::kBytes || v.kind == Val::kText ? std::string(v.s) : v.kind == Val::kInt ? std::string(1, static_cast<char>(v.n)) : std::string();
            if (key.empty()) return fail("xor needs a byte, or bytes");
            for (size_t i = 0; i < out->size(); ++i) (*out)[i] = static_cast<char>((*out)[i] ^ key[i % key.size()]);
            return true;
        }
        if (v.kind != Val::kInt) return fail(p.name + " needs a whole number");
        const int left = static_cast<int>((p.kind == KsProcess::kRotateLeft ? v.n : -v.n) & 7);
        for (char& c : *out) c = static_cast<char>(std::rotl(static_cast<u8>(c), left));
        return true;
    }

    // What `valid` says of a value.
    bool check(Around in, const KsAttr& a, u32 node, const Val& v, u64 at) {
        if (!a.least && !a.most && !a.valid && a.any_of.empty() && !a.in_enum) return true;
        in.it = &v;
        auto wrong = [&](const std::string& why) { return fail_at(node, at, why); };
        Val w;
        if (a.least && !eval(*a.least, in, &w)) return wrong({});
        if (a.least && less(v, w)) return wrong("it is less than " + in_words(w));
        if (a.most && !eval(*a.most, in, &w)) return wrong({});
        if (a.most && less(w, v)) return wrong("it is more than " + in_words(w));
        bool one_of = a.any_of.empty();
        std::string all;
        for (const KsExpr& e : a.any_of) {
            if (!eval(e, in, &w)) return wrong({});
            one_of |= same(v, w);
            if (all.size() < 60) all += (all.empty() ? "" : ", ") + in_words(w);
        }
        if (!one_of) return wrong((a.any_of.size() == 1 ? "it is not " : "it is none of ") + all);
        if (a.in_enum && v.names && !v.names->contains(v.n)) return wrong("it is none of its enum's");
        bool good = true;
        if (a.valid && !yes(*a.valid, in, &good)) return wrong({});
        return good || wrong("it is not what the description says is valid");
    }

    MsgTree* t_;
    std::shared_ptr<const std::string> bytes_;
    std::shared_ptr<const KsFile> file_;
    std::stop_token stop_;
    std::deque<Object> objects_;
    std::deque<Io> ios_;
    std::deque<std::vector<Val>> arrays_;
    std::deque<std::string> owned_;
    std::unordered_map<const KsExpr*, Val> enums_;
    Fault fault_;
    int deep_ = 0;
    int looking_ = 0;  // instances being read: how far the file was read is `seq`'s
};

// Whether a type, or one in it, has something at a place of its own.
bool placed(const KsType& t) {
    return std::ranges::any_of(t.instances, [](const KsAttr& a) { return !a.value; }) || std::ranges::any_of(t.types, [](const auto& in) { return placed(*in.second); });
}

}  // namespace

bool msg_ksy_read(const MsgAsk& ask, MsgTree* out, std::string* why, std::stop_token stop) {
    std::shared_ptr<const KsFile> file = ks_file(ask.description, ask.roots, ask.file, why);
    if (!file) return false;
    out->files = file->files;
    out->elsewhere = placed(file->root) || std::ranges::any_of(file->imported, [](const auto& f) { return placed(f.second->root); });
    auto r = std::make_shared<Ksy>(*out, ask.bytes, std::move(file), out->from, stop);
    r->read();
    out->more = std::move(r);
    return true;
}

}  // namespace blit
