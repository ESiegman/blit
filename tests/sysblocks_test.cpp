// Systems of blocks (sysblocks.hpp): the text read, connections checked,
// each edit of the canvas made to the text and read back, the plan the same
// every time, wires clear of the blocks, and what cannot be read said at
// its line. The drawing with no font file: the same on every system.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

#include "diagram.hpp"
#include "diagramlang.hpp"
#include "diagramtab.hpp"
#include "sysblocks.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void yes(const std::string& what, bool is) { check(what, is ? "yes" : "no", "yes"); }

// A design in words: what the text says, however it is laid out.
static std::string words(const SysDesign& d, bool places = true) {
    std::string out = d.title.empty() ? "" : "\"" + d.title + "\" ";
    for (const SysBlock& b : d.blocks) {
        out += b.name + (b.label.empty() ? "" : "'" + b.label + "'") + (places ? "@" + std::to_string(b.x) + "," + std::to_string(b.y) : "") + "(";
        for (const SysPort& p : b.ports) out += (&p == &b.ports[0] ? "" : " ") + std::string(p.dir == SysDir::kIn ? "<" : p.dir == SysDir::kOut ? ">" : "=") + p.name + ":" + p.is.name + (p.is.width ? std::to_string(p.is.width) : "");
        out += ") ";
    }
    for (const SysWire& w : d.wires) out += d.name(w.from) + "-" + d.name(w.to) + (w.label.empty() ? "" : "'" + w.label + "'") + (w.wrong.empty() ? "" : "!") + " ";
    for (const SysMistake& m : d.mistakes) out += "[" + std::to_string(m.line) + ": " + m.text + "] ";
    if (out.ends_with(' ')) out.pop_back();
    return out;
}

static std::string made(const std::string& text, const SysEdit& e) {
    if (!e.why.empty()) return "NO " + e.why;
    u64 last = 0;
    for (const TextChange& c : e.changes) {
        if (c.at < last || c.to < c.at || c.to > text.size()) return "changes out of order";
        last = c.to;
    }
    return apply_changes(text, e.changes);
}

static std::string plan_text(const SysPlan& p) {
    std::string out;
    for (const SysBox& b : p.boxes) out += std::to_string(b.x) + "," + std::to_string(b.y) + "+" + std::to_string(b.w) + "x" + std::to_string(b.h) + " ";
    for (const auto& r : p.routes) {
        for (const auto& [x, y] : r) out += std::to_string(x) + "," + std::to_string(y) + ">";
        out += " ";
    }
    return out;
}

// Whether every wire keeps out of every block.
static std::string through(const SysDesign& d) {
    const SysPlan p = sys_plan(d, true);
    for (size_t k = 0; k < p.routes.size(); ++k)
        for (size_t i = 1; i < p.routes[k].size(); ++i) {
            const auto &a = p.routes[k][i - 1], &b = p.routes[k][i];
            if (a.first != b.first && a.second != b.second) return "wire " + std::to_string(k) + " is not along the grid";
            for (size_t n = 0; n < p.boxes.size(); ++n) {
                const SysBox& r = p.boxes[n];
                if (std::max(a.first, b.first) > r.x && std::min(a.first, b.first) < r.x + r.w && std::max(a.second, b.second) > r.y && std::min(a.second, b.second) < r.y + r.h)
                    return "wire " + std::to_string(k) + " goes through " + d.blocks[n].name;
            }
        }
    return "clear";
}

static DiagramFont font;  // (not opened)
static DiagramStyle style() {
    DiagramStyle st;
    st.font = &font;
    st.size = 13;
    st.room = 1e6f;
    for (size_t k = 0; k < kMdInkCount; ++k) st.palette.ink[k][0] = static_cast<float>(k % 7) / 7, st.palette.ink[k][1] = 0.6f, st.palette.ink[k][2] = 0.8f;
    return st;
}

