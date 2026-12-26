// The newer objects of a MAT-file that refer to each other (matfile.hpp):
// each shown whole where it is first met, one inside itself by the name it
// was met by, and many that all refer to all in no time and little room;
// and those of a v7.3 file, whose cells its HDF5 reader hands on.
// The file is written here, its subsystem as MATLAB lays it out.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "matfile.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

namespace {

std::string u32s(const std::vector<u32>& v) {
    std::string s(v.size() * 4, '\0');
    std::memcpy(s.data(), v.data(), s.size());
    return s;
}

// An element: its type, its size, its bytes, padded to 8.
std::string element(u32 type, std::string data) {
    std::string s = u32s({type, static_cast<u32>(data.size())}) + data;
    s.resize((s.size() + 7) / 8 * 8);
    return s;
}

constexpr u32 kInt8 = 1, kUint8 = 2, kInt32 = 5, kUint32 = 6, kMatrix = 14;
constexpr u32 kCell = 1, kStruct = 2, kDoubleClass = 6, kUint8Class = 9, kUint32Class = 13, kOpaque = 17;

std::string matrix(u32 cls, std::vector<u32> dims, const std::string& name, const std::string& rest) {
    return element(kMatrix, element(kUint32, u32s({cls, 0})) + element(kInt32, u32s(dims)) + element(kInt8, name) + rest);
}
std::string bytes(const std::string& name, const std::string& b) { return matrix(kUint8Class, {1, static_cast<u32>(b.size())}, name, element(kUint8, b)); }
std::string cells(const std::vector<std::string>& all) {
    std::string rest;
    for (const std::string& c : all) rest += c;
    return matrix(kCell, {static_cast<u32>(all.size()), 1}, "", rest);
}
// An object's number (and its class's), as a property's value holds it.
std::string reference(u32 object) { return matrix(kUint32Class, {6, 1}, "", element(kUint32, u32s({0xDD000000, 2, 1, 1, object, 1}))); }
std::string opaque(const std::string& name, const std::string& cls, const std::string& inner) {
    return element(kMatrix, element(kUint32, u32s({kOpaque, 0})) + element(kInt8, name) + element(kInt8, "MCOS") + element(kInt8, cls) + inner);
}

// A file whose variables name objects of one class, "node", whose
// properties (each a name and the object it is) are given: object 1's first.
struct Prop {
    std::string name;
    u32 object;
};
// The subsystem's cells: what each object is, one empty, the properties' values, the defaults.
std::vector<std::string> subsystem(const std::vector<std::vector<Prop>>& objects) {
    std::vector<std::string> names{"node"}, values;
    std::string blocks(8, '\0'), list(24, '\0');
    for (size_t i = 0; i < objects.size(); ++i) {
        std::string block = u32s({static_cast<u32>(objects[i].size())});
        for (const Prop& p : objects[i]) {
            u32 n = 0;
            while (n < names.size() && names[n] != p.name) ++n;
            if (n == names.size()) names.push_back(p.name);
            block += u32s({n + 1, 1, static_cast<u32>(values.size())});
            values.push_back(reference(p.object));
        }
        block.resize((block.size() + 7) / 8 * 8);
        blocks += block;
        list += u32s({1, 0, 0, 0, static_cast<u32>(i) + 1, static_cast<u32>(i) + 1});
    }
    std::string text;
    for (const std::string& n : names) text += n + '\0';
    text.resize((text.size() + 7) / 8 * 8);
    const u32 a = 40 + static_cast<u32>(text.size()), b = a + 32, c = b, d = c + static_cast<u32>(list.size()), e = d + static_cast<u32>(blocks.size());
    const std::string about = u32s({4, static_cast<u32>(names.size()), a, b, c, d, e, e, e, e}) + text + u32s({0, 0, 0, 0, 0, 1, 0, 0}) + list + blocks;
    std::vector<std::string> wrapper{bytes("", about), cells({})};
    wrapper.insert(wrapper.end(), values.begin(), values.end());
    wrapper.push_back(cells({cells({}), cells({})}));
    return wrapper;
}
std::string file(const std::vector<std::pair<std::string, u32>>& vars, const std::vector<std::vector<Prop>>& objects) {
    const std::vector<std::string> wrapper = subsystem(objects);
    const std::string whole = matrix(kStruct, {1, 1}, "", element(kInt32, u32s({5})) + element(kInt8, std::string("MCOS\0", 5)) + opaque("", "FileWrapper__", cells(wrapper)));
    std::string out = "MATLAB 5.0 MAT-file, written by a test";
    out.resize(124, ' ');
    out += std::string("\x00\x01IM", 4);
    for (const auto& [name, object] : vars) out += opaque(name, "node", reference(object));
    return out + bytes("", std::string("\x00\x01IM\0\0\0\0", 8) + whole);
}

std::string shown(const MatValue& v) {
    if (!v.note.empty()) return "(" + v.note + ")";
    std::string s = mat_class_name(v) + "{";
    for (size_t i = 0; i < v.kids.size(); ++i) s += (i ? " " : "") + v.kids[i].name + "=" + shown(v.kids[i]);
    return s + "}";
}

std::string read(const std::string& f) {
    MatFile m;
    std::string why, s;
    if (!mat_read(f, &m, &why)) return "no: " + why;
    for (const MatValue& v : m.vars) s += (s.empty() ? "" : " | ") + v.name + "=" + shown(v);
    return s;
}

u64 count(const MatValue& v) {
    u64 n = 1;
    for (const MatValue& k : v.kids) n += count(k);
    return n;
}

}  // namespace

