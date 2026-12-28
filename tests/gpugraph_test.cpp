// The work given to a GPU as one graph (src/editor/gpugraph.hpp): what CUDA,
// HIP and SYCL print of theirs (tests/gpugraphs, each written the way the
// library's own source writes it, HIP's lost quote among them), a captured
// frame's command buffers (tests/graphics, and Vulkan and Direct3D 12 frames
// with several queues written here), what the page draws of them, and graphs
// too large for one diagram.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>

#include "diagramtab.hpp"
#include "dot.hpp"
#include "gfxcommands.hpp"
#include "gpugraph.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.contains(part)) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s: no \"%s\" in\n%s\n", what.c_str(), part.c_str(), text.substr(0, 4000).c_str());
}

std::string dir;
std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    if (!f) check("reading " + name, false);
    return s.str();
}

// "part name: NAME [what] <- 1 2; ...", its nodes numbered from 1 as they are in it.
std::string words(const GpuGraph& g) {
    std::string out;
    for (u32 p = 0; p < g.parts.size(); ++p) {
        out += g.parts[p].name + (g.parts[p].up >= 0 ? " in " + g.parts[static_cast<size_t>(g.parts[p].up)].name : "") + ":\n";
        for (u32 v = 0; v < g.nodes.size(); ++v) {
            const GpuGraphNode& n = g.nodes[v];
            if (n.part != p) continue;
            std::string frames;
            for (int f = n.frame; f >= 0; f = g.frames[static_cast<size_t>(f)].parent) frames = g.frames[static_cast<size_t>(f)].name + " / " + frames;
            out += "  " + std::to_string(v) + " " + frames + gpu_op_word(n.op, 1) + ": " + n.name + (n.what.empty() ? "" : " [" + n.what + "]");
            if (n.into >= 0) out += " into " + g.parts[static_cast<size_t>(n.into)].name;
            std::set<u32> from;
            for (const GpuGraphEdge& e : g.edges)
                if (e.to == v) from.insert(e.from);
            for (const u32 f : from) out += (f == *from.begin() ? " after " : ", ") + std::to_string(f);
            out += "\n";
        }
    }
    return out;
}
GpuGraph dot(const std::string& name) {
    GpuGraph g;
    std::string why;
    check(name + " read", gpu_graph_dot(file(name), &g, &why));
    check(name + ": no reason", why, "");
    return g;
}
std::string fields(const GpuGraphNode& n) {
    std::string out;
    for (const auto& [k, v] : n.fields) out += (out.empty() ? "" : "; ") + k + "=" + v;
    return out;
}

