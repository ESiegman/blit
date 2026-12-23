#include "rtleval.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace blit {

namespace {

using Op = RtlExpr::Op;
using Kind = RtlStmt::Kind;

constexpr u32 kGuess = 32;          // a signal's bits where its width cannot be told
constexpr u32 kWidest = 16384;      // more is a memory, whose words are not followed
constexpr u32 kMostElements = 256;  // of an array chosen from by a signal
constexpr size_t kMostSteps = 4'000'000;

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

bool contains_edge(const RtlExpr& e) { return e.op == Op::kEdge || std::ranges::any_of(e.kids, contains_edge); }

bool on_an_edge(const RtlProcess& p) {
    if (std::ranges::any_of(p.events, [](const RtlEvent& v) { return v.edge != RtlEvent::Edge::kNone; })) return true;
    return std::ranges::any_of(p.body, [](const RtlStmt& s) {
        return s.kind == Kind::kIf && std::ranges::any_of(s.arms, [](const RtlArm& a) { return std::ranges::any_of(a.when, contains_edge); });
    });
}

void each_target(const std::vector<RtlStmt>& body, const auto& f) {
    for (const RtlStmt& s : body) {
        if (s.kind == Kind::kAssign)
            for (const RtlExpr& t : s.targets) f(t);
        for (const RtlArm& a : s.arms) each_target(a.body, f);
    }
}

// "[3:2][1]" and "(3downto2)(1)", taken apart: what is in each bracket.
std::vector<std::string> brackets(std::string_view part) {
    std::vector<std::string> out;
    int deep = 0;
    for (const char c : part) {
        if (c == ')' || c == ']') --deep;
        if (deep > 0) out.back() += c;
        if ((c == '(' || c == '[') && deep++ == 0) out.emplace_back();
    }
    return out;
}

// A procedure of a language's own library, which changes no signal.
bool prints(std::string_view task) {
    static constexpr std::string_view kNames[] = {"write", "writeline", "hwrite", "owrite", "bwrite", "swrite", "read", "readline", "hread", "file_open", "file_close", "deallocate", "finish", "stop", "report"};
    const std::string own = lower(task.substr(task.rfind('.') == std::string_view::npos ? 0 : task.rfind('.') + 1));
    return own.starts_with('$') || std::ranges::contains(kNames, own);
}

// Where a bracket's text is cut in two, outside any ( ): the : of a range
// ("+:" and "-:" too), or VHDL's word.
struct Cut {
    size_t at = std::string::npos, len = 0;
    char way = 0;  // ':', '+', '-', or 'd' and 't' (downto, to)
};
Cut cut_of(std::string_view s) {
    int deep = 0, asked = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '(' || c == '[' || c == '{') ++deep;
        else if (c == ')' || c == ']' || c == '}') --deep;
        else if (deep) continue;
        else if (c == '?') ++asked;
        else if (c == ':' && asked) --asked;
        else if (c == ':') {
            if (i && (s[i - 1] == '+' || s[i - 1] == '-')) return {i - 1, 2, s[i - 1]};
            return {i, 1, ':'};
        } else if (i && s.substr(i).starts_with("downto")) return {i, 6, 'd'};
        else if (i && s.substr(i).starts_with("to") && (std::isdigit(static_cast<unsigned char>(s[i - 1])) || s[i - 1] == ')') && i + 2 < s.size()) return {i, 2, 't'};
    }
    return {};
}

}  // namespace

RtlLogic::RtlLogic(const HdlIndex& ix, const std::vector<const RtlFile*>& all, const RtlFile& file, const RtlModule& m, std::map<std::string, std::string> params)
    : ix_(ix), file_(file), m_(m), all_(all), params_(std::move(params)) {
    types_ = file.types;
    for (const RtlFile* f : all_) types_.insert(f->types.begin(), f->types.end());
    // (VHDL leaves an enumeration's bits to the synthesizer: numbered from 0 here.)
    const auto enums = [&](const std::map<std::string, HdlEnum>& all_enums) {
        for (const auto& [type, names] : all_enums) {
            u32 bits = 1;
            while (bits < 32 && u64{1} << bits < names.size()) ++bits;
            types_.try_emplace(lower(type), RtlWidth{{}, {std::to_string(bits - 1) + " downto 0"}, {}, {}});
        }
    };
    if (const auto it = ix_.modules.find(m_.name); it != ix_.modules.end() && it->second.vhdl) {
        enums(it->second.enums);
        enums(ix_.enums);
    }
    const auto target = [&](const RtlExpr& t, const auto& f) {
        const auto go = [&](const auto& self, const RtlExpr& x) -> void {
            if (!x.path.empty() && x.op != Op::kJoin) return f(root_of(x.path));
            for (const RtlExpr& k : x.kids) self(self, k);
        };
        go(go, t);
    };
    for (const RtlAssign& a : m_.assigns) target(a.target, [&](const std::string& root) {
        std::vector<const RtlAssign*>& v = assigned_[root];
        if (v.empty() || v.back() != &a) v.push_back(&a);
    });
    for (const RtlProcess& p : m_.processes) {
        if (p.timed) continue;
        const bool clocked = on_an_edge(p);
        if (clocked) clocks_.push_back(&p);
        each_target(p.body, [&](const RtlExpr& t) {
            target(t, [&](const std::string& root) {
                if (!m_.signals.contains(root) && root.find('.') == std::string::npos) return;  // (its own variable)
                if (clocked) {
                    clocked_.insert(root);
                    return;
                }
                std::vector<const RtlProcess*>& v = combined_[root];
                if (v.empty() || v.back() != &p) v.push_back(&p);
            });
        });
    }
    if (const auto it = ix_.modules.find(m_.name); it != ix_.modules.end())
        for (const HdlInstance& i : it->second.instances) {
            const auto of = ix_.modules.find(i.module);
            for (const auto& [port, conn] : hdl_connections(ix_, i)) {
                if (of != ix_.modules.end() && std::ranges::any_of(of->second.ports, [&, p = port](const HdlPort& x) { return x.name == p && x.dir == "input"; })) continue;
                std::string name;
                for (const char c : it->second.vhdl ? lower(conn.expr) : conn.expr) {
                    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '$') break;
                    name += c;
                }
                if (m_.signals.contains(name)) instances_.emplace(name, i.name);
            }
        }
}

void RtlLogic::hold(std::map<std::string, u64> held) {
    held_ = std::move(held);
    values_.clear(), nexts_.clear(), given_.clear();
    ran_ = false;
}

// ---------------------------------------------------------------- names

std::string RtlLogic::root_of(const std::string& path) const {
    const std::string first = path.substr(0, path.find('.'));
    if (first.size() == path.size()) return path;
    for (const RtlFunction* f : calls_)
        if (f->locals.contains(first) || std::ranges::any_of(f->takes, [&](const auto& t) { return t.first == first; })) return first;
    return m_.signals.contains(first) || m_.locals.contains(first) ? first : path;
}

RtlShape RtlLogic::shape_of(const std::string& root, bool* known) const {
    // (The module's own are the same each time.)
    if (calls_.empty()) {
        if (const auto it = shapes_.find(root); it != shapes_.end()) {
            if (known) *known = it->second.second;
            return it->second.first;
        }
        bool is = false;
        RtlShape s = worked_shape(root, &is);
        if (known) *known = is;
        return shapes_.emplace(root, std::pair{std::move(s), is}).first->second.first;
    }
    return worked_shape(root, known);
}

RtlShape RtlLogic::worked_shape(const std::string& root, bool* known) const {
    const RtlWidth* w = nullptr;
    if (!calls_.empty()) {
        const RtlFunction& f = *calls_.back();
        // (An argument of no size said has what it is called with.)
        if (const auto n = sizes_.find({calls_.size(), root}); n != sizes_.end()) {
            if (known) *known = true;
            return RtlShape{{}, {{static_cast<i64>(n->second) - 1, 0}}, {}, false};
        }
        for (const auto& [n, x] : f.takes)
            if (n == root) w = &x;
        if (const auto it = f.locals.find(root); it != f.locals.end()) w = &it->second;
        if (root == "%return") w = &f.gives;
    }
    if (!w)
        if (const auto it = m_.widths.find(root); it != m_.widths.end()) w = &it->second;
    if (!w)
        if (const auto it = m_.locals.find(root); it != m_.locals.end() && it->second.type != "?") w = &it->second;
    const HdlExpr::Lookup value = const_cast<RtlLogic*>(this)->lookup();
    if (known) *known = true;
    if (w)
        if (std::optional<RtlShape> s = rtl_shape(*w, types_, value)) return *s;
    if (!w)
        if (const auto it = ix_.modules.find(m_.name); it != ix_.modules.end())
            for (const HdlPort& p : it->second.ports)
                if (p.name == root && p.ranged) return RtlShape{{}, {{p.msb, p.lsb}}, {}, false};
    if (!w)
        if (const auto it = m_.signals.find(root); it != m_.signals.end() && !it->second) return {};
    if (known) *known = false;
    RtlShape s;
    s.packed.push_back({kGuess - 1, 0});
    return s;
}

u32 RtlLogic::width(const std::string& name) const {
    const u64 n = shape_of(root_of(name)).all();
    return n > kWidest ? 0 : static_cast<u32>(n);
}

