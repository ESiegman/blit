// The graphs GPU libraries print of themselves as DOT: CUDA's and HIP's (the
// same function by two names, their labels alike but not the same) and
// SYCL's. What a node is comes from the word its label has for it, by a
// table; what else is known of it, from the label's fields, however they
// are nested.
#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <set>

#include "addrsrc.hpp"
#include "dot.hpp"
#include "gpugraph.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && static_cast<u8>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<u8>(s.back()) <= ' ') s.remove_suffix(1);
    return s;
}

bool number(std::string_view s, u64* out) {
    s = trim(s);
    const bool hex = s.starts_with("0x");
    if (hex) s.remove_prefix(2);
    const auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), *out, hex ? 16 : 10);
    return err == std::errc() && end == s.data() + s.size() && !s.empty();
}

// What a type's word makes of a node. The first row a word starts with is
// its; "" as the name: the word itself.
struct TypeWord {
    const char* word;
    GpuOp op;
    const char* name;
};
constexpr TypeWord kTypes[] = {
    // CUDA's and HIP's.
    {"KERNEL", GpuOp::kKernel, ""},
    {"MEMCPY", GpuOp::kCopy, "Copy"},
    {"MEMSET", GpuOp::kFill, "Memory set"},
    {"HOST", GpuOp::kHost, "Host function"},
    {"EVENT_RECORD", GpuOp::kWait, "Record an event"},
    {"EVENT_WAIT", GpuOp::kWait, "Wait for an event"},
    {"WAIT_EVENT", GpuOp::kWait, "Wait for an event"},
    {"EXT_SEMAPHORE_SIGNAL", GpuOp::kWait, "Signal a semaphore"},
    {"EXT_SEMAPHORE_WAIT", GpuOp::kWait, "Wait for a semaphore"},
    {"EXT_SEMAS_SIGNAL", GpuOp::kWait, "Signal a semaphore"},
    {"EXT_SEMAS_WAIT", GpuOp::kWait, "Wait for a semaphore"},
    {"EXTERNAL_SEMAPHORE_SIGNAL", GpuOp::kWait, "Signal a semaphore"},
    {"EXTERNAL_SEMAPHORE_WAIT", GpuOp::kWait, "Wait for a semaphore"},
    {"BATCH_MEM_OP", GpuOp::kWait, "Memory waits and writes"},
    {"MEM_ALLOC", GpuOp::kMemory, "Allocate"},
    {"MEM_FREE", GpuOp::kMemory, "Free"},
    {"CONDITIONAL", GpuOp::kGraph, "Conditional"},
    {"GRAPH", GpuOp::kGraph, "Graph"},
    {"EMPTY", GpuOp::kEmpty, "Empty"},
    // SYCL's.
    {"CGExecKernel", GpuOp::kKernel, ""},
    {"CGCopy Device-to-Host", GpuOp::kCopy, "Copy, GPU to host"},
    {"CGCopy Host-to-Device", GpuOp::kCopy, "Copy, host to GPU"},
    {"CGCopy Device-to-Device", GpuOp::kCopy, "Copy, on the GPU"},
    {"CGCopyToDeviceGlobal", GpuOp::kCopy, "Copy to a device global"},
    {"CGCopyFromDeviceGlobal", GpuOp::kCopy, "Copy from a device global"},
    {"CGCopy", GpuOp::kCopy, "Copy"},
    {"CGCUpdateHost", GpuOp::kCopy, "Copy, GPU to host"},
    {"CGUpdateHost", GpuOp::kCopy, "Copy, GPU to host"},
    {"CGReadWriteHostPipe", GpuOp::kCopy, "Host pipe"},
    {"CGFill", GpuOp::kFill, "Fill"},
    {"CGMemset", GpuOp::kFill, "Memory set"},
    {"CGPrefetch", GpuOp::kMemory, "Prefetch"},
    {"CGAdvise", GpuOp::kMemory, "Memory advice"},
    {"CGAsyncAlloc", GpuOp::kMemory, "Allocate"},
    {"CGAsyncFree", GpuOp::kMemory, "Free"},
    {"CGHostTask", GpuOp::kHost, "Host task"},
    {"CGBarrier", GpuOp::kWait, "Barrier"},
    {"None", GpuOp::kEmpty, "Empty"},
};
const TypeWord* type_of(std::string_view word) {
    for (const TypeWord& t : kTypes)
        if (word.starts_with(t.word)) return &t;
    return nullptr;
}