void dots() {
    const GpuGraph cuda = dot("cuda.dot");
    check("CUDA's", cuda.api, "CUDA");
    check("CUDA's nodes", words(cuda),
          "graph_1:\n"
          "  0 copy: Copy, host to GPU [4 KB]\n"
          "  1 kernel: scale [4 groups of 256] after 0\n"
          "  2 kernel: shift [4 groups of 256] after 0\n"
          "  3 fill: Memory set [to 0, 4 KB]\n"
          "  4 graph inside it: Conditional, WHILE [2 operations] into graph_2 after 1, 2, 3\n"
          "  5 host function: Host function after 1, 4\n"
          "graph_2 in graph_1:\n"
          "  6 kernel: (anonymous namespace)::step<float> [1 group of 1]\n"
          "  7 empty node: Empty after 6\n");
    has("a kernel's fields", fields(cuda.nodes[2]), "kernel=_Z5shiftPffi; ID=2 (topoId: 3); node handle=0x000055A0C4E1C9A8; func handle=0x000055A0C4DF6B10; priority=1");
    has("a copy's fields", fields(cuda.nodes[0]), "srcPtr ptr=0x00007f10c0000000; srcPtr xsize=1024");
    has("a copy's fields, their ends", fields(cuda.nodes[0]), "dstPtr ptr=0x0000000204000000");
    check("a node's line", std::to_string(cuda.nodes[1].line), "11");

    const GpuGraph plain = dot("hip.dot"), params = dot("hip-params.dot"), verbose = dot("hip-verbose.dot");
    for (const GpuGraph* g : {&plain, &params, &verbose}) check("HIP's", g->api, "HIP");
    auto hip_words = [](const std::string& blur, const std::string& set, const std::string& inner) {
        return "graph_0:\n"
               "  0 copy: Copy, host to GPU [1 MB]\n"
               "  1 fill: Memory set [" + set + "] after 0\n"
               "  2 kernel: blur" + blur + " after 1\n"
               "  3 graph inside it: graph_1 [2 operations] into graph_1 after 1\n"
               "  4 copy: Copy, GPU to host [1 MB] after 0, 2, 3\n"
               "  5 wait or signal: Record an event after 4\n"
               "graph_1 in graph_0:\n"
               "  6 kernel: normalise" + inner + "\n"
               "  7 memory operation: Free after 6\n";
    };
    check("HIP's nodes", words(plain), hip_words("<float>", "to 0, 64 KB", ""));
    // The same graph as ROCm 10.1 printed it of a run on an RX 7900 XT (tests/gpu/real/graph.hip).
    auto ran = [](const std::string& groups) {
        return "graph_0:\n"
               "  0 copy: Copy, host to GPU [16 KB]\n"
               "  1 kernel: scale" + groups + " after 0\n"
               "  2 kernel: scale" + groups + " after 0\n"
               "  3 kernel: add" + groups + " after 1, 2\n"
               "  4 copy: Copy, GPU to host [16 KB] after 3\n";
    };
    check("a real one, plain", words(dot("hip-7900xt.dot")), ran(""));
    check("a real one, with every field", words(dot("hip-7900xt-verbose.dot")), ran(" [64 groups of 64]"));
    check("HIP's with its kernels' parameters, a quote lost", words(params), hip_words("<float> [64 \xC3\x97 64 groups of 16 \xC3\x97 16]", "to 0, 64 KB", " [128 groups of 256]"));
    check("HIP's, all said", words(verbose), hip_words(" [64 \xC3\x97 64 groups of 16 \xC3\x97 16]", "to 7, 64 KB", ""));
    check("its parameters kept", fields(params.nodes[2]).contains("kernel=void blur<float>(float const*, float*, int)"));
    check("the lines are the file's", std::to_string(params.nodes[5].line), std::to_string(plain.nodes[5].line + 1));

    const GpuGraph sycl = dot("sycl.dot");
    check("SYCL's", sycl.api, "SYCL");
    check("SYCL's nodes", words(sycl),
          "graph:\n"
          "  0 copy: Copy, host to GPU\n"
          "  1 kernel: ScaleIt after 0\n"
          "  2 kernel: demo::Step<float> after 0\n"
          "  3 copy: Copy [4 KB] after 1, 2\n"
          "  4 fill: Fill [1.5 KB]\n"
          "  5 host function: Host task after 3, 4\n"
          "  6 other node: NewThing\n");
    has("a kernel's arguments", fields(sycl.nodes[1]), "argument 0=Accessor Ptr: 0x55a200; argument 1=STD_Layout Ptr: 0x55a210");

    GpuGraph g;
    std::string why = "x";
    check("another DOT is not one", !gpu_graph_dot("digraph app { a -> b }", &g, &why));
    check("and that is no fault", why, "");
    check("a damaged one", !gpu_graph_dot("\"graph_0_node_0\" -> \"graph_0_node_1\"", &g, &why));
    has("says why", why, "not a DOT graph");
    // HIP's groups of what runs on one stream.
    check("segments", gpu_graph_dot("digraph dot {\nsubgraph cluster_0 {\nlabel=\"graph_0\"graph[style=\"dashed\"];\nsubgraph cluster_segment_0 {\nlabel=\"Segment 0\\nStream: 1\\nLevel: 0\";\nstyle=\"rounded,filled\";\n\n\"graph_0_node_0\"[style=\"solid\"shape=\"rectangle\"label=\"0\nEMPTY\nStreamId:1\"];\n}\n}\n}\n", &g, &why));
    check("a segment's node", words(g), "graph_0:\n  0 Segment 0, Stream: 1, Level: 0 / empty node: Empty\n");
    check("its stream", fields(g.nodes[0]), "ID=0; StreamId=1");
    // Any damage: no crash, whatever is said.
    std::mt19937 r(7);
    for (const char* name : {"cuda.dot", "hip-verbose.dot", "hip-params.dot", "sycl.dot"}) {
        const std::string whole = file(name);
        for (int k = 0; k < 1500; ++k) {
            std::string t = whole;
            for (int j = 0; j < 4; ++j) {
                const size_t at = r() % t.size();
                if (r() % 2) t[at] = "{}|<>\"\\\n[]=;0("[r() % 14];
                else t.erase(at, r() % 40);
            }
            if (gpu_graph_dot(t, &g, &why)) (void)gpu_graph_page(g, "x", 0, "x");
        }
    }
}