bool RtlLogic::no_bits(const std::string& name) const {
    const auto w = m_.widths.find(root_of(name));
    if (w == m_.widths.end()) return false;
    const HdlExpr::Lookup value = const_cast<RtlLogic*>(this)->lookup();
    const auto none = [&](const std::string& range) {
        const Cut c = cut_of(range);
        if (c.way != 'd' && c.way != 't') return false;
        const std::optional<i64> a = rtl_number(std::string_view(range).substr(0, c.at), types_, value), b = rtl_number(std::string_view(range).substr(c.at + c.len), types_, value);
        return a && b && (c.way == 'd' ? *a < *b : *a > *b);
    };
    return std::ranges::any_of(w->second.packed, none) || std::ranges::any_of(w->second.array, none);
}

bool RtlLogic::width_known(const std::string& name) const {
    bool known = false;
    (void)shape_of(root_of(name), &known);
    return known;
}

std::optional<RtlShape> RtlLogic::shape(const std::string& name) const {
    bool known = false;
    RtlShape s = shape_of(root_of(name), &known);
    return known ? std::optional(std::move(s)) : std::nullopt;
}

RtlLogic::Piece RtlLogic::piece_of(const std::string& root, u32 bit) const {
    bool known = false;
    RtlShape s = shape_of(root, &known);
    Piece p{root, root, 0, known ? static_cast<u32>(std::min<u64>(s.all(), kWidest)) : 0};
    while (s.array.empty() && s.packed.empty() && !s.fields.empty()) {
        const RtlMember* in = nullptr;
        for (const RtlMember& f : s.fields)
            if (bit >= p.at + f.lsb && bit < p.at + f.lsb + f.shape.all()) in = &f;
        if (!in) break;
        p.at += static_cast<u32>(in->lsb), p.width = static_cast<u32>(in->shape.all()), p.path += "." + in->name;
        RtlShape next = in->shape;
        s = std::move(next);
    }
    return p;
}

RtlLogic::Piece RtlLogic::piece(const std::string& path) const {
    const std::string root = root_of(path);
    if (root == path) return {root, root, 0, width_known(root) ? width(root) : 0};
    for (u32 b = 0; b < width(root);) {
        Piece p = piece_of(root, b);
        if (p.path == path) return p;
        b = p.at + std::max(p.width, 1u);
    }
    return {path, root, 0, 0};
}

std::vector<RtlLogic::Piece> RtlLogic::pieces() const {
    std::vector<Piece> out;
    for (const auto& [name, wide] : m_.signals) {
        if (!width_known(name)) continue;
        for (u32 b = 0; b < width(name) && out.size() < 20'000;) {
            Piece p = piece_of(name, b);
            b = p.at + std::max(p.width, 1u);
            out.push_back(std::move(p));
        }
    }
    return out;
}

RtlLogic::Bits RtlLogic::bits(const Piece& p, bool after) {
    const Bits& all = after && is_register(p.root) ? next(p.root) : value(p.root);
    if (p.at + p.width > all.size()) return {};
    return {all.begin() + p.at, all.begin() + p.at + p.width};
}

RtlLogic::Bits RtlLogic::worked_out(std::string_view text) { return file_.expr && !text.empty() ? eval(file_.expr(m_, text), 0, nullptr).b : Bits{}; }

HdlExpr::Lookup RtlLogic::lookup() {
    return [this](const std::string& name, u64* v) {
        if (const auto it = loops_.find(name); it != loops_.end()) return *v = it->second, true;
        const size_t dot = name.rfind('.');
        const std::optional<Value> c = constant(dot == std::string::npos ? name : name.substr(dot + 1));
        const std::optional<u64> n = c ? number_of(*c) : std::nullopt;
        if (n) *v = *n;
        return n.has_value();
    };
}

std::optional<i64> RtlLogic::number(std::string_view text) {
    if (const std::optional<i64> n = rtl_number(text, types_, lookup())) return n;
    // (What only the language's own reader understands: to_integer(x"4").)
    if (!file_.expr || text.empty()) return std::nullopt;
    const std::optional<u64> v = number_of(eval(file_.expr(m_, text), 0, nullptr));
    return v ? std::optional(static_cast<i64>(*v)) : std::nullopt;
}

std::optional<RtlLogic::Value> RtlLogic::constant(const std::string& name) {
    if (const auto it = constants_.find(name); it != constants_.end()) return it->second;
    constants_[name] = std::nullopt;  // (one made from itself has no value)
    std::optional<Value> out;
    const auto from = [&](const std::string& text, const RtlWidth* w) {
        const std::vector<const RtlFunction*> calls = std::exchange(calls_, {});  // (it is the module's, or a package's)
        std::optional<RtlShape> shape;
        if (w && (!w->type.empty() || !w->packed.empty() || !w->array.empty())) shape = rtl_shape(*w, types_, lookup());
        Value v;
        const std::optional<i64> n = rtl_number(text, types_, lookup());
        const RtlExpr e = file_.expr ? file_.expr(m_, text) : RtlExpr{};
        const u32 as = shape ? static_cast<u32>(std::min<u64>(shape->all(), kWidest)) : 0;
        if (e.mark == "each") v = each(e, shape ? &*shape : nullptr, as, nullptr);
        else v = eval(e, as, nullptr);
        if (std::ranges::any_of(v.b, [](Bit b) { return b > BitLogic::kOne; }) && n) v = of_number(static_cast<u64>(*n), as ? as : 32);
        if (std::ranges::all_of(v.b, [](Bit b) { return b <= BitLogic::kOne; }) && !v.b.empty()) {
            if (as) v.b = wide(v, as), v.fill = false;
            out = std::move(v);
        }
        calls_ = calls;
    };
    if (const auto p = params_.find(name); p != params_.end()) {
        const auto w = m_.locals.find(name);
        from(p->second, w == m_.locals.end() ? nullptr : &w->second);
    } else if (const auto v = m_.values.find(name); v != m_.values.end()) {
        const auto w = m_.locals.find(name);
        from(v->second, w == m_.locals.end() ? nullptr : &w->second);
    }
    if (!out)
        if (const auto it = ix_.modules.find(m_.name); it != ix_.modules.end())
            for (const HdlParam& p : it->second.params)
                if (p.name == name && !p.value.empty()) from(p.value, nullptr);
    if (!out)
        for (const RtlFile* f : all_)
            if (const auto c = f->constants.find(name); !out && c != f->constants.end()) from(c->second.value, &c->second.width);
    if (!out) {
        const auto of = [&](const std::map<std::string, HdlEnum>& enums) {
            for (const auto& [type, names] : enums)
                for (const auto& [value, n] : names)
                    if (!out && (n == name || (vhdl_source_name(ix_.modules.contains(m_.name) ? ix_.modules.at(m_.name).at.file : std::string()) && lower(n) == name))) out = of_number(value, kGuess);
        };
        if (const auto it = ix_.modules.find(m_.name); it != ix_.modules.end()) of(it->second.enums);
        of(ix_.enums);
    }
    return constants_[name] = out;
}

// One step into a name's part, all of `e.part` and the fields after its root.
// A signal's own range, or a type's: p'range.
std::optional<RtlRange> RtlLogic::range_like(const std::string& name) const {
    bool known = false;
    const RtlShape s = shape_of(name, &known);
    const std::vector<RtlRange>& dims = s.array.empty() ? s.packed : s.array;
    return known && !dims.empty() ? std::optional(dims[0]) : std::nullopt;
}

