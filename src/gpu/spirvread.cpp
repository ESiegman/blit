// SPIR-V read for what a shader declares (spirvread.hpp), and the vertex
// shader that goes with it. A module is words: a header of five, then
// instructions, each its length and opcode in one word and its operands
// after it (the SPIR-V specification, 2.3).
#include "spirvread.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <unordered_map>

namespace blit {

namespace {

constexpr u32 kMagic = 0x07230203;
constexpr size_t kMostValues = 256;
constexpr u32 kMostElements = 16;  // (of an array of values: the rest stay zeros)

enum Op : u16 {
    kName = 5, kMemberName = 6, kEntryPoint = 15, kExecutionMode = 16, kTypeBool = 20, kTypeInt = 21, kTypeFloat = 22, kTypeVector = 23,
    kTypeMatrix = 24, kTypeImage = 25, kTypeSampler = 26, kTypeSampledImage = 27, kTypeArray = 28, kTypeRuntimeArray = 29, kTypeStruct = 30,
    kTypePointer = 32, kConstant = 43, kSpecConstant = 50, kVariable = 59, kDecorate = 71, kMemberDecorate = 72, kExecutionModeId = 331,
};
enum Decoration : u32 { kBlock = 2, kBufferBlock = 3, kRowMajor = 4, kArrayStride = 6, kMatrixStride = 7, kBuiltIn = 11, kLocation = 30, kComponent = 31, kBinding = 33, kSet = 34, kOffset = 35 };
enum Storage : u32 { kUniformConstant = 0, kInput = 1, kUniform = 2, kPushConstant = 9, kStorageBuffer = 12 };

struct Decorated {
    bool block = false, buffer = false, row_major = false, built_in = false;
    u32 location = ~0u, component = 0, binding = 0, set = 0, offset = 0, array_stride = 0, matrix_stride = 16;
    std::string name;
};
struct Type {
    u16 op = 0;
    std::vector<u32> of;  // its operands
};
struct Variable {
    u32 id = 0, type = 0, storage = 0;
};

std::string text_at(std::span<const u32> w) {
    std::string s;
    for (const u32 x : w)
        for (int b = 0; b < 4; ++b) {
            const char c = static_cast<char>(x >> (8 * b) & 0xFF);
            if (!c) return s;
            s += c;
        }
    return s;
}
size_t text_words(std::span<const u32> w) { return text_at(w).size() / 4 + 1; }

struct Module {
    std::unordered_map<u32, Decorated> ids;
    std::unordered_map<u64, Decorated> members;  // (type << 32 | member)
    std::unordered_map<u32, Type> types;
    std::unordered_map<u32, u32> constants;
    std::vector<Variable> variables;

    const Type* type(u32 id) const {
        const auto it = types.find(id);
        return it == types.end() ? nullptr : &it->second;
    }
    const Decorated& of(u32 id) const {
        static const Decorated none;
        const auto it = ids.find(id);
        return it == ids.end() ? none : it->second;
    }
    const Decorated& member(u32 id, u32 i) const {
        static const Decorated none;
        const auto it = members.find(static_cast<u64>(id) << 32 | i);
        return it == members.end() ? none : it->second;
    }
    u32 constant(u32 id) const {
        const auto it = constants.find(id);
        return it == constants.end() ? 0 : it->second;
    }