constexpr std::pair<std::string_view, const char*> kDirections[] = {
    {"HtoD", "host to GPU"}, {"DtoH", "GPU to host"}, {"DtoD", "GPU to GPU"}, {"PtoP", "GPU to GPU"}, {"HtoH", "host to host"},
    {"HtoA", "host to array"}, {"AtoH", "array to host"}, {"DtoA", "GPU to array"}, {"AtoD", "array to GPU"}, {"AtoA", "array to array"},
};

// A record's label as its fields are nested: {a | {b | c}}.
struct Field {
    std::string leaf;
    std::vector<Field> in;
    bool list() const { return !in.empty(); }
    bool flat() const { return list() && std::ranges::none_of(in, &Field::list); }
};
Field record(std::string_view s, size_t& at, int depth) {
    Field out;
    std::string text;
    bool had = false;
    auto end = [&] {
        if (const std::string_view t = trim(text); !t.empty() && !had) out.in.push_back({std::string(t), {}});
        text.clear(), had = false;
    };
    while (at < s.size()) {
        const char c = s[at++];
        if (c == '\\' && at < s.size()) {
            if (const char e = s[at++]; e == 'n' || e == 'l' || e == 'r') text += '\n';
            else text += e;
        } else if (c == '{' && depth < 16) {
            Field f = record(s, at, depth + 1);
            if (f.list()) out.in.push_back(std::move(f)), had = true;
        } else if (c == '}') {
            break;
        } else if (c == '|') {
            end();
        } else {
            text += c;
        }
    }
    end();
    return out;
}

using Fields = std::vector<std::pair<std::string, std::string>>;

// The names and values in such a label: a name beside its value, names in one
// list and their values in the next, a name in front of several.
void pairs_of(const Field& f, const std::string& before, Fields* out) {
    const std::vector<Field>& in = f.in;
    auto add = [&](const std::string& name, const std::string& value) { out->push_back({before.empty() ? name : before + " " + name, value}); };
    if (f.flat()) {
        if (in.size() == 2) add(in[0].leaf, in[1].leaf);
        else if (in.size() > 2) add(in[0].leaf, in[1].leaf), out->push_back({"name", in[2].leaf});  // ({ID | 0 | name})
        return;
    }
    const size_t first = !in.empty() && !in[0].list() ? 1 : 0;
    const std::string under = first ? (before.empty() ? "" : before + " ") + in[0].leaf : before;
    const size_t lists = in.size() - first;
    auto flat = [&](size_t k) { return in[first + k].flat(); };
    auto size = [&](size_t k) { return in[first + k].in.size(); };
    if (lists == 2 && flat(0) && flat(1) && size(0) == size(1)) {
        for (size_t k = 0; k < size(0); ++k) out->push_back({(under.empty() ? "" : under + " ") + in[first].in[k].leaf, in[first + 1].in[k].leaf});
        return;
    }
    if (lists == 3 && flat(0) && flat(1) && flat(2) && size(1) == size(2) && size(1) % size(0) == 0 && size(1) > size(0)) {
        const size_t each = size(1) / size(0);
        for (size_t k = 0; k < size(1); ++k) out->push_back({in[first].in[k / each].leaf + " " + in[first + 1].in[k].leaf, in[first + 2].in[k].leaf});
        return;
    }
    for (size_t k = first; k < in.size(); ++k)
        if (in[k].list()) pairs_of(in[k], under, out);
}

const std::string* field(const Fields& f, std::string_view name) {
    for (const auto& [n, v] : f)
        if (n == name) return &v;
    return nullptr;
}

// "8 x 8 x 1" without its ones at the end.
std::string dims(std::string_view s) {
    s = trim(s);
    if (s.starts_with('(')) s = s.substr(1, s.find(')') == std::string_view::npos ? s.size() : s.find(')') - 1);
    std::vector<std::string> parts{""};
    for (const char c : s) {
        if (c == ',') parts.emplace_back();
        else if (c != ' ') parts.back() += c;
    }
    while (parts.size() > 1 && parts.back() == "1") parts.pop_back();
    std::string out;
    for (const std::string& p : parts) out += (out.empty() ? "" : " \xC3\x97 ") + p;
    return out;
}

// A kernel with its launch behind it, "name<<<(8,8,1),(32,1,1),0>>>", taken apart.
std::string launch(std::string* name) {
    const size_t at = name->rfind("<<<"), end = name->rfind(">>>");
    if (at == std::string::npos || end == std::string::npos || end < at) return {};
    const std::string inside = name->substr(at + 3, end - at - 3);
    name->resize(at);
    std::vector<std::string> parts{""};
    int depth = 0;
    for (const char c : inside) {
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        if (c == ',' && depth == 0) parts.emplace_back();
        else parts.back() += c;
    }
    if (parts.size() < 2) return {};
    const std::string groups = dims(parts[0]);
    return groups + (groups == "1" ? " group of " : " groups of ") + dims(parts[1]);
}