// The DOT reader itself.
void reader() {
    DotGraph g;
    std::string why;
    check("read", dot_read("digraph G {\n  label=whole; rankdir=LR\n  node [shape=box]\n  a -> b:p:n -> c [label=x]\n  subgraph s1 { graph [label=\"In\"]; b; subgraph { d [shape=circle, label=\"\n two\"] } }\n  \"a\n\" -- c\n}", &g, &why));
    std::string said = g.name + "," + g.label + "," + g.direction;
    for (const DotGraph::Node& n : g.nodes) said += "; " + (n.id == "a\n" ? std::string("a'") : n.id) + "@" + std::to_string(n.line) + " " + n.attr("shape") + " in " + std::to_string(n.cluster);
    check("its nodes", said, "G,whole,LR; a@4 box in -1; b@4 box in -1; c@4 box in -1; d@5 circle in 1; a'@7 box in -1");
    said.clear();
    for (const DotGraph::Edge& e : g.edges) said += std::to_string(e.from) + (e.arrow ? ">" : "-") + std::to_string(e.to) + " ";
    check("its edges", said, "0>1 1>2 4-2 ");
    check("its subgraphs", g.clusters.size() == 2 && g.clusters[0].label == "In" && g.clusters[1].parent == 0);
    check("a string left open", dot_read("digraph { a \"", &g, &why) && g.nodes.size() == 2);
}

// A node of a graph made here.
GpuGraphNode made(GpuOp op, const std::string& name, u32 part = 0) {
    GpuGraphNode n;
    n.op = op, n.name = name, n.part = part;
    return n;
}

void pages() {
    const GpuGraph cuda = dot("cuda.dot");
    const DiagramPage page = gpu_graph_page(cuda, "/w/cuda.dot", 0, "cuda.dot");
    check("the title", page.title, "Graph: cuda.dot");
    check("the heading", page.heading, "CUDA graph: cuda.dot");
    check("a diagram for each graph", page.diagrams.size() == 2 && page.diagrams[1].up == 0 && page.diagrams[1].name == "graph_2");
    check("what the first comes to", page.diagrams[0].about,
          "2 kernels, 1 copy (4 KB), 1 fill (4 KB), 1 host function, 1 graph inside it. The longest chain is 4 of 6 (thick), 2 side by side at the widest. Dotted: 1 dependency that others already give.");
    const std::string& s = page.diagrams[0].source;
    has("a copy's box", s, "n0[/\"Copy, host to GPU<br>4 KB\"/]:::copy");
    has("a kernel's", s, "n1[\"scale<br>4 groups of 256\"]:::kernel");
    has("a graph's", s, "n4[[\"Conditional, WHILE<br>2 operations\"]]");
    has("the longest chain", s, "n0 ==> n1");
    has("another way", s, "n0 --> n2");
    has("what others say", s, "n1 -.-> n5");
    check("a kernel leads to its line", page.nodes[1].file == "/w/cuda.dot" && page.nodes[1].line == 11);
    check("a graph is gone into", std::to_string(page.nodes[4].into), "1");
    has("the table", page.details, "| 2 | scale | 4 groups of 256 | 1 | kernel \\_Z5scalePffi");

    // No operation, and a circle.
    GpuGraph none;
    none.api = "CUDA", none.kind = "graph";
    has("nothing in it", gpu_graph_page(none, "", 0, "x").diagrams[0].why, "no operations");
    GpuGraph ring;
    ring.api = "CUDA", ring.kind = "graph", ring.parts = {{"g"}};
    ring.nodes = {made(GpuOp::kKernel, "a"), made(GpuOp::kKernel, "b")};
    ring.edges = {{0, 1, {}}, {1, 0, {}}};
    has("a circle is said", gpu_graph_page(ring, "", 0, "x").diagrams[0].about, "go in a circle");

    // A graph of thousands: diagrams that can be read, and every node on one.
    GpuGraph big;
    big.api = "CUDA", big.kind = "graph", big.parts = {{"big"}};
    std::mt19937 r(3);
    for (u32 v = 0; v < 3000; ++v) {
        big.nodes.push_back(made(v % 5 ? GpuOp::kKernel : GpuOp::kCopy, "op" + std::to_string(v)));
        big.nodes.back().frame = static_cast<int>(v / 700);
        for (u32 k = 0; v && k < 1 + v % 2; ++k) {
            const u32 from = v - 1 - static_cast<u32>(r() % std::min(v, 6u));
            if (std::ranges::none_of(big.edges, [&](const GpuGraphEdge& e) { return e.from == from && e.to == v; })) big.edges.push_back({from, v, {}});
        }
    }
    for (int f = 0; f < 5; ++f) big.frames.push_back({"frame " + std::to_string(f), f ? 0 : -1});
    const DiagramPage many = gpu_graph_page(big, "", 0, "big");
    std::vector<size_t> on(many.diagrams.size());
    size_t own = 0;
    for (const DiagramNode& n : many.nodes) ++on[n.diagram], own += n.into < 0;
    check("each node once", std::to_string(own), "3000");
    check("none too large", std::ranges::all_of(on, [](size_t n) { return n <= 2 * kFoldMost; }));
    check("each leads back to the first", std::ranges::all_of(many.diagrams, [&](const DiagramPart& p) { return &p == &many.diagrams[0] || (p.up >= 0 && p.up < static_cast<int>(many.diagrams.size())); }));
    has("frames where their nodes are", many.diagrams.back().source, "subgraph f");
    // What is implied is right: with it left out, every node still comes after the same ones.
    const GpuGraphShape shape = gpu_graph_shape(big, 0);
    auto reach = [&](bool all) {
        std::vector<std::set<u32>> before(400);
        for (const u32 v : shape.order) {
            if (v >= 400) continue;
            for (size_t e = 0; e < big.edges.size(); ++e)
                if (big.edges[e].to == v && (all || !shape.implied[e])) before[v].insert(big.edges[e].from), before[v].insert(before[big.edges[e].from].begin(), before[big.edges[e].from].end());
        }
        return before;
    };
    check("some are implied", std::ranges::count(shape.implied, true) > 100);
    check("the same without them", reach(true) == reach(false));
    check("in an order they can run in", std::ranges::all_of(big.edges, [&, place = [&] {
        std::vector<size_t> p(3000);
        for (size_t k = 0; k < shape.order.size(); ++k) p[shape.order[k]] = k;
        return p;
    }()](const GpuGraphEdge& e) { return place[e.from] < place[e.to]; }));
}