int main() {
    // A list linked both ways, and a second variable at its second node.
    const std::vector<std::vector<Prop>> list{{{"next", 2}}, {{"prev", 1}, {"next", 3}}, {{"prev", 2}}};
    check("a list linked both ways", read(file({{"head", 1}, {"second", 2}}, list)),
          "head=node{next=node{prev=(the same node object as head) next=node{prev=(the same node object as head.next)}}} | "
          "second=node{prev=node{next=(the same node object as head.next)} next=node{prev=(the same node object as head.next)}}");
    check("one that is its own", read(file({{"x", 1}}, {{{"self", 1}}})), "x=node{self=(the same node object as x)}");
    // Every one of many refers to every other: each way through them would be
    // told apart, 20 x 19 x 18 x ... of them.
    std::vector<std::vector<Prop>> all(20);
    for (u32 i = 0; i < all.size(); ++i)
        for (u32 k = 0; k < all.size(); ++k)
            if (k != i) all[i].push_back({"to" + std::to_string(k + 1), k + 1});
    const auto from = std::chrono::steady_clock::now();
    MatFile m;
    std::string why;
    const bool ok = mat_read(file({{"a", 1}, {"b", 20}}, all), &m, &why);
    const auto took = std::chrono::steady_clock::now() - from;
    check("all that refer to all are read", ok ? std::to_string(m.vars.size()) : why, "2");
    check("in little room", ok && count(m.vars[0]) + count(m.vars[1]) < 1'000'000 ? "yes" : "no", "yes");
    check("in little time", took < std::chrono::seconds(20) ? "yes" : "no", "yes");
    // The same cells handed on by a v7.3 file's reader; a large array of
    // the first object's sent as its size alone (cell 2), then whole.
    std::vector<std::string> sent = subsystem(list);
    const std::string head = opaque("head", "node", reference(1)), second = opaque("second", "node", reference(2));
    std::vector<u32> left_out;
    check("a v7.3 file's", mat_read_objects(cells(sent) + head, &m, &left_out, &why) ? shown(m.vars[0]) : why,
          "node{next=node{prev=(the same node object as head) next=node{prev=(the same node object as head.next)}}}");
    check("nothing left out", std::to_string(left_out.size()), "0");
    sent[2] = matrix(kDoubleClass, {1, 3}, "", element(9, ""));
    const bool partly = mat_read_objects(cells(sent) + second + head, &m, &left_out, &why);
    check("one left out: its size", partly ? mat_size(m.vars[1].kids[0]) + (m.vars[1].kids[0].left_out ? ", left out" : "") : why, "1x3, left out");
    check("where it is", left_out.size() == 1 ? std::to_string(left_out[0]) : std::to_string(left_out.size()) + " of them", "2");
    const auto objects = std::make_shared<const MatFile>(m);
    const auto t = mat_value_table(objects, 1);
    std::vector<std::string> cols;
    if (t) t->row(0, cols);
    check("an object's table: its properties", cols.size() == 4 ? cols[0] + " " + cols[1] + " " + cols[2] : "none", "next double 1x3");
    left_out.clear();
    check("no subsystem: said", mat_read_objects(cells({}) + head, &m, &left_out, &why) ? std::string(m.vars[0].note.find("could not be read") != std::string::npos ? "said" : "not said") + (mat_value_table(std::make_shared<const MatFile>(m), 0) ? ", a table" : "") : why, "said");
    check("cut short", mat_read_objects((cells(sent) + head).substr(0, cells(sent).size() + 40), &m, nullptr, &why) ? "read" : "not read", "not read");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("matobjects: all passed\n");
    return failed ? 1 : 0;
}