bool RtlLogic::step_in(const RtlExpr& e, const std::vector<std::string>& fields, Part* p, Env* env) {
    const std::vector<std::string> parts = brackets(e.part);
    size_t field = 0, kid = 0;
    const auto size = [](const RtlShape& s) { return static_cast<u32>(std::min<u64>(s.all(), kWidest * 2)); };
    for (size_t i = 0; i < parts.size() || field < fields.size();) {
        const bool dims = !p->shape.array.empty() || !p->shape.packed.empty();
        if (!dims || i >= parts.size()) {
            if (field >= fields.size()) return false;
            const auto f = std::ranges::find(p->shape.fields, fields[field++], &RtlMember::name);
            if (f == p->shape.fields.end()) return false;
            u64 at = 0;
            for (const RtlMember& x : p->shape.fields) at = std::max(at, x.lsb);
            // (A record's fields have places of their own only in a packed one: here they are one after another either way.)
            p->at += static_cast<u32>(f->lsb);
            RtlShape in = f->shape;
            p->shape = std::move(in);
            p->width = size(p->shape);
            continue;
        }
        const std::string& text = parts[i++];
        const RtlRange r = p->shape.array.empty() ? p->shape.packed.front() : p->shape.array.front();
        RtlShape rest = p->shape;
        if (rest.array.empty()) rest.packed.erase(rest.packed.begin());
        else rest.array.erase(rest.array.begin());
        const u32 each = size(rest);
        Cut cut = cut_of(text);
        const auto kid_value = [&]() -> Value { return kid < e.kids.size() ? eval(e.kids[kid++], 0, env) : Value{}; };
        const Value a = kid_value();
        // (An integer has a sign: SIZE-1 of a SIZE that is 0.)
        const auto whole = [](const Value& v) -> std::optional<i64> {
            const std::optional<u64> n = number_of(v);
            if (!n || v.b.empty()) return std::nullopt;
            return v.b.size() == 32 ? i64{static_cast<i32>(static_cast<u32>(*n))} : static_cast<i64>(*n);
        };
        std::optional<i64> first = whole(a);
        std::optional<RtlRange> like;  // (another's: d(p'range))
        if (const size_t tick = text.find("'range"); tick != std::string::npos) {
            like = range_like(text.substr(0, tick));
            if (!like) return false;
            first = like->left, cut = {0, 0, 'd'};
        }
        if (!first) first = number(cut.at == std::string::npos ? std::string_view(text) : std::string_view(text).substr(0, cut.at));
        if (cut.at != std::string::npos) {
            const std::string_view after = std::string_view(text).substr(cut.at + cut.len);
            std::optional<i64> last;
            if (like) last = like->right;
            else if (cut.way == 'd' || cut.way == 't')
                last = whole(kid_value());
            if (!last) last = number(after);
            if (!last || (!first && cut.way != '+' && cut.way != '-')) return false;
            if (first && ((cut.way == 'd' && *first < *last) || (cut.way == 't' && *first > *last))) {  // (none of it: -1 downto 0)
                p->width = 0;
                return i >= parts.size() && field >= fields.size();
            }
            i64 low = 0, high = 0;
            const auto ends = [&](i64 base) {
                if (cut.way == '+') low = base, high = base + *last - 1;
                else if (cut.way == '-') low = base - *last + 1, high = base;
                else low = std::min(base, *last), high = std::max(base, *last);
            };
            if (first) {
                ends(*first);
                // (Bits past the top of what it is part of: nothing is kept in them.)
                if (r.holds(low) && !r.holds(high) && r.left >= r.right && each == 1 && i >= parts.size()) p->past = static_cast<u32>(high - r.left), high = r.left;
                if (!r.holds(low) || !r.holds(high)) return false;
                p->at += static_cast<u32>(std::min(r.above(low), r.above(high))) * each;
                p->width = static_cast<u32>(high - low + 1) * each;
            } else {  // (a part whose place a signal chooses)
                if (!p->either.empty() || r.count() > kMostElements || *last < 1) return false;
                for (u64 k = 0; k < r.count(); ++k) {
                    ends(r.at(k));
                    if (!r.holds(low) || !r.holds(high) || r.at(k) < 0) continue;
                    p->either.emplace_back(equal(a.b, of_number(static_cast<u64>(r.at(k)), static_cast<u32>(a.b.size())).b), static_cast<u32>(std::min(r.above(low), r.above(high))) * each);
                }
                p->width = static_cast<u32>(*last) * each;
            }
            RtlShape now = rest;
            now.packed.insert(now.packed.begin(), {static_cast<i64>(p->width / std::max(each, 1u)) - 1, 0});
            if (!p->shape.array.empty()) now.array.insert(now.array.begin(), now.packed.front()), now.packed.erase(now.packed.begin());
            p->shape = std::move(now);
            continue;
        }
        if (first) {
            if (!r.holds(*first)) return false;
            p->at += static_cast<u32>(std::min<u64>(r.above(*first) * each, kWidest * 2));
        } else {
            if (kid - 1 < e.kids.size()) note(a, e.kids[kid - 1], std::nullopt, env);
            if (!p->either.empty() || r.count() > kMostElements || a.b.empty()) return false;
            for (u64 k = 0; k < r.count(); ++k) {
                const i64 index = r.at(k);
                if (index < 0 || (a.b.size() < 63 && static_cast<u64>(index) >> a.b.size())) continue;
                p->either.emplace_back(equal(a.b, of_number(static_cast<u64>(index), static_cast<u32>(a.b.size())).b), static_cast<u32>(k) * each);
            }
        }
        p->shape = std::move(rest);
        p->width = each;
    }
    return true;
}

RtlLogic::Part RtlLogic::part_of(const RtlExpr& e, Env* env) {
    Part p;
    p.root = root_of(e.path);
    p.shape = shape_of(p.root);
    p.width = static_cast<u32>(std::min<u64>(p.shape.all(), kWidest * 2));
    std::vector<std::string> fields;
    for (size_t at = p.root.size(); at < e.path.size();) {
        const size_t dot = std::min(e.path.find('.', at + 1), e.path.size());
        fields.push_back(e.path.substr(at + 1, dot - at - 1));
        at = dot;
    }
    p.known = p.width <= kWidest && step_in(e, fields, &p, env) && p.width > 0;
    return p;
}

// ---------------------------------------------------------------- numbers and variables

RtlLogic::Value RtlLogic::of_number(u64 v, u32 width) const {
    Value out;
    for (u32 i = 0; i < width; ++i) out.b.push_back(i < 64 && (v >> i & 1) ? BitLogic::kOne : BitLogic::kZero);
    return out;
}

std::optional<u64> RtlLogic::number_of(const Value& v) {
    u64 n = 0;
    if (v.b.empty() || v.fill) return v.fill && v.b[0] == BitLogic::kZero ? std::optional<u64>(0) : std::nullopt;
    for (size_t i = 0; i < v.b.size(); ++i) {
        if (v.b[i] > BitLogic::kOne || (i >= 64 && v.b[i])) return std::nullopt;
        if (v.b[i]) n |= u64{1} << i;
    }
    return n;
}

RtlLogic::Bits RtlLogic::wide(const Value& v, u32 width) const {
    Bits b = v.b;
    b.resize(width, v.fill && !v.b.empty() ? v.b[0] : BitLogic::kZero);
    return b;
}

u32 RtlLogic::group() {
    if (groups_ < 0x3fff) return groups_++;
    doubt("the module is too large to follow");
    return groups_;
}

u32 RtlLogic::leaf_of(const std::string& name, u32 bit) {
    const auto known = leaf_group_.find(name);
    const u32 of = known != leaf_group_.end() ? known->second : leaf_group_[name] = group();
    const u32 v = var_of(of, bit);
    const auto [it, fresh] = leaves_.try_emplace(v);
    if (fresh) {
        it->second.name = name, it->second.bit = bit;
        if (const auto i = instances_.find(name); i != instances_.end() && !clocked_.contains(name)) it->second.why = "it comes from the instance " + i->second;
    }
    return v;
}

RtlLogic::Bits RtlLogic::leaves_of(const std::string& name, u32 width) {
    Bits out;
    for (u32 i = 0; i < width; ++i) out.push_back(logic_.var(leaf_of(name, i)));
    return out;
}

RtlLogic::Bits RtlLogic::present(const std::string& name) {
    const std::string root = root_of(name);
    Bits b = leaves_of(root, std::min(static_cast<u32>(std::min<u64>(shape_of(root).all(), kWidest)), kWidest));
    return b;
}

// Bits of what is not followed: the same ones for the same thing made of the same bits.
RtlLogic::Value RtlLogic::unknown(const std::string& why, const std::vector<Value>& from, u32 width) {
    std::vector<Bit> made;
    for (const Value& v : from) made.insert(made.end(), v.b.begin(), v.b.end());
    Value out;
    const auto known = unknown_group_.find({why, made});
    const u32 of = known != unknown_group_.end() ? known->second : unknown_group_[{why, made}] = group();
    for (u32 i = 0; i < (width ? width : 32); ++i) {
        const auto [it, fresh] = leaves_.try_emplace(var_of(of, i));
        if (fresh) it->second.bit = i, it->second.why = why, it->second.from = made;
        out.b.push_back(logic_.var(it->first));
    }
    return out;
}

const std::set<u32>& RtlLogic::depends(Bit b) {
    const auto [it, fresh] = depends_.try_emplace(b);
    std::set<u32>& out = it->second;
    if (!fresh) return out;
    std::vector<Bit> todo{b};
    std::set<Bit> seen;
    while (!todo.empty()) {
        const Bit x = todo.back();
        todo.pop_back();
        if (!seen.insert(x).second) continue;
        for (const u32 v : logic_.of(x))
            if (out.insert(v).second) todo.insert(todo.end(), leaves_.at(v).from.begin(), leaves_.at(v).from.end());
    }
    return out;
}

// A number as written, in either language; `any`: its bits that match any
// (z, ? and VHDL's -).
std::optional<RtlLogic::Value> RtlLogic::literal(const std::string& text, std::vector<bool>* any) const {
    std::string s;
    for (const char c : lower(text))
        if (c != '_' && c != ' ') s += c;
    if (s.empty()) return std::nullopt;
    if (s == "true" || s == "false") return of_number(s == "true", 1);
    const auto digits = [&](std::string_view d, u32 bits, std::optional<u32> width) -> std::optional<Value> {
        Value v;
        for (size_t i = d.size(); i-- > 0;) {
            const char c = d[i];
            const int n = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' && bits == 4 ? c - 'a' + 10 : c == 'h' && bits == 1 ? 1 : c == 'l' && bits == 1 ? 0 : -1;
            if (n >= 1 << bits) return std::nullopt;
            const bool wild = n < 0;
            if (wild && std::string_view("xz?-uw").find(c) == std::string_view::npos) return std::nullopt;
            for (u32 k = 0; k < bits; ++k) {
                v.b.push_back(!wild && (n >> k & 1) ? BitLogic::kOne : BitLogic::kZero);
                if (any) any->push_back(wild);
            }
        }
        if (width) {
            const bool on = any && !any->empty() && any->back();
            v.b.resize(*width, BitLogic::kZero);
            if (any) any->resize(*width, on);
        }
        return v;
    };
    // VHDL's: '1', "0101", x"1f", 8x"1f", 16#1f#.
    if (s.size() == 3 && s[0] == '\'' && s[2] == '\'') return digits(s.substr(1, 1), 1, std::nullopt);
    if (const size_t q = s.find('"'); q != std::string::npos && s.back() == '"' && s.size() > q + 1) {
        const std::string in = s.substr(q + 1, s.size() - q - 2);
        std::optional<u32> width;
        size_t base = 0;
        while (base < q && std::isdigit(static_cast<unsigned char>(s[base]))) width = width.value_or(0) * 10 + static_cast<u32>(s[base++] - '0');
        while (base < q && (s[base] == 'u' || s[base] == 's')) ++base;
        const char b = base < q ? s[base] : 'b';
        return digits(in, b == 'x' ? 4 : b == 'o' ? 3 : 1, width);
    }
    if (const size_t h = s.find('#'); h != std::string::npos) {
        const size_t e = s.find('#', h + 1);
        const std::string base = s.substr(0, h);
        if (e == std::string::npos || (base != "16" && base != "2" && base != "8")) return std::nullopt;
        std::optional<Value> v = digits(s.substr(h + 1, e - h - 1), base == "16" ? 4 : base == "8" ? 3 : 1, 32);
        return v;
    }
    // Verilog's: '0, '1, 8'hff, 'd4, 12.
    if (const size_t q = s.find('\''); q != std::string::npos) {
        std::string rest = s.substr(q + 1);
        if (!rest.empty() && rest[0] == 's') rest.erase(0, 1);
        if (rest.size() == 1) {
            if (rest[0] != '0' && rest[0] != '1') return std::nullopt;
            Value v = of_number(rest[0] == '1', 1);
            v.fill = true;
            return v;
        }
        u32 width = 32;
        if (q > 0) {
            width = 0;
            for (const char c : std::string_view(s).substr(0, q)) {
                if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
                width = std::min(width * 10 + static_cast<u32>(c - '0'), kWidest);
            }
        }
        const char b = rest.empty() ? 0 : rest[0];
        if (b == 'h' || b == 'b' || b == 'o') return digits(std::string_view(rest).substr(1), b == 'h' ? 4 : b == 'o' ? 3 : 1, width);
        if (b != 'd') return std::nullopt;
        u64 v = 0;
        for (const char c : std::string_view(rest).substr(1)) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
            v = v * 10 + static_cast<u64>(c - '0');
        }
        return of_number(v, width);
    }
    u64 v = 0;
    if (!HdlExpr::literal(s, &v)) return std::nullopt;
    return of_number(v, v >> 32 ? 64 : 32);
}