std::vector<std::string> lines_of(std::string_view label) {
    std::vector<std::string> out{""};
    for (size_t i = 0; i < label.size(); ++i) {
        if (label[i] == '\\' && i + 1 < label.size()) {
            const char e = label[++i];
            if (e == 'n' || e == 'l' || e == 'r') out.emplace_back();
            else out.back() += e;
        } else if (label[i] == '\n') {
            out.emplace_back();
        } else {
            out.back() += label[i];
        }
    }
    std::vector<std::string> said;
    for (const std::string& l : out)
        if (const std::string_view t = trim(l); !t.empty()) said.emplace_back(t);
    return said;
}

u64 product(const Fields& f, std::initializer_list<std::string_view> names) {
    u64 all = 1, v = 0;
    for (const std::string_view n : names)
        if (const std::string* s = field(f, n); s && number(*s, &v)) all *= v;
    return all;
}

void copy_said(GpuGraphNode* n, std::string_view direction) {
    for (const auto& [word, said] : kDirections)
        if (direction == word) n->name += std::string(", ") + said;
}

void sized(GpuGraphNode* n, u64 bytes) {
    n->bytes = bytes;
    if (bytes) n->what += (n->what.empty() ? "" : ", ") + graph_bytes(bytes);
}

void kernel_said(GpuGraphNode* n, std::string name) {
    n->op = GpuOp::kKernel;
    n->what = launch(&name);
    n->name = gpu_kernel_name(trim(name));
    if (const std::string whole = std::string(trim(name)); whole != n->name) n->fields.insert(n->fields.begin(), {"kernel", whole});
}

// A node of CUDA's or HIP's; `graphs`: the numbers of the graphs it stands
// for (a conditional's bodies: several).
GpuGraphNode cuda_node(const DotGraph::Node& d, std::vector<u64>* graphs) {
    GpuGraphNode n;
    n.line = d.line;
    const std::string& label = d.attr("label");
    auto stands_for = [&](std::string_view word) {
        if (u64 v = 0; word.starts_with("graph_") && number(word.substr(6), &v)) return graphs->push_back(v), true;
        return false;
    };
    if (trim(label).starts_with('{')) {
        size_t at = label.find('{') + 1;
        const Field f = record(label, at, 0);
        const std::string word = f.in.empty() || f.in[0].list() ? std::string() : f.in[0].leaf;
        Fields fields;
        for (size_t k = 1; k < f.in.size(); ++k)
            if (f.in[k].list()) pairs_of(f.in[k], {}, &fields);
            else stands_for(f.in[k].leaf);
        std::string name;
        for (auto& [key, v] : fields) {
            if (key == "name") name = v;
            stands_for(v);
        }
        // What says nothing of the program: a handle, a place or a size that is 0.
        for (auto& [key, v] : fields)
            if (key != "name" && key != "kind" && v != "(nil)" && v.find_first_not_of("0x.") != std::string::npos) n.fields.push_back({key, v});
        const TypeWord* t = type_of(word);
        n.op = t ? t->op : GpuOp::kOther;
        n.name = t && *t->name ? t->name : word;
        if (n.op == GpuOp::kKernel) kernel_said(&n, name);
        else if (n.op == GpuOp::kCopy) {
            if (const std::string* kind = field(fields, "kind")) copy_said(&n, *kind);
            const std::string w = "Extent Width", h = "Extent Height", z = "Extent Depth";
            if (field(fields, w)) sized(&n, product(fields, {w, h, z}));
        } else if (n.op == GpuOp::kFill) {
            if (const std::string* v = field(fields, "value")) n.what = "to " + *v;
            if (field(fields, "width")) sized(&n, product(fields, {"width", "height", "depth", "elementSize"}));
        }
        return n;
    }
    std::vector<std::string> lines = lines_of(label);
    if (!lines.empty()) {
        // "3 (topoId: 2)", or "3".
        const size_t end = lines[0].find_first_not_of("0123456789");
        if (end) {
            n.fields.push_back({"ID", lines[0].substr(0, end)});
            if (end != std::string::npos) n.fields.push_back({"order", std::string(trim(std::string_view(lines[0]).substr(end)))});
            lines.erase(lines.begin());
        }
    }
    std::string word = lines.empty() ? std::string() : lines[0];
    for (size_t k = 0; k < lines.size(); ++k) {
        if (stands_for(lines[k])) {
            n.op = GpuOp::kGraph;
            if (n.name.empty()) n.name = lines[k];
            else n.fields.push_back({"runs", lines[k]});
        } else if (const size_t type = lines[k].find("Type: "); type != std::string::npos) {  // ("Handle: 1Type: WHILE")
            n.name = "Conditional, " + lines[k].substr(type + 6);
            n.op = GpuOp::kGraph;
        } else if (const size_t colon = lines[k].find(':'); k > 0 && colon != std::string::npos && lines[k].find("::") == std::string::npos && lines[k].find('(') == std::string::npos) {  // ("StreamId:0", with HIP's DEBUG_HIP_GRAPH_DOT_PRINT)
            n.fields.push_back({lines[k].substr(0, colon), std::string(trim(std::string_view(lines[k]).substr(colon + 1)))});
        }
    }
    if (n.op == GpuOp::kGraph) return n;
    const TypeWord* t = d.attr("shape") == "octagon" ? nullptr : type_of(word);
    if (!t) {
        if (lines.size() > 1 && lines[1].starts_with("<<<")) word += lines[1];
        if (word.empty()) n.name = "Node " + d.id;
        else kernel_said(&n, word);
        return n;
    }
    n.op = t->op, n.name = *t->name ? t->name : word;
    if (lines.size() > 1 && lines[1].starts_with('(')) {  // (HtoD,1024), (0,4096)
        std::string_view in = std::string_view(lines[1]).substr(1);
        in = in.substr(0, in.find(')'));
        const size_t comma = in.find(',');
        const std::string_view a = in.substr(0, comma), b = comma == std::string_view::npos ? std::string_view() : in.substr(comma + 1);
        u64 bytes = 0;
        number(b, &bytes);
        if (n.op == GpuOp::kCopy) copy_said(&n, a);
        else if (n.op == GpuOp::kFill) n.what = "to " + std::string(a);
        sized(&n, bytes);
    }
    return n;
}