// ---------------------------------------------------------------- captures

struct Xml {
    std::string text;
    std::string api;
    int id = 2000;
    explicit Xml(std::string a) : api(std::move(a)) {
        text = "<?xml version=\"1.0\"?>\n<rdc>\n<header><driver id=\"4\">" + api + "</driver><machineIdent>0</machineIdent></header>\n<chunks version=\"20\">\n";
    }
    void call(const std::string& name, const std::string& in) { text += "<chunk id=\"" + std::to_string(id) + "\" chunkIndex=\"" + std::to_string(id - 2000) + "\" name=\"" + name + "\" length=\"0\" threadID=\"1\" timestamp=\"1\" duration=\"1\">" + in + "</chunk>\n", ++id; }
    void begin() { text += "<chunk id=\"4\" chunkIndex=\"" + std::to_string(id++ - 2000) + "\" name=\"Internal::Beginning of Capture\" length=\"0\" threadID=\"1\" timestamp=\"1\" duration=\"1\"></chunk>\n"; }
    static std::string ref(const std::string& name, int id, const std::string& type = "") { return "<ResourceId name=\"" + name + "\" typename=\"" + type + "\" width=\"8\">" + std::to_string(id) + "</ResourceId>"; }
    static std::string refs(const std::string& name, const std::vector<int>& ids, const std::string& type) {
        std::string s = "<array name=\"" + name + "\">";
        for (const int i : ids) s += "<ResourceId typename=\"" + type + "\" width=\"8\">" + std::to_string(i) + "</ResourceId>";
        return s + "</array>";
    }
    static std::string word(const std::string& name, const std::string& w) { return "<enum name=\"" + name + "\" typename=\"x\" width=\"4\" string=\"" + w + "\">1</enum>"; }
    static std::string num(const std::string& name, u64 v) { return "<uint name=\"" + name + "\" typename=\"u32\" width=\"4\">" + std::to_string(v) + "</uint>"; }
    static std::string text_of(const std::string& name, const std::string& v) { return "<string name=\"" + name + "\" typename=\"string\">" + v + "</string>"; }
    static std::string in(const std::string& name, const std::string& inside) { return "<struct name=\"" + name + "\" typename=\"x\">" + inside + "</struct>"; }
    static std::string list(const std::string& name, const std::string& inside) { return "<array name=\"" + name + "\">" + inside + "</array>"; }
    static std::string item(const std::string& inside) { return "<struct typename=\"x\">" + inside + "</struct>"; }

    GpuGraph graph(GfxFrame* f, const std::string& what) {
        const auto c = std::make_shared<GfxCapture>();
        std::string why;
        check(what + " read", gfx_read_xml(text + "</chunks>\n</rdc>\n", "", c.get(), &why));
        check(what + ": its frame", gfx_frame(c, f, &why));
        GpuGraph g;
        check(what + ": its graph", gfx_command_graph(*f, &g, &why));
        check(what + ": no reason", why, "");
        return g;
    }
};

const std::string kStage = "VK_PIPELINE_STAGE_";