    // One number's type ('f', 'i', 'u'; 0: another width, or none).
    char number(u32 id) const {
        const Type* const t = type(id);
        if (!t || t->of.empty() || t->of[0] != 32) return 0;
        return t->op == kTypeFloat ? 'f' : t->op == kTypeInt ? (t->of.size() > 1 && t->of[1] ? 'i' : 'u') : '\0';
    }
    // How many bytes a type takes in a block (0: not known, or no end).
    u32 size(u32 id, const Decorated& at, int depth = 0) const {
        const Type* const t = type(id);
        if (!t || depth > 16 || t->of.empty()) return 0;
        switch (t->op) {
            case kTypeInt: case kTypeFloat: return t->of[0] / 8;
            case kTypeVector: return t->of.size() > 1 ? t->of[1] * size(t->of[0], at, depth + 1) : 0;
            case kTypeMatrix: {
                const Type* const column = type(t->of[0]);
                if (!column || column->of.size() < 2 || t->of.size() < 2) return 0;
                return at.matrix_stride * (at.row_major ? column->of[1] : t->of[1]);
            }
            case kTypeArray: {
                const u32 stride = of(id).array_stride;
                return t->of.size() > 1 ? constant(t->of[1]) * (stride ? stride : size(t->of[0], at, depth + 1)) : 0;
            }
            case kTypeStruct: {
                u32 end = 0;
                for (u32 i = 0; i < t->of.size(); ++i) end = std::max(end, member(id, i).offset + size(t->of[i], member(id, i), depth + 1));
                return end;
            }
            default: return 0;
        }
    }
    void values(u32 id, const Decorated& at, const std::string& name, u32 offset, std::vector<SpirvValue>* out, int depth = 0) const {
        const Type* const t = type(id);
        if (!t || depth > 16 || out->size() >= kMostValues) return;
        if (const char n = number(id)) return void(out->push_back({name, offset, n, 1}));
        switch (t->op) {
            case kTypeVector:
                if (const char n = number(t->of[0]); n && t->of.size() > 1 && t->of[1] <= 4) out->push_back({name, offset, n, static_cast<int>(t->of[1])});
                return;
            case kTypeMatrix: {
                const Type* const column = type(t->of[0]);
                if (!column || column->of.size() < 2 || number(column->of[0]) != 'f') return;
                const u32 lines = at.row_major ? column->of[1] : t->of[1], each = at.row_major ? t->of[1] : column->of[1];
                for (u32 i = 0; i < lines && i < 4 && each <= 4; ++i) out->push_back({name + "[" + std::to_string(i) + "]", offset + i * at.matrix_stride, 'f', static_cast<int>(each)});
                return;
            }
            case kTypeArray: {
                const u32 n = std::min(constant(t->of[1]), kMostElements), stride = of(id).array_stride;
                for (u32 i = 0; i < n && stride; ++i) values(t->of[0], at, name + "[" + std::to_string(i) + "]", offset + i * stride, out, depth + 1);
                return;
            }
            case kTypeStruct:
                for (u32 i = 0; i < t->of.size(); ++i) {
                    const Decorated& m = member(id, i);
                    // (Slang puts an array in a struct of its own, as "data".)
                    const bool wrap = t->of.size() == 1 && m.name == "data" && !name.empty();
                    const std::string own = m.name.empty() ? "value " + std::to_string(i) : m.name;
                    values(t->of[i], m, wrap ? name : name.empty() ? own : name + "." + own, offset + m.offset, out, depth + 1);
                }
                return;
            default: return;
        }
    }
};

void decorate(Decorated& d, std::span<const u32> w) {
    if (w.empty()) return;
    const u32 v = w.size() > 1 ? w[1] : 0;
    switch (w[0]) {
        case kBlock: d.block = true; break;
        case kBufferBlock: d.buffer = true; break;
        case kRowMajor: d.row_major = true; break;
        case kArrayStride: d.array_stride = v; break;
        case kMatrixStride: d.matrix_stride = v; break;
        case kBuiltIn: d.built_in = true; break;
        case kLocation: d.location = v; break;
        case kComponent: d.component = v; break;
        case kBinding: d.binding = v; break;
        case kSet: d.set = v; break;
        case kOffset: d.offset = v; break;
        default: break;
    }
}

}  // namespace

bool spirv_read(std::span<const u32> words, std::string_view entry, bool compute, SpirvShader* out, std::string* why) {
    *out = {};
    if (words.size() < 5 || words[0] != kMagic) return *why = "it is not SPIR-V", false;
    Module m;
    u32 start = 0;
    bool found = false;
    std::vector<u32> uses;
    const auto one = [&](u16 op, std::span<const u32> w) {
        switch (op) {
            case kName:
                if (w.size() > 1) m.ids[w[0]].name = text_at(w.subspan(1));
                break;
            case kMemberName:
                if (w.size() > 2) m.members[static_cast<u64>(w[0]) << 32 | w[1]].name = text_at(w.subspan(2));
                break;
            case kEntryPoint: {
                if (w.size() < 3 || found || w[0] != (compute ? 5u : 4u)) break;
                const std::string name = text_at(w.subspan(2));
                if (!entry.empty() && name != entry) break;
                found = true, start = w[1], out->entry = name;
                const auto rest = w.subspan(std::min(w.size(), 2 + text_words(w.subspan(2))));
                uses.assign(rest.begin(), rest.end());
                break;
            }
            case kExecutionMode:
                if (w.size() >= 5 && w[0] == start && w[1] == 17) std::copy_n(w.begin() + 2, 3, out->local);
                break;
            case kDecorate:
                if (!w.empty()) decorate(m.ids[w[0]], w.subspan(1));
                break;
            case kMemberDecorate:
                if (w.size() > 1) decorate(m.members[static_cast<u64>(w[0]) << 32 | w[1]], w.subspan(2));
                break;
            case kTypeBool: case kTypeInt: case kTypeFloat: case kTypeVector: case kTypeMatrix: case kTypeImage: case kTypeSampler: case kTypeSampledImage:
            case kTypeArray: case kTypeRuntimeArray: case kTypeStruct: case kTypePointer:
                if (!w.empty()) m.types[w[0]] = {op, {w.begin() + 1, w.end()}};
                break;
            case kConstant: case kSpecConstant:
                if (w.size() > 2) m.constants[w[1]] = w[2];
                break;
            case kVariable:
                if (w.size() > 2) m.variables.push_back({w[1], w[0], w[2]});
                break;
            default: break;
        }
    };
    std::vector<std::span<const u32>> by_id;  // (a group's size given by constants, which come after)
    for (size_t at = 5; at < words.size();) {
        const u32 n = words[at] >> 16;
        if (!n || at + n > words.size()) return *why = "the SPIR-V is cut short", false;
        const auto w = words.subspan(at + 1, n - 1);
        const u16 op = static_cast<u16>(words[at] & 0xFFFF);
        if (op == kExecutionModeId) by_id.push_back(w);
        else one(op, w);
        at += n;
    }
    if (!found) return *why = entry.empty() ? std::string("it has no ") + (compute ? "compute" : "fragment") + " shader" : "it has no " + std::string(compute ? "compute" : "fragment") + " shader named " + std::string(entry), false;
    for (const auto& w : by_id)
        if (w.size() >= 5 && w[0] == start && w[1] == 38)
            for (size_t i = 0; i < 3; ++i) out->local[i] = std::max(1u, m.constant(w[2 + i]));

    for (const Variable& v : m.variables) {
        const Type* const p = m.type(v.type);
        if (!p || p->op != kTypePointer || p->of.size() < 2) continue;
        const Decorated& d = m.of(v.id);
        const bool used = std::ranges::find(uses, v.id) != uses.end();
        if (v.storage == kInput) {
            if (compute || !used || d.built_in) continue;
            const Type* const t = m.type(p->of[1]);
            SpirvStageIn in{.location = d.location, .component = d.component, .type = m.number(p->of[1]), .count = 1};
            if (t && t->op == kTypeVector) in.type = m.number(t->of[0]), in.count = static_cast<int>(t->of[1]);
            if (t && t->op == kTypeStruct && m.member(p->of[1], 0).built_in) continue;
            if (!in.type || d.location == ~0u) return *why = "its input " + (d.name.empty() ? "" : d.name + " ") + "is one only a vertex shader of its own could give", false;
            out->in.push_back(in);
            continue;
        }
        if (v.storage != kUniformConstant && v.storage != kUniform && v.storage != kPushConstant && v.storage != kStorageBuffer) continue;
        if (words[1] >= 0x10400 && !used) continue;  // (from SPIR-V 1.4 on an entry point names all it uses)
        SpirvBinding b;
        b.set = d.set, b.binding = d.binding, b.name = d.name;
        u32 type = p->of[1];
        const Type* t = m.type(type);
        if (t && t->op == kTypeArray) type = t->of[0], b.count = m.constant(t->of[1]), t = m.type(type);
        if (!t || t->op == kTypeRuntimeArray || !b.count) return *why = b.name + " is a list with no length", false;
        if (v.storage == kUniform || v.storage == kPushConstant || v.storage == kStorageBuffer) {
            const Decorated& td = m.of(type);
            if (b.name.empty()) b.name = td.name;
            b.kind = v.storage == kPushConstant ? SpirvKind::kPush : v.storage == kStorageBuffer || td.buffer ? SpirvKind::kStorage : SpirvKind::kUniforms;
            if (b.kind != SpirvKind::kStorage) b.size = (m.size(type, {}) + 15) & ~15u, m.values(type, {}, {}, 0, &b.values);
        } else if (t->op == kTypeSampler) {
            b.kind = SpirvKind::kSampler;
        } else {
            const bool combined = t->op == kTypeSampledImage;
            const Type* const image = combined ? m.type(t->of[0]) : t;
            if (!image || image->op != kTypeImage || image->of.size() < 7) return *why = b.name + " is of a kind blit cannot give a shader", false;
            const auto& i = image->of;  // (sampled type, dim, depth, arrayed, multisampled, sampled, format)
            static constexpr const char* kDims[] = {"a 1D", "a 2D", "a 3D", "a cube", "a rectangle", "a buffer", "a subpass"};
            if (i[1] != 1 || i[3] || i[4] || i[2] == 1)
                return *why = b.name + " is " + (i[1] != 1 && i[1] < std::size(kDims) ? kDims[i[1]] : i[2] == 1 ? "a depth" : i[4] ? "a multisampled" : "an array") + " texture: blit gives a shader plain 2D pictures", false;
            if (m.number(i[0]) != 'f') return *why = b.name + " is a texture of whole numbers: blit gives a shader pictures of floats", false;
            b.kind = combined ? SpirvKind::kCombined : i[5] == 2 ? SpirvKind::kImage : SpirvKind::kSampled;
            b.format = i[6];
        }
        out->bindings.push_back(std::move(b));
    }
    std::ranges::stable_sort(out->bindings, {}, [](const SpirvBinding& b) { return std::pair(b.kind == SpirvKind::kPush, static_cast<u64>(b.set) << 32 | b.binding); });
    std::ranges::sort(out->in, {}, [](const SpirvStageIn& i) { return std::pair(i.location, i.component); });
    if (compute && std::ranges::none_of(out->bindings, [](const SpirvBinding& b) { return b.kind == SpirvKind::kImage; }))
        return *why = "it writes no picture: a compute shader is shown by the first 2D image it can write", false;
    return true;
}

std::vector<u32> spirv_vertex(std::span<const SpirvStageIn> in) {
    std::vector<u32> head{kMagic, 0x00010000, 0, 0, 0}, decorations, types, body;
    u32 next = 1;
    const auto put = [](std::vector<u32>& to, u16 op, std::initializer_list<u32> w, std::span<const u32> more = {}) {
        to.push_back(static_cast<u32>(w.size() + more.size() + 1) << 16 | op);
        to.insert(to.end(), w), to.insert(to.end(), more.begin(), more.end());
    };
    const u32 tvoid = next++, fn = next++, f32 = next++, i32t = next++, u32t = next++, main = next++;
    put(types, 19, {tvoid});
    put(types, 33, {fn, tvoid});
    put(types, kTypeFloat, {f32, 32});
    put(types, kTypeInt, {i32t, 32, 1});
    put(types, kTypeInt, {u32t, 32, 0});
    const auto scalar = [&](char t) { return t == 'f' ? f32 : t == 'i' ? i32t : u32t; };
    u32 vec[3][5] = {};
    const auto vector = [&](char t, int n) {
        if (n == 1) return scalar(t);
        u32& id = vec[t == 'f' ? 0 : t == 'i' ? 1 : 2][n];
        if (!id) id = next++, put(types, kTypeVector, {id, scalar(t), static_cast<u32>(n)});
        return id;
    };
    const auto constant = [&](u32 type, u32 bits) {
        const u32 id = next++;
        put(types, kConstant, {type, id, bits});
        return id;
    };
    const auto variable = [&](u32 type, u32 storage) {
        const u32 pointer = next++, id = next++;
        put(types, kTypePointer, {pointer, storage, type});
        put(types, kVariable, {pointer, id, storage});
        return id;
    };
    const u32 zero = constant(f32, 0), one = constant(f32, std::bit_cast<u32>(1.0f)), two = constant(f32, std::bit_cast<u32>(2.0f));
    const u32 i1 = constant(i32t, 1), i2 = constant(i32t, 2), izero = constant(i32t, 0), uzero = constant(u32t, 0);
    const u32 position = variable(vector('f', 4), 3), index = variable(i32t, kInput);
    put(decorations, kDecorate, {position, kBuiltIn, 0});
    put(decorations, kDecorate, {index, kBuiltIn, 42});
    std::vector<u32> interface{position, index};
    const auto make = [&](u16 op, u32 type, std::initializer_list<u32> w) {
        const u32 id = next++;
        body.push_back(static_cast<u32>(w.size() + 3) << 16 | op), body.push_back(type), body.push_back(id);
        body.insert(body.end(), w);
        return id;
    };
    put(body, 54, {tvoid, main, 0, fn});
    const u32 label = next++;
    put(body, 248, {label});
    // Its three corners: 0, 0; 2, 0; 0, 2 (the picture is the half of it from 0 to 1).
    const u32 i = make(61, i32t, {index});
    const u32 x = make(111, f32, {make(199, i32t, {make(196, i32t, {i, i1}), i2})}), y = make(111, f32, {make(199, i32t, {i, i2})});
    const u32 px = make(131, f32, {make(133, f32, {x, two}), one}), py = make(131, f32, {make(133, f32, {y, two}), one});
    put(body, 62, {position, make(80, vector('f', 4), {px, py, zero, one})});
    for (const SpirvStageIn& s : in) {
        const u32 type = vector(s.type, s.count), var = variable(type, 3);
        put(decorations, kDecorate, {var, kLocation, s.location});
        if (s.component) put(decorations, kDecorate, {var, kComponent, s.component});
        interface.push_back(var);
        const u32 none = s.type == 'i' ? izero : uzero;
        const u32 part[4] = {s.type == 'f' ? x : none, s.type == 'f' ? y : none, s.type == 'f' ? zero : none, s.type == 'f' ? one : none};
        u32 value = part[0];
        if (s.count > 1) {
            value = next++;
            put(body, 80, {type, value}, std::span(part, static_cast<size_t>(s.count)));
        }
        put(body, 62, {var, value});
    }
    put(body, 253, {});
    put(body, 56, {});
    put(head, 17, {1});     // Shader
    put(head, 14, {0, 1});  // Logical, GLSL450
    constexpr u32 kMain[] = {0x6E69616D, 0};  // "main"
    std::vector<u32> rest(std::begin(kMain), std::end(kMain));
    rest.insert(rest.end(), interface.begin(), interface.end());
    put(head, kEntryPoint, {0, main}, rest);
    head[3] = next;
    for (const auto* part : {&decorations, &types, &body}) head.insert(head.end(), part->begin(), part->end());
    return head;
}

}  // namespace blit
