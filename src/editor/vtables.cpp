// A C++ class's virtual tables (vtables.hpp).
#include "vtables.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

#include "addrsrc.hpp"
#include "debuginfo.hpp"

namespace blit {

namespace {

constexpr std::string_view kProbe = "blit_probe_", kKey = "blit_key_";

std::string_view plain(const BinFile& f, std::string_view name) {
    if (f.prefix && name.starts_with(f.prefix)) name.remove_prefix(1);
    return name;
}

bool probe(std::string_view name) { return name.ends_with(kProbe) && (name.size() == kProbe.size() || name[name.size() - kProbe.size() - 1] == ':'); }

// The class a function is of, by its name as a person reads it.
std::string owner(std::string_view name) {
    if (const size_t d = name.find("::~"); d != std::string_view::npos) return std::string(name.substr(0, d));
    size_t last = std::string_view::npos;
    u32 deep = 0;
    for (size_t i = 0; i < name.size(); ++i) {
        if (deep == 0 && name.substr(i).starts_with("operator")) break;
        if (name[i] == '<') ++deep;
        else if (name[i] == '>' && deep) --deep;
        else if (!deep && name[i] == '(' && !name.substr(i).starts_with("(anonymous")) break;
        else if (!deep && name.substr(i).starts_with("::")) last = i++;
        else if (name[i] == '(') i = std::min(name.find(')', i), name.size() - 1);
    }
    return last == std::string_view::npos ? std::string() : std::string(name.substr(0, last));
}

// What a function that only sets `this` right does, by its symbol: _ZThn16_
// goes 16 back, _ZTv0_n24_ by what the table has 24 back.
std::string adjusted(std::string_view symbol) {
    const bool covariant = symbol.starts_with("_ZTc");
    if (covariant) symbol.remove_prefix(4);
    else if (symbol.starts_with("_ZT")) symbol.remove_prefix(3);
    else return {};
    std::string out;
    const auto number = [&] {
        const bool back = symbol.starts_with('n');
        if (back) symbol.remove_prefix(1);
        u64 v = 0;
        while (!symbol.empty() && symbol[0] >= '0' && symbol[0] <= '9') v = v * 10 + static_cast<u64>(symbol[0] - '0'), symbol.remove_prefix(1);
        if (symbol.starts_with('_')) symbol.remove_prefix(1);
        return std::pair(v, back);
    };
    if (symbol.starts_with('h')) {
        symbol.remove_prefix(1);
        if (const auto [v, back] = number(); v) out = std::string("this ") + (back ? "\xE2\x88\x92 " : "+ ") + std::to_string(v);
    } else if (symbol.starts_with('v')) {
        symbol.remove_prefix(1);
        const auto [v, back] = number();
        if (v) out = std::string("this ") + (back ? "\xE2\x88\x92 " : "+ ") + std::to_string(v) + ", ";
        const u64 at = number().first;
        out += "this + the distance the table has " + std::to_string(at) + " bytes back";
    } else {
        return {};
    }
    if (covariant) out += out.empty() ? "what it returns is adjusted" : ", and what it returns";
    return out;
}

// The classes as the debug information has them, with the places their own
// functions have.
class Classes {
public:
    struct Virtual {
        DebugMethod method;
        bool destructor = false;
    };
    struct Class {
        const DebugType* type = nullptr;
        std::vector<DebugMember> bases;
        std::vector<Virtual> functions;
        bool pointer = false;  // the first of its bases to need a table: the pointer is its own
        int dynamic = -1;      // (worked out once)
    };
    explicit Classes(const DebugInfo* info) : info_(info) {
        if (!info) return;
        for (const DebugType& t : info->types())
            if ((t.kind == DebugType::kStruct || t.kind == DebugType::kClass) && !t.declared) by_name_.try_emplace(t.name, &t);
    }
    const DebugInfo* info() const { return info_; }