// ---------------------------------------------------------------- expressions

RtlLogic::Bit RtlLogic::truth(const Value& v) {
    Bit out = BitLogic::kZero;
    for (const Bit b : v.b) out = logic_.either(out, b);
    return out;
}

RtlLogic::Bit RtlLogic::equal(const Bits& a, const Bits& b) {
    Bit out = BitLogic::kOne;
    for (size_t i = std::max(a.size(), b.size()); i-- > 0 && out != BitLogic::kZero;)
        out = logic_.both(out, logic_.no(logic_.differ(i < a.size() ? a[i] : BitLogic::kZero, i < b.size() ? b[i] : BitLogic::kZero)));
    return out;
}

RtlLogic::Bit RtlLogic::less(const Bits& a, const Bits& b, bool or_equal) {
    Bit out = or_equal ? BitLogic::kOne : BitLogic::kZero;
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
        const Bit x = i < a.size() ? a[i] : BitLogic::kZero, y = i < b.size() ? b[i] : BitLogic::kZero;
        out = logic_.choose(logic_.differ(x, y), y, out);
    }
    return out;
}

RtlLogic::Bits RtlLogic::shifted(const Bits& a, i64 by, u32 width) const {
    Bits out(width, BitLogic::kZero);
    for (size_t i = 0; i < a.size(); ++i)
        if (const i64 to = static_cast<i64>(i) + by; to >= 0 && to < static_cast<i64>(width)) out[static_cast<size_t>(to)] = a[i];
    return out;
}

RtlLogic::Value RtlLogic::eval(const RtlExpr& e, u32 as, Env* env) {
    if (++steps_ > kMostSteps) return unknown("the module is too large to follow", {}, as);
    const auto kid = [&](size_t i, u32 w = 0) { return i < e.kids.size() ? eval(e.kids[i], w, env) : Value{}; };
    const auto kids = [&] {
        std::vector<Value> v;
        for (size_t i = 0; i < e.kids.size(); ++i) v.push_back(kid(i));
        return v;
    };
    // A name's value with its part taken.
    const auto part = [&](const Bits& whole, const Part& p) {
        Value v;
        if (p.either.empty()) {
            if (p.at + p.width > whole.size()) return unknown(e.shown + " is outside what it is part of", {}, p.width);
            v.b.assign(whole.begin() + p.at, whole.begin() + p.at + p.width);
            v.b.resize(p.width + p.past, BitLogic::kZero);
            return v;
        }
        v.b.assign(p.width, BitLogic::kZero);
        for (const auto& [when, at] : p.either)
            for (u32 i = 0; i < p.width && when != BitLogic::kZero; ++i)
                if (p.at + at + i < whole.size()) v.b[i] = logic_.choose(when, whole[p.at + at + i], v.b[i]);
        return v;
    };
    switch (e.op) {
        case Op::kConst: {
            if (const size_t tick = e.path.find('\''); tick != std::string::npos) {  // (x'length)
                bool known = false;
                const RtlShape s = shape_of(e.path.substr(0, tick), &known);
                const std::string what = e.path.substr(tick + 1);
                const std::vector<RtlRange>& dims = s.array.empty() ? s.packed : s.array;
                if (!known || dims.empty()) return unknown(e.path, {}, as);
                const RtlRange& r = dims[0];
                const i64 v = what == "left" ? r.left : what == "right" ? r.right : what == "high" ? std::max(r.left, r.right) : what == "low" ? std::min(r.left, r.right) : static_cast<i64>(r.count());
                return of_number(static_cast<u64>(v), 32);
            }
            if (!e.path.empty()) {
                if (const auto it = loops_.find(e.path); it != loops_.end()) return of_number(it->second, 32);
                const std::optional<Value> c = constant(e.path.substr(e.path.rfind('.') == std::string::npos ? 0 : e.path.rfind('.') + 1));
                if (!c) return unknown("the value of " + e.path + " is not known", {}, as);
                if (e.part.empty()) return *c;
                Part p;
                bool known = false;
                p.shape = shape_of(e.path, &known);
                if (!known || p.shape.all() != c->b.size()) p.shape = {}, p.shape.packed.push_back({static_cast<i64>(c->b.size()) - 1, 0});
                p.width = static_cast<u32>(c->b.size());
                if (!step_in(e, {}, &p, env)) return unknown(e.shown + " cannot be worked out", {}, as);
                return part(c->b, p);
            }
            if (std::optional<Value> v = literal(e.shown)) return *v;
            return unknown("the value " + e.shown, {}, as);
        }
        case Op::kSignal: {
            // (A loop's variable, also one that is declared as a signal.)
            if (const auto it = loops_.find(e.path); it != loops_.end() && e.part.empty()) return of_number(it->second, 32);
            const Part p = part_of(e, env);
            if (compared_ && p.known && p.width == 1 && p.either.empty() && !e.part.empty()) {  // (one bit of it decides: if (addr[2]))
                Value v;
                v.b = {read(p.root, env)[std::min<size_t>(p.at, width(p.root) - 1)]};
                note(v, e, 1, env);
            }
            if (!p.known) return unknown((e.shown.empty() ? e.path : e.shown) + (width(p.root) ? " cannot be placed in " + p.root : " is in a memory"), {}, as);
            return part(read(p.root, env), p);
        }
        case Op::kNot: {
            if (e.mark == "!") {
                Value v;
                v.b.push_back(logic_.no(truth(kid(0))));
                return v;
            }
            Value v = kid(0, as);
            if (!v.fill) v.b = wide(v, std::max<u32>(as, static_cast<u32>(v.b.size())));
            for (Bit& b : v.b) b = logic_.no(b);
            return v;
        }
        case Op::kAnd:
        case Op::kOr:
        case Op::kOther: return two(e, as, env);
        case Op::kChoose: {
            const Bit c = truth(kid(0));
            if (c <= BitLogic::kOne) return kid(c ? 1 : 2, as);
            Value a = kid(1, as), b = kid(2, as);
            if (a.fill && b.fill) return a.b[0] = logic_.choose(c, a.b[0], b.b[0]), a;
            const u32 w = std::max({as, static_cast<u32>(a.fill ? 0 : a.b.size()), static_cast<u32>(b.fill ? 0 : b.b.size())});
            Value v;
            const Bits x = wide(a, w), y = wide(b, w);
            for (u32 i = 0; i < w; ++i) v.b.push_back(logic_.choose(c, x[i], y[i]));
            return v;
        }
        case Op::kJoin: {
            Value v;
            for (size_t i = e.kids.size(); i-- > 0;) {
                const Value k = kid(i);
                v.b.insert(v.b.end(), k.b.begin(), k.b.end());
            }
            return v;
        }
        case Op::kEdge: return of_number(1, 1);
        case Op::kUnknown: break;
    }
    if (e.mark == "call") return call(e, as, env);
    if (e.mark == "each") return each(e, nullptr, as, env);
    if (e.mark == "repeat") {
        const std::optional<u64> n = number_of(kid(0));
        const Value v = kid(1);
        if (!n || *n * v.b.size() > kWidest) return unknown("how many times it is repeated is not known", kids(), as);
        Value out;
        for (u64 i = 0; i < *n; ++i) out.b.insert(out.b.end(), v.b.begin(), v.b.end());
        return out;
    }
    if (e.mark == "cast") {
        Value v = kid(0, as);
        const std::string to = lower(e.path);
        if (e.kids.size() != 1) return unknown("the cast to " + e.path, kids(), as);
        if (to == "signed" || to == "unsigned" || to == "std_logic_vector" || to == "std_ulogic_vector" || to == "const") return v;
        std::optional<u64> width;
        if (types_.contains(e.path)) {
            if (const std::optional<RtlShape> s = rtl_shape(RtlWidth{e.path, {}, {}, {}}, types_, lookup())) width = s->all();
        } else if (const std::optional<i64> n = number(e.path); n && *n > 0) {
            width = static_cast<u64>(*n);
        }
        if (!width || *width > kWidest) return unknown("the cast to " + e.path, {v}, as);
        return {wide(v, static_cast<u32>(*width)), false};
    }
    if (!e.path.empty() && e.mark.empty()) {
        if (const auto it = loops_.find(e.path); it != loops_.end() && e.part.empty()) return of_number(it->second, 32);
        const std::string root = root_of(e.path);
        const bool local = [&] {
            for (const Env* x = env; x; x = x->up)
                if (x->now.contains(root)) return true;
            return false;
        }();
        if (!local && e.part.empty())
            if (const std::optional<Value> c = constant(e.path.substr(e.path.rfind('.') == std::string::npos ? 0 : e.path.rfind('.') + 1))) return *c;
        const Part p = part_of(e, env);
        if (!p.known) return unknown(e.shown + " cannot be worked out", {}, as);
        return part(read(root, env), p);
    }
    return unknown(e.shown.empty() ? "an expression that is not followed" : e.shown + " is not followed", kids(), as);
}

