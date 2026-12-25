#pragma once
// The work a program gives a GPU as a graph, whatever API it was built with:
// operations (kernels, copies, fills, draws, waits), which of them each must
// come after, the graphs in graphs, and the boxes they are kept in (a queue,
// a command buffer). Readers make one (gpugraphdot.cpp from what CUDA, HIP
// and SYCL print of theirs, gfxcommands.cpp from a captured frame's command
// buffers); gpu_graph_page draws every one alike: an operation's kind is its
// box's shape, the longest chain (what the time is at least) is the thick
// arrows, and an arrow that others already say is dotted.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"
#include "graphfold.hpp"

namespace blit {

enum class GpuOp : u8 {
    kKernel,  // a kernel, a dispatch
    kCopy,
    kFill,    // memory set, an image cleared
    kDraw,    // draws, a pass of them
    kHost,    // a function on the CPU
    kWait,    // an event or a semaphore signalled or waited for, a barrier
    kMemory,  // allocated, freed, prefetched
    kGraph,   // a graph in this one
    kEmpty,   // nothing: a place where others meet
    kOther,
};
constexpr size_t kGpuOps = 10;
// "kernel", "kernels".
std::string gpu_op_word(GpuOp op, size_t n);

struct GpuGraphNode {
    GpuOp op = GpuOp::kOther;
    std::string name;  // "conv3x3", "Copy, host to GPU"
    std::string what;  // its size, the box's second line
    // All else the graph says of it, by name.
    std::vector<std::pair<std::string, std::string>> fields{};
    u32 part = 0;   // the graph it is in
    int frame = -1;
    int into = -1;  // the part it stands for (kGraph)
    u64 bytes = 0;  // copied or set (0: not known)
    u32 line = 0;   // where a file says it (1 the first; 0: nowhere)
    i64 event = -1; // or the capture's event it is
};

struct GpuGraphEdge {
    u32 from = 0, to = 0;  // (both in one part)
    std::string label;
};

struct GpuGraphPart {
    std::string name;
    int up = -1;  // the part it is in
};

struct GpuGraph {
    std::string api;    // "CUDA", "Vulkan"
    std::string kind;   // "graph", "command buffers": what it is, in words
    std::string note;   // (what could not be read or told, in words)
    std::vector<GpuGraphPart> parts;
    std::vector<FoldFrame> frames;
    std::vector<GpuGraphNode> nodes;
    std::vector<GpuGraphEdge> edges;
};

// What a part comes to.
struct GpuGraphShape {
    std::vector<u32> order;    // its nodes, each after those it comes after
    std::vector<u32> longest;  // the longest chain, in order
    size_t widest = 0;         // the most nodes that are equally far from the start
    std::vector<bool> implied;  // for each edge of the graph: others already say it
    bool cyclic = false;       // (what no GPU runs: its file is damaged)
};
GpuGraphShape gpu_graph_shape(const GpuGraph& g, u32 part);

// `file`: where the nodes' lines are; `tab`: the tab with the capture their
// events are of; `name`: what it is called ("frame.rdc").
DiagramPage gpu_graph_page(const GpuGraph& g, const std::string& file, u64 tab, const std::string& name);

// The graph a DOT text is, printed by cudaGraphDebugDotPrint,
// hipGraphDebugDotPrint or SYCL's command_graph::print_graph. False: some
// other DOT (`why` empty), or one of these that cannot be read.
bool gpu_graph_dot(std::string_view dot, GpuGraph* out, std::string* why);

// "1.5 MB", "96 bytes".
std::string graph_bytes(u64 n);
// A kernel's name as its box has it: demangled, no return type or parameters.
std::string gpu_kernel_name(std::string_view name);

}  // namespace blit