GpuGraphNode sycl_node(const DotGraph::Node& d) {
    GpuGraphNode n;
    n.line = d.line;
    std::string name;
    for (const std::string& l : lines_of(d.attr("label"))) {
        if (l.starts_with("TYPE = ")) {
            const std::string word = l.substr(7);
            const TypeWord* t = type_of(word);
            n.op = t ? t->op : GpuOp::kOther;
            n.name = t && *t->name ? t->name : word.starts_with("CG") ? word.substr(2) : word;
        } else if (l.starts_with("NAME = ")) {
            name = l.substr(7);
        } else if (l.starts_with("ARGS =") || l.starts_with("ID = ")) {
            continue;
        } else if (const size_t type = l.find(") Type: "); type != std::string::npos) {  // ("0) Type: Pointer Ptr: 0x..")
            n.fields.push_back({"argument " + l.substr(0, type), l.substr(type + 8)});
        } else {  // "Src: 0x1 Dst: 0x2 Length: 64"
            for (size_t at = 0; at < l.size();) {
                const size_t colon = l.find(':', at);
                if (colon == std::string::npos) break;
                const size_t from = l.find_first_not_of(' ', colon + 1);
                if (from == std::string::npos) break;
                const size_t to = std::min(l.find(' ', from), l.size());
                n.fields.push_back({l.substr(at, colon - at), l.substr(from, to - from)});
                at = l.find_first_not_of(' ', to);
            }
            u64 bytes = 0;
            if (const std::string* length = field(n.fields, "Length"); length && number(*length, &bytes)) sized(&n, bytes);
        }
    }
    if (n.op == GpuOp::kKernel) {
        // (A kernel's name is its type's, "_ZTS...": as a type's information is asked for.)
        std::string said = demangled(name);
        if (said.starts_with("typeinfo name for ")) said.erase(0, 18);
        n.name = said.empty() ? "Kernel" : said;
        if (name != n.name && !name.empty()) n.fields.insert(n.fields.begin(), {"kernel", name});
    }
    return n;
}

// HIP leaves a quote out where it is asked for its kernels' parameters or
// attributes: style="bold, a line's end, shape="record". Put back.
std::string mended(std::string_view dot) {
    std::string out;
    out.reserve(dot.size() + 64);
    size_t had = 0;
    for (size_t at = 0; (at = dot.find("\nshape=\"", at)) != std::string_view::npos; ++at) {
        const size_t style = dot.rfind("style=\"", at);
        if (style == std::string_view::npos || dot.substr(style + 7, at - style - 7).find('"') != std::string_view::npos) continue;
        out += dot.substr(had, at - had);
        out += '"';
        had = at;
    }
    out += dot.substr(had);
    return out;
}

}  // namespace