RtlLogic::Value RtlLogic::two(const RtlExpr& e, u32 as, Env* env) {
    std::string op = e.mark;
    if (op.empty()) op = e.op == Op::kAnd ? "&" : e.op == Op::kOr ? "|" : "";
    Value out;
    if (op.empty() || e.kids.empty()) {
        std::vector<Value> v;
        for (const RtlExpr& k : e.kids) v.push_back(eval(k, 0, env));
        return unknown("an operator that is not followed", v, as);
    }
    if (op == "select") {  // (with x select: the first whose choice it is)
        const Value of = eval(e.kids[0], 0, env);
        Bit left = BitLogic::kOne;
        std::optional<Value> all;
        for (size_t i = 1; i < e.kids.size() && i < e.names.size();) {
            const Value v = eval(e.kids[i++], as, env);
            Bit when = BitLogic::kZero;
            for (; i < e.names.size() && !e.names[i].empty(); ++i) when = e.names[i] == "others" ? BitLogic::kOne : logic_.either(when, matches(of, e.kids[i], "case", env));
            when = logic_.both(when, left);
            left = logic_.both(left, logic_.no(when));
            if (when == BitLogic::kZero) continue;
            if (!all) {
                all = v;
                continue;
            }
            const u32 w = std::max({as, static_cast<u32>(v.fill ? 0 : v.b.size()), static_cast<u32>(all->fill ? 0 : all->b.size())});
            const Bits x = wide(v, w), y = wide(*all, w);
            all->b.clear(), all->fill = false;
            for (u32 k = 0; k < w; ++k) all->b.push_back(logic_.choose(when, x[k], y[k]));
        }
        return all ? *all : unknown("a choice that is not followed", {of}, as);
    }
    if (e.kids.size() == 1 && op.size() > 1 && op[0] == '1') {
        const std::string one = op.substr(1);
        if (one == "+") return eval(e.kids[0], as, env);
        const Value v = eval(e.kids[0], one == "-" ? as : 0, env);
        if (one == "-") {
            const std::optional<u64> n = number_of(v);
            const u32 w = std::max<u32>(as, static_cast<u32>(v.b.size()));
            return n ? of_number(0 - *n, w) : unknown("arithmetic", {v}, w);
        }
        Bit b = one.ends_with("&") ? BitLogic::kOne : BitLogic::kZero;
        for (const Bit x : v.b) b = one.ends_with("&") ? logic_.both(b, x) : one.ends_with("|") ? logic_.either(b, x) : logic_.differ(b, x);
        out.b.push_back(one[0] == '~' ? logic_.no(b) : b);
        return out;
    }
    if (e.kids.size() != 2) return unknown("an operator that is not followed", {}, as);
    if (op == "&&" || op == "||") {
        const Bit a = truth(eval(e.kids[0], 0, env));
        if (a == (op == "&&" ? BitLogic::kZero : BitLogic::kOne)) return out.b.push_back(a), out;
        const Bit b = truth(eval(e.kids[1], 0, env));
        out.b.push_back(op == "&&" ? logic_.both(a, b) : logic_.either(a, b));
        return out;
    }
    const bool compares = op == "==" || op == "!=" || op == "===" || op == "!==" || op == "==?" || op == "!=?" || op == "?=" || op == "<" || op == ">" || op == "<=" || op == ">=";
    const bool shifts = op.starts_with("<<") || op.starts_with(">>");
    const u32 into = compares ? 0 : as;
    Value a = eval(e.kids[0], into, env), b = eval(e.kids[1], shifts ? 0 : into, env);
    if (shifts) {
        const u32 w = std::max<u32>(as, static_cast<u32>(a.b.size()));
        const bool left = op[0] == '<';
        if (const std::optional<u64> n = number_of(b)) return {shifted(wide(a, w), left ? static_cast<i64>(std::min<u64>(*n, w)) : -static_cast<i64>(std::min<u64>(*n, w)), w), false};
        if (w > 256) return unknown("a shift", {a, b}, w);
        note(b, e.kids[1], std::nullopt, env);
        out.b.assign(w, BitLogic::kZero);
        const Bits from = wide(a, w);
        for (u32 n = 0; n < w; ++n) {
            const Bit when = equal(b.b, of_number(n, std::max<u32>(static_cast<u32>(b.b.size()), 9)).b);
            const Bits x = shifted(from, left ? static_cast<i64>(n) : -static_cast<i64>(n), w);
            for (u32 i = 0; i < w && when != BitLogic::kZero; ++i) out.b[i] = logic_.choose(when, x[i], out.b[i]);
        }
        return out;
    }
    // (Each side as wide as the other: ~b in a & ~b is as wide as a.)
    const u32 w = std::max({into, static_cast<u32>(a.fill ? 1 : a.b.size()), static_cast<u32>(b.fill ? 1 : b.b.size())});
    if (!a.fill && a.b.size() < w && into < w) a = eval(e.kids[0], w, env);
    if (!b.fill && b.b.size() < w && into < w) b = eval(e.kids[1], w, env);
    const Bits x = wide(a, w), y = wide(b, w);
    const Value vx{x, false}, vy{y, false};
    const std::optional<u64> nx = number_of(vx), ny = number_of(vy);
    if (compares) {
        if (ny && !nx) note(a, e.kids[0], ny, env);
        if (nx && !ny) note(b, e.kids[1], nx, env);
        Bit r = BitLogic::kZero;
        if (op.find('=') != std::string::npos && op[0] != '<' && op[0] != '>') {
            if (op.find('?') != std::string::npos && e.kids[1].op == Op::kConst) r = matches(vx, e.kids[1], "casez", env);
            else if (!nx && !ny && w > 12) return unknown("a comparison of two signals", {vx, vy}, 1);
            else r = equal(x, y);
            if (op[0] == '!') r = logic_.no(r);
        } else {
            if (!nx && !ny) return unknown("a comparison of two signals", {vx, vy}, 1);
            r = op[0] == '<' ? less(x, y, op == "<=") : less(y, x, op == ">=");
        }
        out.b.push_back(r);
        return out;
    }
    if (op == "&" || op == "|" || op == "^" || op == "~^" || op == "^~" || op == "~&" || op == "~|") {
        const char o = op == "~^" || op == "^~" ? '^' : op.back();
        for (u32 i = 0; i < w; ++i) {
            const Bit r = o == '&' ? logic_.both(x[i], y[i]) : o == '|' ? logic_.either(x[i], y[i]) : logic_.differ(x[i], y[i]);
            out.b.push_back(op.size() > 1 ? logic_.no(r) : r);
        }
        out.fill = a.fill && b.fill;
        return out;
    }
    if (nx && ny) {
        if (op == "+") return of_number(*nx + *ny, w);
        if (op == "-") return of_number(*nx - *ny, w);
        if (op == "*") return of_number(*nx * *ny, w);
        if (op == "/" && *ny) return of_number(*nx / *ny, w);
        if (op == "%" && *ny) return of_number(*nx % *ny, w);
        if (op == "**" && *ny < 64) {
            u64 r = 1;
            for (u64 i = 0; i < *ny; ++i) r *= *nx;
            return of_number(r, w);
        }
    }
    if ((op == "+" || op == "-") && (nx || ny) && w <= 64) {
        // (a - n as a + ~n + 1.)
        const bool minus = op == "-";
        Bit carry = minus ? BitLogic::kOne : BitLogic::kZero;
        for (u32 i = 0; i < w; ++i) {
            const Bit p = x[i], q = minus ? logic_.no(y[i]) : y[i], half = logic_.differ(p, q);
            out.b.push_back(logic_.differ(half, carry));
            carry = logic_.choose(half, carry, p);
        }
        return out;
    }
    return unknown("arithmetic", {vx, vy}, w);
}