// A frame on two queues: shadows drawn, then ambient occlusion worked out on a
// compute queue as the scene is drawn, and both put together.
void queues() {
    Xml x("Vulkan");
    auto cb = [](int n) { return Xml::ref("commandBuffer", n, "VkCommandBuffer"); };
    auto name = [&](int id, const std::string& s) { x.call("vkSetDebugUtilsObjectNameEXT", Xml::ref("Object", id) + Xml::text_of("ObjectName", s)); };
    name(10, "Graphics queue"), name(11, "Compute queue"), name(20, "Shadows"), name(21, "Occlusion"), name(22, "Scene"), name(23, "Compose"), name(30, "Shadows ready"), name(31, "Occlusion ready"), name(32, "Shown"), name(50, "ssao"), name(60, "Shadow map"), name(33, "Acquired");
    x.begin();
    auto begin = [&](int c) { x.call("vkBeginCommandBuffer", cb(c)); };
    auto barrier = [&](int c, const std::string& a, const std::string& b, int image = 0, const std::string& old = "", const std::string& now = "") {
        x.call("vkCmdPipelineBarrier", cb(c) + Xml::word("srcStageMask", kStage + a) + Xml::word("destStageMask", kStage + b) +
                                           Xml::list("pImageMemoryBarriers", image ? Xml::item(Xml::word("oldLayout", "VK_IMAGE_LAYOUT_" + old) + Xml::word("newLayout", "VK_IMAGE_LAYOUT_" + now) + Xml::ref("image", image, "VkImage")) : ""));
    };
    auto dispatch = [&](int c) { x.call("vkCmdDispatch", cb(c) + Xml::num("x", 8) + Xml::num("y", 4) + Xml::num("z", 1)); };
    auto draw = [&](int c, int n) { x.call("vkCmdDraw", cb(c) + Xml::num("vertexCount", static_cast<u64>(n)) + Xml::num("instanceCount", 1)); };
    auto pass = [&](int c, int draws) {
        x.call("vkCmdBeginRendering", cb(c));
        for (int k = 0; k < draws; ++k) draw(c, 3);
        x.call("vkCmdEndRendering", cb(c));
    };
    begin(20);
    x.call("vkCmdBeginDebugUtilsLabelEXT", cb(20) + Xml::in("Label", Xml::text_of("pLabelName", "Cascades")));
    pass(20, 2), pass(20, 1);
    x.call("vkCmdEndDebugUtilsLabelEXT", cb(20));
    barrier(20, "LATE_FRAGMENT_TESTS_BIT", "FRAGMENT_SHADER_BIT | " + kStage + "COMPUTE_SHADER_BIT", 60, "DEPTH_STENCIL_ATTACHMENT_OPTIMAL", "SHADER_READ_ONLY_OPTIMAL");
    begin(21);
    x.call("vkCmdBindPipeline", cb(21) + Xml::word("pipelineBindPoint", "VK_PIPELINE_BIND_POINT_COMPUTE") + Xml::ref("pipeline", 50, "VkPipeline"));
    dispatch(21), dispatch(21);
    barrier(21, "COMPUTE_SHADER_BIT", "COMPUTE_SHADER_BIT");
    dispatch(21);
    begin(22);
    pass(22, 3);
    barrier(22, "COLOR_ATTACHMENT_OUTPUT_BIT", "TRANSFER_BIT");
    x.call("vkCmdCopyImage", cb(22) + Xml::ref("srcImage", 60, "VkImage") + Xml::ref("destImage", 61, "VkImage"));
    begin(23);
    barrier(23, "ALL_COMMANDS_BIT", "ALL_COMMANDS_BIT");
    pass(23, 1);
    auto submit = [&](int queue, const std::vector<int>& lists, const std::vector<int>& waits, const std::string& stage, const std::vector<int>& signals) {
        x.call("vkQueueSubmit", Xml::ref("queue", queue, "VkQueue") +
                                    Xml::list("pSubmits", Xml::item(Xml::refs("pWaitSemaphores", waits, "VkSemaphore") +
                                                                    Xml::list("pWaitDstStageMask", waits.empty() ? "" : "<enum typename=\"x\" width=\"4\" string=\"" + kStage + stage + "\">1</enum>") +
                                                                    Xml::refs("pCommandBuffers", lists, "VkCommandBuffer") + Xml::refs("pSignalSemaphores", signals, "VkSemaphore"))));
    };
    submit(10, {20}, {33}, "COLOR_ATTACHMENT_OUTPUT_BIT", {30});
    submit(11, {21}, {30}, "COMPUTE_SHADER_BIT", {31});
    submit(10, {22}, {}, "", {});
    submit(10, {23}, {31}, "FRAGMENT_SHADER_BIT", {32});
    x.call("vkQueuePresentKHR", Xml::ref("queue", 10, "VkQueue") + Xml::in("PresentInfo", Xml::refs("pWaitSemaphores", {32}, "VkSemaphore")));
    GfxFrame f;
    const GpuGraph g = x.graph(&f, "two queues");
    check("two queues", words(g),
          "The frame's command buffers:\n"
          "  0 Graphics queue / wait or signal: Wait for Acquired [before color attachment output]\n"
          "  1 Graphics queue / Shadows / Cascades / draw: Render pass [2 draws] after 0\n"
          "  2 Graphics queue / Shadows / Cascades / draw: Render pass [1 draw] after 0\n"
          "  3 Graphics queue / Shadows / wait or signal: Barrier [late fragment tests \xE2\x86\x92 fragment shader, compute shader] after 1, 2\n"
          "  4 Graphics queue / wait or signal: Signal Shadows ready after 3\n"
          "  5 Compute queue / wait or signal: Wait for Shadows ready [before compute shader] after 4\n"
          "  6 Compute queue / Occlusion / kernel: ssao [8 \xC3\x97 4 \xC3\x97 1 groups] after 5\n"
          "  7 Compute queue / Occlusion / kernel: ssao [8 \xC3\x97 4 \xC3\x97 1 groups] after 5\n"
          "  8 Compute queue / Occlusion / wait or signal: Barrier [compute shader \xE2\x86\x92 compute shader] after 6, 7\n"
          "  9 Compute queue / Occlusion / kernel: ssao [8 \xC3\x97 4 \xC3\x97 1 groups] after 8\n"
          "  10 Compute queue / wait or signal: Signal Occlusion ready after 9\n"
          "  11 Graphics queue / Scene / draw: Render pass [3 draws] after 3\n"
          "  12 Graphics queue / Scene / wait or signal: Barrier [color attachment output \xE2\x86\x92 transfer] after 11\n"
          "  13 Graphics queue / Scene / copy: vkCmdCopyImage [Shadow map \xE2\x86\x92 Image 61] after 12\n"
          "  14 Graphics queue / wait or signal: Wait for Occlusion ready [before fragment shader] after 10\n"
          "  15 Graphics queue / Compose / wait or signal: Barrier [all commands \xE2\x86\x92 all commands] after 13, 14\n"
          "  16 Graphics queue / Compose / draw: Render pass [1 draw] after 15\n"
          "  17 Graphics queue / wait or signal: Signal Shown after 16\n"
          "  18 Graphics queue / other node: Present after 17\n");
    check("the image a barrier is on", fields(g.nodes[3]), "Shadow map=depth stencil attachment \xE2\x86\x92 shader read only");
    check("signalled elsewhere", fields(g.nodes[0]), "signalled=outside the frame");
    check("an event of the capture's", f.events[static_cast<size_t>(g.nodes[13].event)].name, "vkCmdCopyImage");
    const DiagramPage page = gpu_graph_page(g, "", 5, "frame.rdc");
    check("the page's title", page.title, "Command buffers: frame.rdc");
    has("a queue around its buffers", page.diagrams[0].source, "[\"Graphics queue\"]");
    check("a node leads to its event", page.nodes[13].lines.size() == 1 && page.nodes[13].lines[0].tab == 5 && page.nodes[13].lines[0].span == g.nodes[13].event);
}