bool gpu_graph_dot(std::string_view dot, GpuGraph* out, std::string* why) {
    *out = {}, why->clear();
    // Whose it is, by how it names or labels its nodes.
    const bool cuda = dot.find("\"graph_") != std::string_view::npos && dot.find("_node_") != std::string_view::npos;
    const bool sycl = !cuda && dot.find("label=\"ID = ") != std::string_view::npos && dot.find("TYPE = ") != std::string_view::npos;
    if (!cuda && !sycl) return false;
    const std::string text = mended(dot);
    DotGraph d;
    if (!dot_read(text, &d, why)) return false;
    GpuGraph& g = *out;
    g.kind = "graph";
    // (HIP writes a node's attributes with nothing between them.)
    g.api = sycl ? "SYCL" : text.find("\"shape=\"") != std::string::npos || text.find("\"\nshape=\"") != std::string::npos ? "HIP" : "CUDA";
    // Its clusters: a graph each (cluster_3), or a frame in one (cluster_segment_0).
    std::map<u64, u32> part_of;
    std::vector<int> cluster_part(d.clusters.size(), -1), cluster_frame(d.clusters.size(), -1);
    for (size_t c = 0; c < d.clusters.size(); ++c) {
        const DotGraph::Cluster& cl = d.clusters[c];
        u64 id = 0;
        if (cl.id.starts_with("cluster_") && number(std::string_view(cl.id).substr(8), &id)) {
            cluster_part[c] = static_cast<int>(g.parts.size());
            part_of[id] = static_cast<u32>(g.parts.size());
            g.parts.push_back({cl.label.empty() ? "graph_" + std::to_string(id) : cl.label});
        } else {
            const size_t p = cl.parent >= 0 ? static_cast<size_t>(cl.parent) : d.clusters.size();
            if (p < d.clusters.size()) cluster_part[c] = cluster_part[p];
            std::string said;
            for (const std::string& l : lines_of(cl.label)) said += (said.empty() ? "" : ", ") + l;
            cluster_frame[c] = static_cast<int>(g.frames.size());
            g.frames.push_back({said.empty() ? cl.id : said, p < d.clusters.size() ? cluster_frame[p] : -1});
        }
    }
    int loose = -1;  // (the part of the nodes in no cluster: all of SYCL's)
    std::vector<std::pair<u32, u64>> stand;  // (a node, the number of the graph it is)
    for (const DotGraph::Node& n : d.nodes) {
        std::vector<u64> graphs;
        GpuGraphNode v = cuda ? cuda_node(n, &graphs) : sycl_node(n);
        const int part = n.cluster >= 0 ? cluster_part[static_cast<size_t>(n.cluster)] : -1;
        if (part < 0 && loose < 0) loose = static_cast<int>(g.parts.size()), g.parts.push_back({d.name.empty() || d.name == "dot" ? "graph" : d.name});
        v.part = static_cast<u32>(part < 0 ? loose : part);
        v.frame = n.cluster >= 0 ? cluster_frame[static_cast<size_t>(n.cluster)] : -1;
        for (const u64 graph : graphs) stand.push_back({static_cast<u32>(g.nodes.size()), graph});
        g.nodes.push_back(std::move(v));
    }
    for (const auto& [v, graph] : stand) {
        const auto p = part_of.find(graph);
        if (p == part_of.end() || p->second == g.nodes[v].part) continue;
        if (g.parts[p->second].up < 0) g.parts[p->second].up = static_cast<int>(g.nodes[v].part);
        if (g.nodes[v].into >= 0) continue;  // (Enter goes into the first of a conditional's)
        g.nodes[v].into = static_cast<int>(p->second);
        g.nodes[v].what = fold_counted(static_cast<size_t>(std::ranges::count(g.nodes, p->second, &GpuGraphNode::part)), "operation", "operations");
    }
    std::set<std::pair<size_t, size_t>> had;
    size_t across = 0;
    for (const DotGraph::Edge& e : d.edges) {
        if (e.from == e.to || !had.emplace(e.from, e.to).second) continue;
        if (g.nodes[e.from].part != g.nodes[e.to].part) {
            ++across;
            continue;
        }
        const auto label = e.attrs.find("label");
        g.edges.push_back({static_cast<u32>(e.from), static_cast<u32>(e.to), label != e.attrs.end() ? label->second : std::string()});
    }
    if (across) g.note = fold_counted(across, "dependency goes", "dependencies go") + " from one graph into another, and " + (across == 1 ? "is" : "are") + " not drawn.";
    return true;
}

}  // namespace blit