RtlLogic::Value RtlLogic::call(const RtlExpr& e, u32 as, Env* env) {
    const std::string name = e.path.substr(e.path.rfind('.') == std::string::npos ? 0 : e.path.rfind('.') + 1), low = lower(name);
    // The language's own: what makes one type of another, sizes, reductions and shifts.
    static const std::set<std::string_view> kSame = {
        "signed", "unsigned", "$signed", "$unsigned", "$isunknown_", "std_logic_vector", "std_ulogic_vector", "to_integer", "conv_integer", "to_01", "to_x01", "to_ux01", "to_stdlogicvector",
        "to_stdulogicvector", "to_slv", "to_suv", "to_bitvector", "to_stdulogic", "to_bit", "std_logic", "std_ulogic", "integer", "natural", "bit_vector", "to_unsigned", "to_signed", "resize",
        "conv_std_logic_vector", "conv_unsigned", "ext"};
    std::vector<Value> takes;
    const RtlFunction* f = nullptr;
    if (const auto it = m_.functions.find(e.path); it != m_.functions.end()) f = &it->second;
    for (size_t i = 0; !f && i < all_.size(); ++i)
        if (const auto it = all_[i]->functions.find(name); it != all_[i]->functions.end()) f = &it->second;
    if (!f) {
        for (const RtlExpr& k : e.kids) takes.push_back(eval(k, 0, env));
        if (kSame.contains(low) && !takes.empty()) {
            if (takes.size() == 1) return takes[0];
            if (const std::optional<u64> w = number_of(takes[1]); w && *w <= kWidest) return {wide(takes[0], static_cast<u32>(*w)), false};
        }
        if ((low == "and_reduce" || low == "or_reduce" || low == "xor_reduce") && takes.size() == 1) {
            Bit b = low[0] == 'a' ? BitLogic::kOne : BitLogic::kZero;
            for (const Bit x : takes[0].b) b = low[0] == 'a' ? logic_.both(b, x) : low[0] == 'o' ? logic_.either(b, x) : logic_.differ(b, x);
            return {{b}, false};
        }
        if ((low == "shift_left" || low == "shift_right") && takes.size() == 2) {
            const u32 w = static_cast<u32>(takes[0].b.size());
            if (const std::optional<u64> n = number_of(takes[1])) return {shifted(takes[0].b, low == "shift_left" ? static_cast<i64>(std::min<u64>(*n, w)) : -static_cast<i64>(std::min<u64>(*n, w)), w), false};
        }
        if (low == "$clog2" && takes.size() == 1)
            if (const std::optional<u64> n = number_of(takes[0])) {
                u64 r = 0;
                while (r < 63 && (u64{1} << r) < *n) ++r;
                return of_number(r, 32);
            }
        if (low == "$bits" && e.kids.size() == 1 && !takes[0].b.empty()) return of_number(takes[0].b.size(), 32);
        // (A constant's part in VHDL is written as a call is.)
        if (const std::optional<Value> c = constant(name); c && !e.part.empty()) {
            RtlExpr again = e;
            again.op = Op::kConst, again.mark.clear();
            return eval(again, as, env);
        }
        return unknown("the function " + e.path + " is not in the sources", takes, as);
    }
    if (calls_.size() > 8 || f->takes.size() < e.kids.size()) return unknown("the function " + e.path, {}, as);
    Env own;
    for (size_t i = 0; i < f->takes.size(); ++i) {
        bool known = false;
        calls_.push_back(f);
        const u64 w = shape_of(f->takes[i].first, &known).all();
        calls_.pop_back();
        const Value v = i < e.kids.size() ? eval(e.kids[i], known ? static_cast<u32>(std::min<u64>(w, kWidest)) : 0, env) : unknown("an argument left out", {}, 1);
        own.now[f->takes[i].first] = known ? wide(v, static_cast<u32>(std::min<u64>(w, kWidest))) : v.b;
        if (!known && !v.b.empty() && !v.fill) sizes_[{calls_.size() + 1, f->takes[i].first}] = static_cast<u32>(v.b.size());
        else sizes_.erase({calls_.size() + 1, f->takes[i].first});
        takes.push_back(v);
    }
    calls_.push_back(f);
    const std::map<std::string, u64> loops = std::exchange(loops_, {});
    const bool clocked = std::exchange(in_clocked_, false);
    bool known = false;
    const u32 w = static_cast<u32>(std::min<u64>(shape_of("%return", &known).all(), kWidest));
    own.now["%done"] = {BitLogic::kZero};
    run(f->body, &own);
    in_clocked_ = clocked, loops_ = loops;
    std::erase_if(sizes_, [&](const auto& s) { return s.first.first >= calls_.size(); });
    calls_.pop_back();
    const auto got = own.now.find("%return"), named = own.now.find(name);
    Value out;
    if (got != own.now.end()) out.b = got->second;
    else if (named != own.now.end()) out.b = named->second;
    else return unknown("the function " + e.path, takes, as);
    if (known) out.b = wide(out, w);
    return out;
}

// An aggregate: '{a, b}, '{default: 0}, (0 => a, others => '0').
RtlLogic::Value RtlLogic::each(const RtlExpr& e, const RtlShape* to, u32 as, Env* env) {
    if (e.kids.size() == 1 && !e.names.empty() && e.names[0] == "others") {
        Value v = eval(e.kids[0], 0, env);
        if (v.b.size() == 1 || v.fill) return v.fill = true, v;
        const std::optional<u64> n = number_of(v);
        if (n && *n == 0) return Value{{BitLogic::kZero}, true};
        if (!as || v.b.empty() || as % v.b.size()) return unknown("an aggregate that is not followed", {v}, as);
        Value out;
        while (out.b.size() < as) out.b.insert(out.b.end(), v.b.begin(), v.b.end());
        return out;
    }
    RtlShape guessed;
    if (!to && as) guessed.packed.push_back({static_cast<i64>(as) - 1, 0}), to = &guessed;
    if (to) {
        const u32 w = static_cast<u32>(std::min<u64>(to->all(), kWidest));
        Value out = of_number(0, w);
        const std::vector<RtlRange>& dims = to->array.empty() ? to->packed : to->array;
        bool good = true;
        const auto put = [&](u64 at, u64 width, const RtlExpr& x, const RtlShape* in) {
            const Value v = x.mark == "each" ? each(x, in, static_cast<u32>(width), env) : eval(x, static_cast<u32>(width), env);
            const Bits b = wide(v, static_cast<u32>(width));
            for (u64 i = 0; i < width && at + i < w; ++i) out.b[at + i] = b[i];
        };
        RtlShape in = *to;
        if (!in.array.empty()) in.array.erase(in.array.begin());
        else if (!in.packed.empty()) in.packed.erase(in.packed.begin());
        for (int pass = 0; pass < 2; ++pass)  // (what the others are first)
            for (size_t i = 0; i < e.kids.size() && good; ++i) {
                const std::string name = i < e.names.size() ? e.names[i] : std::string();
                if ((name == "others") != (pass == 0)) continue;
                if (dims.empty()) {
                    if (name == "others") {
                        for (const RtlMember& f : to->fields) put(f.lsb, f.shape.all(), e.kids[i], &f.shape);
                    } else {
                        const auto f = name.empty() ? to->fields.begin() + static_cast<std::ptrdiff_t>(std::min(i, to->fields.size())) : std::ranges::find(to->fields, name, &RtlMember::name);
                        if (f == to->fields.end()) good = false;
                        else put(f->lsb, f->shape.all(), e.kids[i], &f->shape);
                    }
                    continue;
                }
                const RtlRange& r = dims.front();
                if (r.count() > kWidest) return unknown("an aggregate that is not followed", {}, as);
                const u64 size = in.all();
                if (name == "others") {
                    for (u64 k = 0; k < r.count(); ++k) put(k * size, size, e.kids[i], &in);
                } else if (name.empty()) {
                    if (i >= r.count()) good = false;
                    else put((r.count() - 1 - i) * size, size, e.kids[i], &in);
                } else if (const Cut cut = cut_of(name); cut.at != std::string::npos) {
                    const std::optional<i64> a = number(std::string_view(name).substr(0, cut.at)), b = number(std::string_view(name).substr(cut.at + cut.len));
                    good = a && b && r.holds(*a) && r.holds(*b);
                    for (i64 k = good ? std::min(*a, *b) : 1; k <= (good ? std::max(*a, *b) : 0); ++k) put(r.above(k) * size, size, e.kids[i], &in);
                } else {
                    const std::optional<i64> k = number(name);
                    good = k && r.holds(*k);
                    if (good) put(r.above(*k) * size, size, e.kids[i], &in);
                }
            }
        if (good) return out;
    }
    std::vector<Value> v;
    for (const RtlExpr& k : e.kids) v.push_back(eval(k, 0, env));
    return unknown("an aggregate that is not followed", v, as);
}

RtlLogic::Bit RtlLogic::matches(const Value& of, const RtlExpr& item, const std::string& how, Env* env) {
    if (item.op == Op::kConst && item.path.empty()) {
        std::vector<bool> any;
        if (const std::optional<Value> v = literal(item.shown, &any); v && !v->fill) {
            const bool wild = how != "case" || vhdl_source_name(ix_.modules.contains(m_.name) ? ix_.modules.at(m_.name).at.file : std::string());
            Bit out = BitLogic::kOne;
            for (size_t i = 0; i < std::max(of.b.size(), v->b.size()); ++i) {
                if (i < any.size() && any[i]) {
                    if (wild) continue;
                    return BitLogic::kZero;
                }
                const Bit x = i < of.b.size() ? of.b[i] : BitLogic::kZero, y = i < v->b.size() ? v->b[i] : BitLogic::kZero;
                out = logic_.both(out, logic_.no(logic_.differ(x, y)));
            }
            return out;
        }
    }
    const Value v = eval(item, static_cast<u32>(of.b.size()), env);
    return equal(of.b, v.fill ? wide(v, static_cast<u32>(of.b.size())) : v.b);
}

// ---------------------------------------------------------------- statements

RtlLogic::Bits RtlLogic::read(const std::string& root, Env* env) {
    for (Env* x = env; x; x = x->up)
        if (const auto it = x->now.find(root); it != x->now.end()) return it->second;
    if (!calls_.empty() || (!m_.signals.contains(root) && root.find('.') == std::string::npos)) {
        if (calls_.empty() || !m_.signals.contains(root)) return leaves_of(root, static_cast<u32>(std::min<u64>(shape_of(root).all(), kWidest)));
    }
    return value(root);
}