// Newer calls, and those a queue is given: Vulkan's second submit, timeline
// semaphores, events, a render pass that says what it waits for; Direct3D 12's fences.
void others() {
    Xml x("Vulkan");
    auto cb = [](int n) { return Xml::ref("commandBuffer", n, "VkCommandBuffer"); };
    const std::string s2 = "VK_PIPELINE_STAGE_2_";
    x.call("vkCreateRenderPass", Xml::in("CreateInfo", Xml::list("pDependencies", Xml::item(Xml::num("srcSubpass", 0xFFFFFFFF) + Xml::num("dstSubpass", 0) + Xml::word("srcStageMask", kStage + "TRANSFER_BIT") + Xml::word("dstStageMask", kStage + "VERTEX_INPUT_BIT")))) +
                                     Xml::ref("RenderPass", 70, "VkRenderPass"));
    x.begin();
    x.call("vkBeginCommandBuffer", cb(20));
    x.call("vkCmdFillBuffer", cb(20) + Xml::ref("destBuffer", 80, "VkBuffer"));
    x.call("vkCmdDispatch", cb(20) + Xml::num("x", 1) + Xml::num("y", 1) + Xml::num("z", 1));
    x.call("vkCmdSetEvent2", cb(20) + Xml::ref("event", 90, "VkEvent") + Xml::in("DependencyInfo", Xml::list("pMemoryBarriers", Xml::item(Xml::word("srcStageMask", s2 + "COMPUTE_SHADER_BIT") + Xml::word("dstStageMask", s2 + "RAY_TRACING_SHADER_BIT_KHR")))));
    x.call("vkCmdBeginRenderPass", cb(20) + Xml::in("RenderPassBegin", Xml::ref("renderPass", 70, "VkRenderPass")));
    x.call("vkCmdDraw", cb(20) + Xml::num("vertexCount", 3) + Xml::num("instanceCount", 1));
    x.call("vkCmdPipelineBarrier", cb(20) + Xml::word("srcStageMask", kStage + "ALL_GRAPHICS_BIT") + Xml::word("destStageMask", kStage + "ALL_GRAPHICS_BIT"));
    x.call("vkCmdEndRenderPass", cb(20));
    x.call("vkCmdWaitEvents2", cb(20) + Xml::refs("pEvents", {90}, "VkEvent") + Xml::list("pDependencyInfos", Xml::item(Xml::list("pMemoryBarriers", Xml::item(Xml::word("srcStageMask", s2 + "COMPUTE_SHADER_BIT") + Xml::word("dstStageMask", s2 + "RAY_TRACING_SHADER_BIT_KHR"))))));
    x.call("vkCmdTraceRaysKHR", cb(20) + Xml::num("width", 64) + Xml::num("height", 64) + Xml::num("depth", 1));
    x.call("vkQueueSubmit2", Xml::ref("queue", 10, "VkQueue") + Xml::list("pSubmits", Xml::item(Xml::list("pWaitSemaphoreInfos", "") + Xml::list("pCommandBufferInfos", Xml::item(Xml::ref("commandBuffer", 20, "VkCommandBuffer"))) +
                                                                                      Xml::list("pSignalSemaphoreInfos", Xml::item(Xml::ref("semaphore", 31, "VkSemaphore") + Xml::num("value", 7) + Xml::word("stageMask", s2 + "ALL_COMMANDS_BIT"))))));
    x.call("vkQueueSubmit2", Xml::ref("queue", 11, "VkQueue") + Xml::list("pSubmits", Xml::item(Xml::list("pWaitSemaphoreInfos", Xml::item(Xml::ref("semaphore", 31, "VkSemaphore") + Xml::num("value", 6) + Xml::word("stageMask", s2 + "COPY_BIT"))) + Xml::list("pCommandBufferInfos", ""))));
    x.call("vkDeviceWaitIdle", Xml::ref("device", 1, "VkDevice"));
    GfxFrame f;
    check("the newer calls", words(x.graph(&f, "newer calls")),
          "The frame's command buffers:\n"
          "  0 Queue 10 / Command buffer 20 / fill: vkCmdFillBuffer [Buffer 80]\n"
          "  1 Queue 10 / Command buffer 20 / kernel: Dispatch [1 \xC3\x97 1 \xC3\x97 1 groups]\n"
          "  2 Queue 10 / Command buffer 20 / wait or signal: Set Event 90 [after compute shader] after 1\n"
          "  3 Queue 10 / Command buffer 20 / draw: Render pass 70 [1 draw] after 0\n"
          "  4 Queue 10 / Command buffer 20 / wait or signal: Wait for events [compute shader \xE2\x86\x92 ray tracing shader] after 2\n"
          "  5 Queue 10 / Command buffer 20 / kernel: vkCmdTraceRaysKHR [64 \xC3\x97 64 \xC3\x97 1 rays] after 4\n"
          "  6 Queue 10 / wait or signal: Signal Semaphore 31 [value 7] after 3, 5\n"
          "  7 Queue 11 / wait or signal: Wait for Semaphore 31 [value 6, before copy] after 6\n"
          "  8 Queue 11 / host function: The CPU waits for the GPU after 7\n");

    f = {};
    Xml d("D3D12");
    auto list = [](int n) { return Xml::ref("pCommandList", n, "ID3D12GraphicsCommandList *"); };
    const std::string l = "ID3D12GraphicsCommandList::", q = "ID3D12CommandQueue::", st = "D3D12_RESOURCE_STATE_";
    d.begin();
    d.call(l + "Reset", list(20));
    d.call(l + "OMSetRenderTargets", list(20));
    d.call(l + "ClearRenderTargetView", list(20) + Xml::ref("pRenderTargetView", 60, "ID3D12Resource"));
    d.call(l + "DrawInstanced", list(20) + Xml::num("VertexCountPerInstance", 3) + Xml::num("InstanceCount", 2));
    d.call(l + "DrawInstanced", list(20) + Xml::num("VertexCountPerInstance", 6) + Xml::num("InstanceCount", 1));
    d.call(l + "OMSetRenderTargets", list(20));
    d.call(l + "DrawInstanced", list(20) + Xml::num("VertexCountPerInstance", 9) + Xml::num("InstanceCount", 1));
    d.call(l + "ResourceBarrier", list(20) + Xml::list("pBarriers", Xml::item(Xml::word("Type", "D3D12_RESOURCE_BARRIER_TYPE_TRANSITION") + Xml::in("Transition", Xml::ref("pResource", 60, "ID3D12Resource") + Xml::word("StateBefore", st + "RENDER_TARGET") + Xml::word("StateAfter", st + "NON_PIXEL_SHADER_RESOURCE")))));
    d.call(l + "Dispatch", list(20) + Xml::num("ThreadGroupCountX", 4) + Xml::num("ThreadGroupCountY", 4) + Xml::num("ThreadGroupCountZ", 1));
    d.call(l + "ResourceBarrier", list(20) + Xml::list("pBarriers", Xml::item(Xml::word("Type", "D3D12_RESOURCE_BARRIER_TYPE_UAV") + Xml::in("UAV", Xml::ref("pResource", 61, "ID3D12Resource")))));
    d.call(l + "Dispatch", list(20) + Xml::num("ThreadGroupCountX", 2) + Xml::num("ThreadGroupCountY", 2) + Xml::num("ThreadGroupCountZ", 1));
    d.call(q + "ExecuteCommandLists", Xml::ref("pQueue", 10, "ID3D12CommandQueue *") + Xml::refs("ppCommandLists", {20}, "ID3D12CommandList *"));
    d.call(q + "Signal", Xml::ref("pQueue", 10, "ID3D12CommandQueue *") + Xml::ref("pFence", 70, "ID3D12Fence *") + Xml::num("Value", 3));
    d.call(q + "Wait", Xml::ref("pQueue", 11, "ID3D12CommandQueue *") + Xml::ref("pFence", 70, "ID3D12Fence *") + Xml::num("Value", 3));
    d.call(q + "Signal", Xml::ref("pQueue", 11, "ID3D12CommandQueue *") + Xml::ref("pFence", 71, "ID3D12Fence *") + Xml::num("Value", 1));
    const GpuGraph g = d.graph(&f, "Direct3D 12");
    check("Direct3D 12's", g.api, "Direct3D 12");
    check("Direct3D 12's nodes", words(g),
          "The frame's command buffers:\n"
          "  0 Command queue 10 / Graphics command list 20 / draw: Draws [2 draws, 1 clear]\n"
          "  1 Command queue 10 / Graphics command list 20 / draw: Draw [9 vertices \xC3\x97 1]\n"
          "  2 Command queue 10 / Graphics command list 20 / wait or signal: Barrier [render target \xE2\x86\x92 non pixel shader resource] after 0, 1\n"
          "  3 Command queue 10 / Graphics command list 20 / kernel: Dispatch [4 \xC3\x97 4 \xC3\x97 1 groups] after 2\n"
          "  4 Command queue 10 / Graphics command list 20 / wait or signal: Barrier [unordered access \xE2\x86\x92 unordered access] after 3\n"
          "  5 Command queue 10 / Graphics command list 20 / kernel: Dispatch [2 \xC3\x97 2 \xC3\x97 1 groups] after 4\n"
          "  6 Command queue 10 / wait or signal: Signal Fence 70 [value 3] after 5\n"
          "  7 Command queue 11 / wait or signal: Wait for Fence 70 [value 3] after 6\n"
          "  8 Command queue 11 / wait or signal: Signal Fence 71 [value 1] after 7\n");
}