static std::string drawn(const std::string& text, bool canvas, DiagramGeometry* geo = nullptr) {
    DiagramStyle st = style();
    st.canvas = canvas;
    Drawing dr;
    DiagramGeometry g;
    std::string err, out;
    if (diagram_make(sys_source(text), st, &dr, &err, &g) != kDiagramDrawn) return "not drawn: " + err;
    for (const DiagramItem& it : dr.items) {
        out += it.text;
        char b[64];
        std::snprintf(b, sizeof b, "%zu %.1f %.1f|", it.path.pts.size(), static_cast<double>(it.path.pts.empty() ? it.x : it.path.pts[0]), static_cast<double>(it.path.pts.empty() ? it.y : it.path.pts[1]));
        out += b;
    }
    if (geo) *geo = g;
    return out + g.dump();
}

int main() {
    std::ifstream in(std::string(BLIT_SYSTEMS) + "/camera.blocks", std::ios::binary);
    const std::string camera{std::istreambuf_iterator<char>(in), {}};
    const SysDesign d = sys_read(camera);
    check("the camera read", words(d),
          "\"Camera pipeline\" cpu'Processor'@0,0(>regs:axil32 =i2c:i2c) sensor'Image sensor'@0,20(=ctrl:i2c >video:mipi4) rx'MIPI receiver'@26,18(<lanes:mipi4 <cfg:axil32 >video:axis24) "
          "isp'Image pipeline'@56,18(<raw:axis24 <cfg:axil32 >frame:axis32) dma'Frame writer'@86,18(<s_axis:axis64 >mem:axi128) "
          "cpu.regs-rx.cfg'registers' cpu.regs-isp.cfg cpu.i2c-sensor.ctrl sensor.video-rx.lanes rx.video-isp.raw'frames' isp.frame-dma.s_axis!");
    check("why the last is marked", d.wires.back().wrong + " / " + d.wires.back().mark, "widths differ, 32 and 64 bits / 32 \xE2\x89\xA0 64 bits");
    check("its wires clear of its blocks", through(d), "clear");

    // The same text is the same drawing.
    check("drawn the same twice", drawn(camera, true), drawn(camera, true));
    check("the same with other line ends and comments", plan_text(sys_plan(sys_read([&] {
              std::string t = "# more\r\n";
              for (const char c : camera) t += c == '\n' ? "\r\n" : std::string(1, c);
              return t;
          }()), true)), plan_text(sys_plan(d, true)));

    // What does and does not go together.
    const std::string ports = "type byte = data[8]\ntype loop = loop2\ntype loop2 = loop\nblock a\n  out o data[8]\n  out p data[16]\n  out c clock\n  in i data\n  io x bus\n  out n\nblock b\n  in i byte\n  in j data\n  in k byte[4]\n  io y bus[2]\n  out q byte\n  in m\n";
    const struct {
        const char *what, *wire, *want;
    } pairs[] = {
        {"a named type is what it names", "a.o -> b.i", ""},
        {"widths", "a.p -> b.i", "widths differ, 16 and 8 bits"},
        {"a width not said is not checked", "a.p -> b.j", ""},
        {"a name's width said anew", "a.o -> b.k", "widths differ, 8 and 4 bits"},
        {"types", "a.c -> b.i", "types differ, clock and data[8]"},
        {"no type is not checked", "a.c -> b.m", ""},
        {"no type, the other way", "a.n -> b.i", ""},
        {"two outputs", "a.o -> b.q", "both ends are outputs"},
        {"two inputs", "a.i -> b.i", "both ends are inputs"},
        {"backwards", "b.i -> a.o", "it runs backwards, from in to out"},
        {"io to io", "a.x -> b.y", ""},
        {"to itself", "a.x -> a.x", "a port wired to itself"},
        {"more than one thing", "a.c -> b.q", "both ends are outputs; types differ, clock and data[8]"},
    };
    for (const auto& p : pairs) {
        const SysDesign one = sys_read(ports + "wire " + p.wire + "\n");
        check(p.what, one.wires.size() == 1 ? one.wires[0].wrong : "no wire", p.want);
    }
    const SysDesign twice = sys_read(ports + "wire a.o -> b.i\nwire b.q -> b.i\nwire a.o -> b.i\nwire a.o->b.j\n");
    check("an input driven twice, a wire said twice", twice.wires[0].wrong + "|" + twice.wires[1].wrong + "|" + twice.wires[2].wrong + "|" + twice.wires[3].wrong, "|a.o drives b.i too|wired already|");

    // What does not read, at its line, the rest read.
    const std::string bad =
        "blok a\nblock\nblock a at 1\n  in\n  in x y z\n  in x data[0]\n  in x data\n  in z t\n  out w \"q\nblock a\n  in k\ntype t = t\ntype u\nin q\nwire a.x -> c.y\nwire a -> a.x\nwire a.n -> a.x\nwire a.x a.z\nsystem\n";
    check("mistakes, each at its line", words(sys_read(bad), false),
          "a(<x: <z:) [1: not a statement: blok (system, type, block, in, out, io, wire)] [2: a block has a name: block NAME \"label\" at X Y] [3: a block is block NAME \"label\" at X Y: at is not read] "
          "[4: a port has a name: in NAME TYPE] [5: a port is in NAME TYPE, its type one word] [6: a width is a number of bits: data[0]] [7: a has a port x already] [8: the type t is only itself] [9: a quote is not closed] "
          "[10: there is a block a already] [13: a type is type NAME = TYPE] [14: a port comes under its block] [15: no block c] [16: which port of a? (a.PORT)] [17: no port a.n] [18: a wire is wire BLOCK.PORT -> BLOCK.PORT \"label\"] "
          "[19: a title is one text: system \"TITLE\"]");

    // A system drawn from nothing, an edit at a time: each the text's, and read back.
    std::string t;
    auto edit = [&](const SysEdit& e) {
        t = made(t, e);
        return e.chosen;
    };
    check("a first block", edit(sys_add_block(t, "cam \"Image sensor\"", 0, 0)), "cam");
    check("its port", edit(sys_add_port(t, "cam", "out video axis[24]")), "cam.video");
    check("another block, from its label", edit(sys_add_block(t, "Image pipeline 2", 24, 0)), "Image_pipeline_2");
    check("an input: no direction said", edit(sys_add_port(t, "Image_pipeline_2", "raw axis[24]")), "Image_pipeline_2.raw");
    check("a port after it", edit(sys_add_port(t, "Image_pipeline_2", "io ctl")), "Image_pipeline_2.ctl");
    check("wired, whichever end is first", edit(sys_add_wire(t, sys_read(t).end("Image_pipeline_2.raw"), sys_read(t).end("cam.video"))), "~0");
    check("a title", edit(sys_retype(t, {}, "The \"first\" one")), "");
    check("a wire's label", edit(sys_retype(t, sys_pick(sys_read(t), "~0"), "frames")), "~0");
    check("the text it makes", t,
          "system \"The \\\"first\\\" one\"\n\nblock cam \"Image sensor\" at 0 0\n  out video axis[24]\n\nblock Image_pipeline_2 \"Image pipeline 2\" at 24 0\n  in raw axis[24]\n  io ctl\n\nwire cam.video -> Image_pipeline_2.raw \"frames\"\n");
    check("renamed, its wire with it", edit(sys_retype(t, sys_pick(sys_read(t), "Image_pipeline_2"), "isp \"Pipeline\"")), "isp");
    check("a port renamed, its type changed", edit(sys_retype(t, sys_pick(sys_read(t), "cam.video"), "out frames axis[32]")), "cam.frames");
    check("moved", edit(sys_move(t, 1, 3, -2)), "isp");
    check("read back", words(sys_read(t)), "\"The \"first\" one\" cam'Image sensor'@0,0(>frames:axis32) isp'Pipeline'@27,-2(<raw:axis24 =ctl:) cam.frames-isp.raw'frames'!");
    check("a block takes its wires", words(sys_read(made(t, sys_remove(t, sys_pick(sys_read(t), "cam"))))), "\"The \"first\" one\" isp'Pipeline'@27,-2(<raw:axis24 =ctl:)");
    check("and leaves tidy text", made(t, sys_remove(t, sys_pick(sys_read(t), "cam"))), "system \"The \\\"first\\\" one\"\n\nblock isp \"Pipeline\" at 27 -2\n  in raw axis[24]\n  io ctl\n\n");
    check("a port takes its wire", words(sys_read(made(t, sys_remove(t, sys_pick(sys_read(t), "isp.raw")))), false), "\"The \"first\" one\" cam'Image sensor'(>frames:axis32) isp'Pipeline'(=ctl:)");
    check("a wire alone", words(sys_read(made(t, sys_remove(t, sys_pick(sys_read(t), "~0")))), false), "\"The \"first\" one\" cam'Image sensor'(>frames:axis32) isp'Pipeline'(<raw:axis24 =ctl:)");
    check("a label taken off", words(sys_read(made(t, sys_retype(t, sys_pick(sys_read(t), "~0"), ""))), false).find("'frames'") == std::string::npos ? "off" : "on", "off");
    check("as typed", sys_typed(sys_read(t), sys_pick(sys_read(t), "cam")) + " / " + sys_typed(sys_read(t), sys_pick(sys_read(t), "cam.frames")) + " / " + sys_typed(sys_read(t), sys_pick(sys_read(t), "~0")) + " / " + sys_typed(sys_read(t), {}),
          "cam \"Image sensor\" / out frames axis[32] / frames / The \"first\" one");

    // What is refused, and why.
    check("a name taken", made(t, sys_add_block(t, "cam", 0, 0)), "NO There is a block cam already");
    check("a port taken", made(t, sys_add_port(t, "cam", "in frames")), "NO cam has a port frames already");
    check("a rename onto another", made(t, sys_retype(t, sys_pick(sys_read(t), "cam"), "isp")), "NO There is a block isp already");
    check("a port of three words", made(t, sys_add_port(t, "cam", "a b c")), "NO A port is in, out or io, a name and a type: out video axis[24]");
    check("no width", made(t, sys_add_port(t, "cam", "in a b[]")), "NO Not a type, a width is a number of bits: b[]");
    check("wired already", made(t, sys_add_wire(t, sys_read(t).end("isp.raw"), sys_read(t).end("cam.frames"))), "NO cam.frames and isp.raw are wired already");

    // Comments, order and spacing stay; a block on top of another is put below it.
    const std::string kept = "# top\nblock a   \"A\"  at  0 0   # here\n    in  x  t  # a port\n\n\n# between\nwire b.y -> a.x   # early\nblock b at 30 0\n\tout y t";
    check("only what an edit is of changes", made(kept, sys_move(kept, 0, 1, 1)), "# top\nblock a   \"A\"  at 1 1   # here\n    in  x  t  # a port\n\n\n# between\nwire b.y -> a.x   # early\nblock b at 30 0\n\tout y t");
    check("a port at the text's end", made(kept, sys_add_port(kept, "b", "out z")), kept + "\n\tout z");
    check("the last block taken out", made(kept, sys_remove(kept, sys_pick(sys_read(kept), "b"))), "# top\nblock a   \"A\"  at  0 0   # here\n    in  x  t  # a port\n\n\n# between");
    const SysDesign on = sys_read(made(kept, sys_add_block(kept, "c", 0, 0)));
    yes("a new block clear of the others", on.blocks.size() == 3 && on.blocks[2].y >= sys_plan(on, false).boxes[0].h);

    // Blocks with no place: laid out along their wires, clear of each other,
    // the same each time, and held there by the first edit.
    const std::string loose = "block a\n  out o\nblock b\n  in i\n  out o\nblock c\n  in i\nblock d\n  in i\nwire a.o -> b.i\nwire b.o -> c.i\nwire b.o -> d.i\n";
    const SysDesign l = sys_read(loose);
    yes("left to right along the wires", l.blocks[0].x < l.blocks[1].x && l.blocks[1].x < l.blocks[2].x && l.blocks[2].x == l.blocks[3].x && l.blocks[2].y != l.blocks[3].y);
    check("clear", through(l), "clear");
    const std::string pinned = made(loose, sys_add_port(loose, "d", "in j"));
    check("an edit holds them where they are", plan_text(sys_plan(sys_read(made(loose, sys_move(loose, 0, 0, 0))), false)), plan_text(sys_plan(l, false)));
    yes("each has a place then", std::ranges::all_of(sys_read(pinned).blocks, &SysBlock::placed));
    check("laid out anew", plan_text(sys_plan(sys_read(made(pinned, sys_arrange(pinned))), false)).substr(0, 4), plan_text(sys_plan(l, false)).substr(0, 4));
    yes("a net's branch is marked", !sys_plan(l, true).joins.empty());

    // What a wire could go to: what goes together first.
    const SysDesign c = sys_read(ports + "wire a.o -> b.i\n");
    std::string to;
    for (const SysChoice& w : sys_choices(c, c.end("a.o"))) to += c.name(w.from) + "-" + c.name(w.to) + (w.wrong.empty() ? " " : "! ");
    check("choices", to, "a.o-b.j a.o-a.i a.o-b.m a.o-a.x! a.o-b.k! a.o-b.y! ");

    // Choosing.
    const SysPlan p = sys_plan(d, false);
    const SysBox& rx = p.boxes[2];
    check("the block at a point", d.name(sys_at(p, static_cast<float>(rx.x) + 5, static_cast<float>(rx.y) + 1)), "rx");
    check("a port at one", d.name(sys_at(p, static_cast<float>(rx.x), static_cast<float>(p.pins[2][1].y))), "rx.cfg");
    check("nothing", d.name(sys_at(p, static_cast<float>(rx.x) - 4, static_cast<float>(rx.y))), "");
    check("toward", std::to_string(sys_toward(p, 2, 1, 0)) + std::to_string(sys_toward(p, 2, -1, 0)) + std::to_string(sys_toward(p, 4, 1, 0)) + std::to_string(sys_toward(p, 1, 0, -1)), "31-10");

    // In a tab: its nodes, their places, the one chosen, and the words of what is wrong.
    const DiagramPage page = sys_page("camera.blocks", camera, "/p/camera.blocks");
    std::vector<DiagramPlaced> placed;
    Drawing dr;
    std::string err;
    DiagramStyle st = style();
    st.canvas = true;
    yes("a page drawn", diagram_tab_draw(page, 0, 0, st, &dr, &placed, &err));
    check("every block, port and wire placed", std::to_string(placed.size()), std::to_string(5 + 12 + 6));
    check("said", page.said, "5 blocks \xC2\xB7 6 wires \xC2\xB7 1 does not match");
    yes("the mark drawn", std::ranges::any_of(dr.items, [](const DiagramItem& i) { return i.text == "32 \xE2\x89\xA0 64 bits"; }));
    const DiagramPlaced* port = nullptr;
    for (const DiagramPlaced& q : placed)
        if (page.nodes[static_cast<size_t>(q.node)].id == "rx.cfg") port = &q;
    yes("a port chosen before its block", port && page.nodes[static_cast<size_t>(diagram_tab_at(placed, port->x + 3, port->y + 3))].id == "rx.cfg");
    check("a fence of it", std::string(diagram_fence("blocks")->name) + (diagram_file("x/y.blocks") ? " file" : ""), "blocks file");
    yes("nothing in it yet", drawn("", true).find("No blocks yet: a adds one") != std::string::npos);

    // Held while something is dragged: the cells shown are those given.
    DiagramGeometry g;
    SysHeld held;
    held.on = true, held.x0 = -8, held.y0 = -8, held.x1 = 40, held.y1 = 24, held.pull = "rx.video", held.px = 12.5f, held.py = -3;
    yes("held drawn", diagram_make(sys_source(camera, held), st, &dr, &err, &g) == kDiagramDrawn);
    check("held cells", std::to_string(g.grid[0]) + " " + std::to_string(g.grid[1]) + " " + std::to_string(g.grid[2]) + " " + std::to_string(g.grid[3]), "-8 -8 40 24");

    // Random edits: the text always reads back as the edit meant, with no
    // mistakes in it, and wires stay clear while blocks are apart.
    std::mt19937 rng(7);
    auto pick = [&](size_t n) { return static_cast<int>(rng() % std::max<size_t>(n, 1)); };
    const int rounds = std::getenv("BLIT_ROUNDS") ? std::atoi(std::getenv("BLIT_ROUNDS")) : 60;
    for (int round = 0; round < rounds; ++round) {
        std::string s = round % 2 ? camera : loose;
        for (int step = 0; step < 25; ++step) {
            const SysDesign was = sys_read(s);
            const int b = pick(was.blocks.size());
            const std::string n = "n" + std::to_string(step);
            SysEdit e;
            const int what = pick(8);
            const std::vector<SysPort>* own = was.blocks.empty() ? nullptr : &was.blocks[static_cast<size_t>(b)].ports;
            const SysEnd end{b, own ? pick(own->size()) : 0};
            if (what == 0 || !own) e = sys_add_block(s, n + " \"L " + n + "\"", pick(60) - 10, pick(60) - 10);
            else if (what == 1) e = sys_add_port(s, was.blocks[static_cast<size_t>(b)].name, (pick(2) ? "in " : "out ") + n + " t[" + std::to_string(1 + pick(3)) + "]");
            else if (what == 2) e = sys_move(s, b, pick(20) - 10, pick(20) - 10);
            else if (what == 3) e = sys_retype(s, sys_pick(was, was.blocks[static_cast<size_t>(b)].name), n);
            else if (what == 4 && !own->empty()) e = sys_retype(s, sys_pick(was, was.name(end)), "io " + n + "p");
            else if (what == 5 && pick(3) == 0) e = sys_remove(s, sys_pick(was, was.blocks[static_cast<size_t>(b)].name));
            else if (what == 6) e = sys_arrange(s);
            else if (!own->empty()) {
                const std::vector<SysChoice> all = sys_choices(was, end);
                if (!all.empty()) e = sys_add_wire(s, all[0].from, all[0].to);
            }
            const std::string next = made(s, e);
            const SysDesign now = sys_read(next);
            if (next.starts_with("NO ") || !now.mistakes.empty() || (!e.chosen.empty() && sys_pick(now, e.chosen).kind == SysPick::kNone)) {
                check("random edit " + std::to_string(round) + "." + std::to_string(step) + " of kind " + std::to_string(what), words(now), "read back\n" + s);
                break;
            }
            if (what == 6 && through(now) != "clear") check("laid out clear", through(now), "clear\n" + next);
            s = next;
        }
        // And broken text: said, never worse.
        std::string broken = s;
        for (int k = 0; k < 12 && !broken.empty(); ++k) {
            const auto at = static_cast<size_t>(pick(broken.size()));
            if (pick(2)) broken.erase(at, static_cast<size_t>(1 + pick(6)));
            else broken.insert(at, 1, "\"#[].->\n =~%x9-"[pick(16)]);
        }
        (void)drawn(broken, round % 2 == 0);
        const SysDesign b = sys_read(broken);
        for (size_t k = 0; k < b.blocks.size(); ++k) (void)made(broken, sys_move(broken, static_cast<int>(k), 1, 1));
        if (!b.blocks.empty()) yes("broken text laid out", !made(broken, sys_arrange(broken)).starts_with("changes"));
    }

    if (!failed) std::printf("ok\n");
    return failed != 0;
}