void RtlLogic::hold_in(const std::string& root, Bits* v) {
    for (const auto& [name, n] : held_) {
        if (name != root && !(name.size() > root.size() && name.starts_with(root) && name[root.size()] == '.')) continue;
        RtlExpr e;
        e.op = Op::kSignal, e.path = name;
        const Part p = part_of(e, nullptr);
        for (u32 i = 0; p.known && i < p.width && p.at + i < v->size(); ++i) (*v)[p.at + i] = i < 64 && (n >> i & 1) ? BitLogic::kOne : BitLogic::kZero;
    }
}

void RtlLogic::give(const Part& p, Bits v, bool at_once, Env* env, u32 line, u32 col) {
    const bool local = !m_.signals.contains(p.root) || !calls_.empty();
    const bool now = at_once || local || !in_clocked_;
    std::map<std::string, Bits>& to = now ? env->now : env->next;
    auto it = to.find(p.root);
    if (it == to.end()) {
        std::optional<Bits> was;
        for (Env* x = env->up; x && !was; x = x->up) {
            const auto& there = now ? x->now : x->next;
            if (const auto w = there.find(p.root); w != there.end()) was = w->second;
        }
        const u32 all = static_cast<u32>(std::min<u64>(shape_of(p.root).all(), kWidest));
        it = to.emplace(p.root, was ? std::move(*was) : leaves_of(p.root, all)).first;
    }
    Bits& whole = it->second;
    if (!local) {
        std::vector<Where>& w = given_[p.root];
        const Where here{line, col, p.either.empty() ? p.at : 0, p.either.empty() ? p.width : static_cast<u32>(whole.size())};
        if (w.empty() || w.back() != here) w.push_back(here);
    }
    if (p.either.empty()) {
        for (u32 i = 0; i < v.size() && p.at + i < whole.size(); ++i) whole[p.at + i] = v[i];
    } else {
        for (const auto& [when, at] : p.either)
            for (u32 i = 0; i < v.size() && p.at + at + i < whole.size() && when != BitLogic::kZero; ++i) whole[p.at + at + i] = logic_.choose(when, v[i], whole[p.at + at + i]);
    }
    if (!local && !held_.empty()) hold_in(p.root, &whole);
}

void RtlLogic::run_arms(const std::vector<RtlArm>& arms, const std::vector<Bit>& when, size_t from, Env* env) {
    for (; from < arms.size() && when[from] == BitLogic::kZero; ++from) {}
    if (from >= arms.size()) return;
    if (when[from] == BitLogic::kOne) return run(arms[from].body, env);
    Env a, b;
    a.up = b.up = env;
    run(arms[from].body, &a);
    run_arms(arms, when, from + 1, &b);
    const auto join = [&](std::map<std::string, Bits> Env::* which) {
        std::set<std::string> names;
        for (const auto& [n, v] : a.*which) names.insert(n);
        for (const auto& [n, v] : b.*which) names.insert(n);
        for (const std::string& n : names) {
            const auto of = [&](Env& x) -> Bits {
                for (Env* y = &x; y; y = y->up)
                    if (const auto it = (y->*which).find(n); it != (y->*which).end()) return it->second;
                return leaves_of(n, static_cast<u32>(std::min<u64>(shape_of(n).all(), kWidest)));
            };
            const Bits x = of(a), y = of(b);
            Bits z;
            for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) z.push_back(logic_.choose(when[from], i < x.size() ? x[i] : BitLogic::kZero, i < y.size() ? y[i] : BitLogic::kZero));
            (env->*which)[n] = std::move(z);
        }
    };
    join(&Env::now), join(&Env::next);
}

void RtlLogic::loop(const RtlStmt& s, Env* env) {
    const RtlStmt::Over& o = s.over;
    if (s.arms.empty()) return;
    const auto had = loops_.find(o.name);
    const std::optional<u64> outer = had == loops_.end() ? std::nullopt : std::optional(had->second);
    bool good = !o.name.empty();
    if (good && !o.range.empty()) {
        std::string range = o.range;
        std::optional<RtlRange> r;
        if (const size_t tick = range.find("'range"); tick != std::string::npos) {
            r = range_like(range.substr(0, tick));
        } else if (const Cut c = cut_of(range); good && c.at != std::string::npos) {
            const std::optional<i64> a = number(std::string_view(range).substr(0, c.at)), b = number(std::string_view(range).substr(c.at + c.len));
            if (a && b && ((c.way == 'd' && *a < *b) || (c.way == 't' && *a > *b))) {  // (none: 0 to -1)
                if (outer) loops_[o.name] = *outer;
                return;
            }
            if (a && b) r = RtlRange{*a, *b};
        } else if (good) {
            r = rtl_range(range, types_, lookup());
        }
        good = r && r->count() <= 1024;
        for (u64 i = 0; good && i < r->count(); ++i) {
            loops_[o.name] = static_cast<u64>(r->left < r->right ? r->left + static_cast<i64>(i) : r->left - static_cast<i64>(i));
            run(s.arms[0].body, env);
        }
    } else if (good) {
        const std::optional<i64> first = number(o.first);
        good = first && !o.until.empty() && !o.next.empty();
        if (good) loops_[o.name] = static_cast<u64>(*first);
        for (int i = 0; good; ++i) {
            const std::optional<i64> on = number(o.until);
            if (!on || i >= 1024 || steps_ > kMostSteps) good = false;
            if (!good || !*on) break;
            run(s.arms[0].body, env);
            const std::optional<i64> n = number(o.next);
            if (!n) good = false;
            else loops_[o.name] = static_cast<u64>(*n) & 0xffffffffu;
        }
    }
    if (outer) loops_[o.name] = *outer;
    else loops_.erase(o.name);
    if (good) return;
    doubt("a loop on line " + std::to_string(s.line) + " whose count is not known");
    each_target(s.arms[0].body, [&](const RtlExpr& t) {
        if (t.path.empty()) return;
        RtlExpr whole = t;
        whole.path = root_of(t.path), whole.part.clear(), whole.kids.clear();
        const Part p = part_of(whole, env);
        if (p.known) give(p, unknown("a loop whose count is not known", {}, p.width).b, false, env, s.line, s.col);
    });
}

void RtlLogic::run(const Steps& body, Env* env) {
    for (const RtlStmt& s : body) {
        if (steps_ > kMostSteps) return doubt("the module is too large to follow");
        switch (s.kind) {
            case Kind::kAssign: {
                if (s.targets.empty() || s.reads.empty()) break;
                // (Registers nobody asks for.)
                const auto wanted = [&](const RtlExpr& t) {
                    const std::string root = root_of(t.path);
                    return s.at_once || t.path.empty() || want_.empty() || !in_clocked_ || !clocked_.contains(root) || want_.contains(root);
                };
                if (!compared_ && std::ranges::none_of(s.targets, wanted)) break;
                std::vector<Part> to;
                u32 all = 0;
                bool good = true;
                for (const RtlExpr& t : s.targets) {
                    to.push_back(t.path.empty() ? Part{} : part_of(t, env));
                    good &= to.back().known;
                    all += to.back().width + to.back().past;
                }
                const bool one = s.targets.size() == 1;
                Value v = s.reads[0].mark == "each" && one && good ? each(s.reads[0], &to[0].shape, all, env) : eval(s.reads[0], good ? all : 0, env);
                if (!s.mark.empty() && good) {  // (x += y)
                    RtlExpr both;
                    both.op = Op::kOther, both.mark = s.mark, both.line = s.line, both.col = s.col;
                    both.kids = {s.targets[0], s.reads[0]};
                    v = two(both, all, env);
                }
                if (!good) {
                    for (size_t i = 0; i < s.targets.size(); ++i) {
                        const std::string root = root_of(s.targets[i].path);
                        if (!width(root)) {  // (a memory)
                            if (in_clocked_) given_[root].push_back({s.line, s.col, 0, 0});
                            continue;
                        }
                        doubt("what line " + std::to_string(s.line) + " gives a value to");
                        RtlExpr whole;
                        whole.op = Op::kSignal, whole.path = root;
                        const Part p = part_of(whole, env);
                        if (p.known && !root.empty()) give(p, unknown("what line " + std::to_string(s.line) + " gives a value to", {v}, p.width).b, s.at_once, env, s.line, s.col);
                    }
                    break;
                }
                const Bits b = wide(v, all);
                u32 at = all;
                for (size_t i = 0; i < to.size(); ++i) {  // (the first the highest)
                    at -= to[i].width + to[i].past;
                    give(to[i], Bits(b.begin() + at, b.begin() + at + to[i].width), s.at_once, env, s.line, s.col);
                }
                break;
            }
            case Kind::kIf:
            case Kind::kCase: {
                std::vector<Bit> when;
                const Value of = s.kind == Kind::kCase && !s.reads.empty() ? eval(s.reads[0], 0, env) : Value{};
                const bool fixed = number_of(of).has_value() && !of.b.empty();
                std::vector<RtlArm> const* arms = &s.arms;
                std::vector<RtlArm> moved;
                if (s.kind == Kind::kCase && !s.arms.empty()) {
                    // (The default last, wherever it is written; a case that names every value has its last for the rest.)
                    const auto others = [](const RtlArm& a) { return a.when.empty() || std::ranges::any_of(a.when, [](const RtlExpr& w) { return lower(w.shown) == "others"; }); };
                    const auto d = std::ranges::find_if(s.arms, others);
                    if (d != s.arms.end() && d + 1 != s.arms.end()) {
                        moved = s.arms;
                        std::ranges::stable_partition(moved, [&](const RtlArm& a) { return !others(a); });
                        arms = &moved;
                    }
                    bool decided = false;
                    for (const RtlArm& a : *arms) {
                        Bit w = others(a) ? BitLogic::kOne : BitLogic::kZero;
                        for (const RtlExpr& x : a.when) {
                            if (w == BitLogic::kOne || decided) break;
                            if (compared_ && !fixed) note(of, s.reads[0], number_of(eval(x, static_cast<u32>(of.b.size()), env)), env);
                            // (case (1'b1): each item a condition)
                            w = logic_.either(w, matches(of, x, s.mark.empty() ? "case" : s.mark, env));
                        }
                        when.push_back(decided ? BitLogic::kZero : w);
                        decided |= w == BitLogic::kOne;
                    }
                } else {
                    bool decided = false;
                    for (const RtlArm& a : s.arms) {
                        const Bit w = decided ? BitLogic::kZero : a.when.empty() ? BitLogic::kOne : truth(eval(a.when[0], 0, env));
                        when.push_back(w);
                        decided |= w == BitLogic::kOne;
                    }
                }
                run_arms(*arms, when, 0, env);
                break;
            }
            case Kind::kLoop: loop(s, env); break;
            case Kind::kCall:
                if (calls_.empty() && !s.reads.empty() && !prints(s.reads[0].path.empty() ? s.reads[0].shown : s.reads[0].path)) doubt("the task " + (s.reads[0].path.empty() ? s.reads[0].shown : s.reads[0].path));
                break;
            case Kind::kReturn: {
                if (calls_.empty() || s.reads.empty()) break;
                bool known = false;
                const u32 w = static_cast<u32>(std::min<u64>(shape_of("%return", &known).all(), kWidest));
                const Value v = eval(s.reads[0], known ? w : 0, env);
                const Bits b = known ? wide(v, w) : v.b;
                const Bit done = read("%done", env)[0];
                Bits was(b.size(), BitLogic::kZero);
                for (Env* x = env; x; x = x->up)
                    if (const auto it = x->now.find("%return"); it != x->now.end()) {
                        was = it->second;
                        break;
                    }
                was.resize(b.size(), BitLogic::kZero);
                Bits out;
                for (size_t i = 0; i < b.size(); ++i) out.push_back(logic_.choose(done, was[i], b[i]));
                env->now["%return"] = std::move(out);
                env->now["%done"] = {BitLogic::kOne};
                break;
            }
        }
    }
}