// Real captures: one of each API.
void captures(const std::string& graphics) {
    auto open = [&](const std::string& name, GpuGraph* g, std::string* why) {
        const auto c = std::make_shared<GfxCapture>();
        GfxFrame f;
        check(name + " read", gfx_read_file(graphics + "/" + name, c.get(), why) && gfx_frame(c, &f, why));
        return gfx_command_graph(f, g, why);
    };
    GpuGraph g, same;
    std::string why;
    check("a real Vulkan frame", open("frame.rdc", &g, &why) && open("frame.zip.xml", &same, &why));
    check("the same from its XML", words(g), words(same));
    check("its nodes", words(g),
          "The frame's command buffers:\n"
          "  0 Command buffer 165 / Shadows / draw: Render pass 148 [1 draw]\n"
          "  1 Command buffer 165 / Scene / draw: Render pass 149 [3 draws]\n"
          "  2 Command buffer 165 / Shade / wait or signal: Barrier [all commands \xE2\x86\x92 all commands] after 0, 1\n"
          "  3 Command buffer 165 / Shade / kernel: Shade [24 \xC3\x97 16 \xC3\x97 1 groups] after 2\n"
          "  4 Command buffer 165 / wait or signal: Barrier [all commands \xE2\x86\x92 all commands] after 3\n"
          "  5 Command buffer 165 / copy: vkCmdBlitImage [Picture \xE2\x86\x92 Image 96] after 4\n"
          "  6 Command buffer 165 / wait or signal: Barrier [all commands \xE2\x86\x92 all commands] after 5\n"
          "  7 host function: The CPU waits for the queue after 6\n"
          "  8 other node: Present [Image 96] after 7\n");
    check("a Direct3D 12 frame", open("d3d12.zip.xml", &g, &why));
    check("OpenGL's has none", !open("glframe.rdc", &g, &why));
    has("and says so", why, "no command buffers");
    check("Direct3D 11's has none", !open("d3d11.zip.xml", &g, &why));
    has("and says so", why, "Direct3D 11 has no command buffers");
}

}  // namespace

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests/gpugraphs";
    reader();
    dots();
    pages();
    queues();
    others();
    captures(argc > 2 ? argv[2] : "tests/graphics");
    if (failed) std::fprintf(stderr, "%d failed\n", failed);
    return failed ? 1 : 0;
}