    Class* of(const DebugType* t) {
        if (!t) return nullptr;
        const auto [it, fresh] = known_.try_emplace(t);
        Class& c = it->second;
        if (!fresh) return &c;
        c.type = t;
        for (DebugMember& m : info_->members(*t)) {
            if (m.kind == DebugMember::kBase) c.bases.push_back(m);
            c.pointer = c.pointer || (m.kind == DebugMember::kMember && m.name.starts_with("_vptr"));
        }
        for (DebugMethod& m : info_->methods(*t))
            if (m.overrides) {
                const bool destructor = m.name.starts_with('~');
                c.functions.push_back({std::move(m), destructor});
            }
        return &c;
    }
    Class* named(std::string_view name) {
        const auto it = by_name_.find(name);
        return it == by_name_.end() ? nullptr : of(it->second);
    }
    Class* base(const DebugMember& m) {
        const DebugType* const t = info_->type_at(m.of);
        return !t ? nullptr : t->declared ? named(t->name) : of(t);
    }
    bool dynamic(Class* c, u32 deep = 0) {
        if (!c || deep > 64) return false;
        if (c->dynamic < 0) c->dynamic = c->pointer || !c->functions.empty() || std::ranges::any_of(c->bases, [&](const DebugMember& m) { return m.shared || dynamic(base(m), deep + 1); });
        return c->dynamic;
    }
    // The class and the bases it shares its first table with, down to the
    // one the table began with.
    // (`whole`: false where one of them is not described.)
    std::vector<Class*> chain(Class* c, bool* whole) {
        std::vector<Class*> out;
        *whole = c;
        while (c && out.size() < 64) {
            out.push_back(c);
            if (c->pointer) break;
            Class* next = nullptr;
            for (const DebugMember& m : c->bases)
                if (!base(m)) *whole = false;
            for (const DebugMember& m : c->bases)
                if (!next && !m.shared && !m.at && dynamic(base(m))) next = base(m);
            for (const DebugMember& m : c->bases)
                if (!next && m.shared && dynamic(base(m))) next = base(m);
            c = next;
        }
        return out;
    }

private:
    const DebugInfo* info_;
    std::map<std::string, const DebugType*, std::less<>> by_name_;
    std::map<const DebugType*, Class> known_;
};

// The places a table has for functions, and who gave each.
struct Slots {
    struct Slot {
        Classes::Class* first = nullptr;
        const DebugMethod* now = nullptr;  // the last of them to say something of it
        Classes::Class* by = nullptr;      // (and who that is)
    };
    std::vector<Slot> all;
    explicit Slots(const std::vector<Classes::Class*>& chain) {
        std::map<u64, Slot> at;
        Slot destroy;
        const auto add = [](Slot& s, Classes::Class* c, const DebugMethod& m) {
            if (!s.first) s.first = c;
            s.now = &m, s.by = c;
        };
        for (auto c = chain.rbegin(); c != chain.rend(); ++c)
            for (const Classes::Virtual& v : (*c)->functions) {
                if (v.destructor) add(destroy, *c, v.method);
                else if (v.method.slot < 65'536) add(at[v.method.slot], *c, v.method);
            }
        // (A destructor's is not said, or said to be 0: it has the two no other has.)
        const size_t n = at.size() + (destroy.first ? 2 : 0);
        for (u64 i = 0; i < n || (!at.empty() && i <= at.rbegin()->first); ++i) {
            const auto it = at.find(i);
            all.push_back(it != at.end() ? it->second : destroy);
        }
    }
};

struct Table {
    const BinSymbol* symbol = nullptr;
    std::string name;
};
std::vector<Table> tables(const BinFile& f, std::string_view start) {
    std::vector<Table> out;
    for (const BinSymbol& s : f.symbols) {
        const std::string_view n = plain(f, s.name);
        if (s.needed || s.section >= f.sections.size() || !n.starts_with(start)) continue;
        // (One a damaged object says is larger than its section is none.)
        const BinSection& in = f.sections[s.section];
        if (s.addr < in.addr || s.addr - in.addr > in.bytes.size() || s.size > in.bytes.size() - (s.addr - in.addr)) continue;
        const std::string d = demangled(n);
        const size_t at = d.find(" for ");
        out.push_back({&s, at == std::string::npos ? d : d.substr(at + 5)});
    }
    return out;
}

}  // namespace

const char* vtable_word(VtableWord::Kind k) {
    static constexpr const char* kWords[] = {"distance", "to the object's start", "type information", "its own", "new", "overrides", "inherited", "pure", "deleted", "never called"};
    return kWords[k];
}

std::string vtable_probe(std::string_view file, std::string_view type) {
    std::string quoted;
    for (const char c : file) quoted += c == '\\' || c == '"' ? std::string("\\") + c : std::string(1, c);
    const std::string probe(kProbe), key(kKey);
    return "#include \"" + quoted + "\"\nstruct " + probe + " : " + std::string(type) + " { virtual void " + key + "(); };\n__attribute__((used)) void " + probe + "::" + key + "() {}\n";
}

std::vector<std::string> vtable_flags() { return {"-O0", "-g", "-frtti", "-fno-access-control", "-Dfinal=", "-w"}; }
std::vector<std::string> vtable_maybe_flags() { return {"-femit-class-debug-always", "-fstandalone-debug"}; }

std::vector<std::string> vtable_classes(const BinFile& f) {
    std::set<std::string> out;
    for (const Table& t : tables(f, "_ZTV"))
        if (!probe(t.name)) out.insert(t.name);
    return {out.begin(), out.end()};
}

ClassVtables class_vtables(const BinFile& f, const DebugInfo* info, const std::string& name) {
    ClassVtables out;
    out.name = name;
    Classes classes(info);
    Classes::Class* const self = classes.named(name);
    if (self) out.object = self->type->size;
    const BinSymbol *table = nullptr, *probed = nullptr;
    for (const Table& t : tables(f, "_ZTV")) {
        if (t.name == name) table = t.symbol;
        else if (probe(t.name)) probed = t.symbol;
    }
    const bool stand_in = !table;
    if (stand_in) table = probed;
    if (!table) return out;
    if (!stand_in)
        for (const Table& t : tables(f, "_ZTT"))
            if (t.name == name) out.pointers = t.symbol->size;

    const u32 word = f.code.wide ? 8 : 4;
    const BinSection& s = f.sections[table->section];
    const std::vector<BinRef> refs = object_refs(f);
    struct Word {
        std::string_view symbol;
        i64 value = 0;
        bool type = false;
    };
    std::vector<Word> words;
    BinBytes b{s.bytes, f.code.little};
    for (u64 at = 0; at + word <= table->size; at += word) {
        Word w;
        const u64 v = b.at(table->addr - s.addr + at, word);
        w.value = word == 8 ? static_cast<i64>(v) : static_cast<i32>(static_cast<u32>(v));
        for (const BinRef& r : refs_between(refs, table->section, table->addr + at, table->addr + at + 1))
            if (const std::string_view n = plain(f, ref_name(f, r)); !n.empty()) w.symbol = n;
        w.type = w.symbol.starts_with("_ZTI");
        words.push_back(w);
    }

    // Each table's functions start past its type information, and the word
    // before that says how far back the object starts.
    std::vector<size_t> heads;
    for (size_t i = 1; i < words.size(); ++i)
        if (words[i].type) heads.push_back(i);
    // Where each virtual base is, for the names of the tables that are
    // theirs: a walk down the bases, reading what the tables say.
    struct Base {
        u64 offset;
        Classes::Class* c;
    };
    std::vector<Base> bases;
    std::map<size_t, std::string> distances;  // (a word's number to the virtual base it is of)
    const auto head_of = [&](u64 offset) {
        for (const size_t h : heads)
            if (words[h - 1].value == -static_cast<i64>(offset)) return h;
        return size_t{0};
    };
    const auto walk = [&](const auto& go, Classes::Class* c, u64 offset, u32 deep) -> void {
        if (!c || deep > 32 || bases.size() > 4096) return;
        bases.push_back({offset, c});
        const size_t h = head_of(offset);
        for (const DebugMember& m : c->bases) {
            if (!m.shared) {
                go(go, classes.base(m), offset + m.at, deep + 1);
                continue;
            }
            const size_t back = static_cast<size_t>(m.back / word);
            if (!h || !back || back > h + 1) continue;
            const size_t w = h + 1 - back;
            if (Classes::Class* const v = classes.base(m)) distances.try_emplace(w, v->type->name);
            go(go, classes.base(m), offset + static_cast<u64>(words[w].value), deep + 1);
        }
    };
    walk(walk, self, 0, 0);

    std::unordered_map<std::string_view, const DebugMethod*> declared;
    std::unordered_map<std::string_view, Classes::Class*> whose;
    for (const Base& x : bases)
        for (const Classes::Virtual& v : x.c->functions)
            if (!v.method.linkage.empty()) declared.try_emplace(v.method.linkage, &v.method), whose.try_emplace(v.method.linkage, x.c);

    size_t from = 0;  // (the first word no table has yet)
    u64 added = 0;    // (the probe's own function, once past it)
    std::set<u64> pointers;
    for (size_t k = 0; k < heads.size(); ++k) {
        const size_t head = heads[k];
        VtablePart part;
        part.offset = static_cast<u64>(-words[head - 1].value);
        std::vector<Classes::Class*> chain;
        bool whole = false;
        for (const Base& x : bases)
            if (chain.empty() && x.offset == part.offset && classes.dynamic(x.c)) chain = classes.chain(x.c, &whole), part.base = x.c == self ? std::string() : x.c->type->name;
        pointers.insert(part.offset);
        if (chain.empty() && part.offset) part.base = "a base";
        const Slots slots(chain);
        // Its functions: up to the last one named, or as many as it has places for.
        size_t end = head + 1;
        const size_t most = k + 1 < heads.size() ? heads[k + 1] - 1 : words.size();
        for (size_t i = head + 1; i < most; ++i)
            if (!words[i].symbol.empty()) end = i + 1;
        end = std::max(end, std::min(most, head + 1 + slots.all.size()));
        if (k + 1 == heads.size()) end = most;

        for (size_t i = from; i < end; ++i) {
            const Word& w = words[i];
            VtableWord o;
            o.at = i * word - added, o.value = w.value;
            if (i + 1 < head) {
                o.kind = VtableWord::kDistance;
                if (const auto d = distances.find(i); d != distances.end()) o.name = d->second;
            } else if (i + 1 == head) {
                o.kind = VtableWord::kTop;
            } else if (i == head) {
                o.kind = VtableWord::kType;
                o.name = name;
            } else {
                o.slot = static_cast<u32>(i - head - 1);
                const Slots::Slot* const slot = o.slot < slots.all.size() && slots.all[o.slot].first ? &slots.all[o.slot] : nullptr;
                if (slot && whole) o.first = slot->first->type->name;
                const auto from_slot = [&] {
                    if (!slot) return;
                    o.name = slot->now->name.starts_with('~') || slot->now->linkage.empty() ? slot->by->type->name + "::" + slot->now->name + "()" : demangled(slot->now->linkage);
                    o.line = slot->now->line;
                    if (o.line && info) o.path = info->path(slot->by->type->unit, slot->now->file);
                };
                if (w.symbol.empty() || w.symbol == "__cxa_pure_virtual" || w.symbol == "__cxa_deleted_virtual") {
                    o.kind = w.symbol.empty() ? VtableWord::kNothing : w.symbol == "__cxa_pure_virtual" ? VtableWord::kPure : VtableWord::kDeleted;
                    from_slot();
                } else {
                    std::string shown = demangled(w.symbol);
                    if (const size_t to = shown.find(" thunk to "); to != std::string::npos && to < 32) shown = shown.substr(to + 10);
                    if (shown.find(kKey) != std::string::npos) {
                        added = word;
                        continue;
                    }
                    o.adjusts = adjusted(w.symbol);
                    std::string by = owner(shown);
                    if (probe(by)) {  // (the probe's destructor stands for the class's own)
                        const size_t colon = name.rfind("::");
                        by = name, shown = name + "::~" + name.substr(colon == std::string::npos ? 0 : colon + 2) + "()";
                    }
                    o.name = shown;
                    // Where it is declared: its own class says.
                    std::string_view linkage = w.symbol;
                    if (!o.adjusts.empty())
                        if (const size_t to = linkage.find("_N", 4); to != std::string_view::npos) linkage = {};
                    if (const auto it = declared.find(linkage); it != declared.end()) {
                        o.line = it->second->line, o.path = info->path(whose[linkage]->type->unit, it->second->file);
                    } else if (Classes::Class* const c = classes.named(by)) {
                        const bool destructor = shown.find("::~") != std::string::npos;
                        for (const Classes::Virtual& v : c->functions)
                            if (!o.line && (destructor ? v.destructor : demangled(v.method.linkage) == shown)) o.line = v.method.line, o.path = info->path(c->type->unit, v.method.file);
                    }
                    o.kind = by != name ? VtableWord::kInherited : o.first.empty() ? VtableWord::kOwn : o.first == name ? VtableWord::kNew : VtableWord::kOverride;
                }
            }
            // (A destructor has two: the second frees the object too.)
            if (o.function() && o.name.find("::~") != std::string::npos && !part.words.empty() && part.words.back().function() && part.words.back().name == o.name) o.name += " and delete";
            part.words.push_back(std::move(o));
        }
        from = end;
        out.parts.push_back(std::move(part));
    }
    out.vptrs = static_cast<u32>(pointers.size());
    out.size = table->size - (stand_in ? word : 0);
    return out;
}

}  // namespace blit