// ---------------------------------------------------------------- signals

const RtlLogic::Bits& RtlLogic::value(const std::string& name) {
    const std::string root = root_of(name);
    if (const auto it = values_.find(root); it != values_.end()) return it->second;
    const u32 all = static_cast<u32>(std::min<u64>(shape_of(root).all(), kWidest));
    const auto keep = [&](const std::string& n, Bits b) -> const Bits& {
        hold_in(n, &b);
        return values_[n] = std::move(b);
    };
    if (clocked_.contains(root)) return keep(root, leaves_of(root, all));
    const auto a = assigned_.find(root);
    const auto p = combined_.find(root);
    if (a == assigned_.end() && p == combined_.end()) {
        // (An input, an instance's output, or a wire nothing drives.)
        return keep(root, leaves_of(root, all));
    }
    if (!under_way_.insert(root).second) {  // (it is made from itself)
        static thread_local Bits loop;
        loop = unknown(root + " is made from itself", {}, all).b;
        return loop;
    }
    const bool clocked = std::exchange(in_clocked_, false);
    const std::map<std::string, u64> loops = std::exchange(loops_, {});
    const std::vector<const RtlFunction*> calls = std::exchange(calls_, {});
    Env env;
    if (a != assigned_.end())
        for (const RtlAssign* x : a->second) {
            RtlStmt s;
            s.targets = x->target.op == Op::kJoin ? x->target.kids : std::vector<RtlExpr>{x->target};
            s.reads = {x->value}, s.at_once = true;
            s.line = x->target.line ? x->target.line : s.targets[0].line, s.col = x->target.col;
            run({s}, &env);
        }
    if (p != combined_.end())
        for (const RtlProcess* x : p->second) run(x->body, &env);
    calls_ = calls, loops_ = loops, in_clocked_ = clocked;
    under_way_.erase(root);
    const auto got = env.now.find(root);
    Bits out = got != env.now.end() ? got->second : leaves_of(root, all);
    // (What else its process gives a value is known now too.)
    if (p != combined_.end() && p->second.size() == 1 && a == assigned_.end())
        for (auto& [n, b] : env.now)
            if (n != root && !under_way_.contains(n) && !values_.contains(n) && !assigned_.contains(n))
                if (const auto q = combined_.find(n); q != combined_.end() && q->second.size() == 1) keep(n, b);
    return keep(root, std::move(out));
}

void RtlLogic::run_clocked() {
    if (ran_) return;
    ran_ = true;
    for (const RtlProcess* p : clocks_) {
        Env env;
        in_clocked_ = true;
        run(p->body, &env);
        in_clocked_ = false;
        // (A register whose parts more than one process has: each part from its own.)
        const auto keep = [&](const std::string& n, const Bits& b) {
            const auto [it, first] = nexts_.try_emplace(n, b);
            if (first) return;
            const Bits was = present(n);
            for (size_t i = 0; i < b.size() && i < was.size() && i < it->second.size(); ++i)
                if (b[i] != was[i]) it->second[i] = b[i];
        };
        for (const auto& [n, b] : env.now)
            if (clocked_.contains(n) && !env.next.contains(n)) keep(n, b);
        for (const auto& [n, b] : env.next) keep(n, b);
    }
}

const RtlLogic::Bits& RtlLogic::next(const std::string& name) {
    const std::string root = root_of(name);
    run_clocked();
    if (const auto it = nexts_.find(root); it != nexts_.end()) return it->second;
    return nexts_[root] = present(root);
}

std::optional<RtlLogic::Bits> RtlLogic::start(const std::string& name) {
    const auto it = m_.starts.find(root_of(name));
    const u32 all = width(name);
    if (it == m_.starts.end() || !all) return std::nullopt;
    const RtlShape shape = shape_of(it->first);
    const Value v = it->second.mark == "each" ? each(it->second, &shape, all, nullptr) : eval(it->second, all, nullptr);
    return wide(v, all);
}

const std::vector<RtlLogic::Where>& RtlLogic::given(const std::string& name) const {
    static const std::vector<Where> none;
    const auto it = given_.find(root_of(name));
    return it == given_.end() ? none : it->second;
}

// What is compared: by the variables it is, where it is only them side by
// side, else by its own name.
void RtlLogic::note(const Value& of, const RtlExpr& e, std::optional<u64> with, Env* env) {
    if (!compared_ || of.b.empty()) return;
    // (Bits of one signal, in order, others that are 0 among them: addr[5:2] & "00".)
    std::string name;
    std::vector<std::pair<u32, u32>> at;  // (its bit, the signal's)
    std::optional<Piece> in;
    for (u32 i = 0; i < of.b.size(); ++i) {
        if (of.b[i] == BitLogic::kZero) continue;
        const i64 v = logic_.is_var(of.b[i]);
        const Leaf* l = v < 0 ? nullptr : &leaves_.at(static_cast<u32>(v));
        if (l && !l->name.empty() && !in) in = piece_of(l->name, l->bit);
        if (!l || l->name.empty() || l->name != in->root || l->bit < in->at || l->bit >= in->at + in->width || (!at.empty() && l->bit - in->at <= at.back().second)) {
            in.reset();
            break;
        }
        at.emplace_back(i, l->bit - in->at);
    }
    u32 lowest = 0;
    std::optional<u64> is;  // (what the signal is, compared so)
    if (in) {
        name = in->path, lowest = at.front().second;
        if (with) is = 0;
        for (const auto& [i, bit] : at)
            if (with && i < 64 && bit < 64) *is |= (*with >> i & 1) << bit;
    } else if (with) {
        is = with;
    }
    if (name.empty()) {
        const RtlExpr* s = &e;  // (through what only converts it: to_integer(unsigned(addr)))
        while (s->op == Op::kUnknown && (s->mark == "call" || s->mark == "cast") && !s->kids.empty()) s = &s->kids[0];
        if (s->op != Op::kSignal) return;
        const Part p = part_of(*s, env);
        if (!p.known || !p.either.empty()) return;
        const Piece q = piece_of(p.root, p.at);
        name = q.path, lowest = p.at - q.at;
        if (is) *is <<= std::min(lowest, 63u);
    }
    for (Compared& c : *compared_)
        if (c.name == name) {
            c.lowest = std::min(c.lowest, lowest);
            if (is) c.with.insert(*is);
            else c.with.insert(~u64{0} - c.with.size());  // (it chooses: as good as many)
            return;
        }
    compared_->push_back({name, lowest, is ? std::set<u64>{*is} : std::set<u64>{~u64{0}, ~u64{1}}});
}

std::vector<RtlLogic::Compared> RtlLogic::compared() {
    std::vector<Compared> out;
    const std::map<std::string, u64> held = held_;
    const std::set<std::string> want = std::exchange(want_, {});
    const std::string doubt = doubt_;
    hold({});
    compared_ = &out;
    run_clocked();
    for (const auto& [n, a] : assigned_) value(n);
    for (const auto& [n, p] : combined_) value(n);
    compared_ = nullptr;
    want_ = want, doubt_ = doubt;
    hold(held);
    return out;
}

}  // namespace blit
