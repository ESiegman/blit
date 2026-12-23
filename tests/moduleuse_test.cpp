// What each module uses (moduleuse.hpp), read from what yosys 0.66 wrote for
// tests/moduleuse/top.v: its netlists for an iCE40, flattened and not, and
// for a 7-series flattened (library cells taken out of the files), its stat
// as text and as JSON; an older stat's text; and Vivado's report by
// hierarchy (written by hand in its documented layout). Then one set
// against another, what grew, the treemap, and kept as JSON and read back.
//   blit_moduleuse_test tests/moduleuse
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>

#include "moduleuse.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// "top LUT 9/403 ...": each instance with its own use and all in it, of the kinds given.
static std::string tree(const ModuleUse& m) {
    std::string out;
    std::function<void(u32)> show = [&](u32 n) {
        const ModuleNode& x = m.nodes[n];
        out += (out.empty() ? "" : "; ") + m.path(n) + (x.type != x.name ? ":" + x.type : "") + (x.count > 1 ? " x" + std::to_string(x.count) : "");
        for (const size_t k : {0, 1, 2, 4})
            if (x.all[k] > 0) out += " " + std::string(use_kind_name(static_cast<UseKind>(k))) + " " + use_words(x.own[k]) + "/" + use_words(x.all[k]);
        for (const u32 k : x.kids) show(k);
    };
    if (!m.empty()) show(0);
    return out;
}

static ModuleUse read(const std::string& text) {
    ModuleUse m;
    std::string why;
    if (!module_use_read(text, &m, &why)) check("read", why, "");
    return m;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/moduleuse";
    const std::string by_type = "top LUT 9/403 FF 9/68 BRAM 0/1; buffer LUT 20/20 FF 27/27 BRAM 1/1; fir LUT 16/374 FF 0/32; fir/mac x2 LUT 358/358 FF 32/32";
    check("yosys's netlist, each module kept", tree(read(slurp(dir + "/hier.json"))),
          "top LUT 9/403 FF 9/68 BRAM 0/1; u_buf:buffer LUT 20/20 FF 27/27 BRAM 1/1; u_fir:fir LUT 16/374 FF 0/32; u_fir/u_mac0:mac LUT 179/179 FF 16/16; u_fir/u_mac1:mac LUT 179/179 FF 16/16");
    const ModuleUse flat = read(slurp(dir + "/flat.json"));
    check("a flattened one: its cells by the instances that were", tree(flat),
          "top LUT 21/151 FF 10/54 BRAM 0/1; u_buf:buffer LUT 15/15 FF 26/26 BRAM 1/1; u_fir:fir LUT 0/115 FF 0/18; u_fir/u_mac0:mac LUT 43/43 FF 9/9; u_fir/u_mac1:mac LUT 72/72 FF 9/9");
    check("an instance's module in the source", flat.nodes[1].file + ":" + std::to_string(flat.nodes[1].line), "top.v:10");
    check("another family's, its cells named by yosys: told by their signals and lines", tree(read(slurp(dir + "/xilinx.json"))),
          "top LUT 0/9 FF 9/9 BRAM 0/0.5 DSP 0/2; u_buf:buffer BRAM 0.5/0.5; u_fir:fir LUT 9/9 DSP 0/2; u_fir/u_mac0:mac DSP 1/1; u_fir/u_mac1:mac DSP 1/1");
    check("yosys's stat: by module", tree(read(slurp(dir + "/hier.stat"))), by_type);
    check("its JSON", tree(read(slurp(dir + "/hier.stat.json"))), by_type);
    check("an older yosys's stat",
          tree(read("3. Printing statistics.\n\n=== $paramod\\mac\\W=s32'00000000000000000000000000001000 ===\n\n   Number of wires:   9\n   Number of cells:    195\n     SB_DFF        16\n     SB_LUT4      179\n\n"
                    "=== top ===\n\n   Number of cells:   11\n     $paramod\\mac\\W=s32'00000000000000000000000000001000      2\n     SB_LUT4     9\n\n=== design hierarchy ===\n\n   top   1\n     mac   2\n\n   Number of cells:  401\n     SB_LUT4  367\n")),
          "top LUT 9/367 FF 0/32; mac #(W=8) x2 LUT 358/358 FF 32/32");
    const ModuleUse vivado = read(slurp(dir + "/vivado.rpt"));
    check("Vivado's report by hierarchy", tree(vivado),
          "top LUT 9/403 FF 9/68 BRAM 0/2.5 DSP 0/3; u_buf:buffer LUT 20/20 FF 27/27 BRAM 2.5/2.5; u_fir:fir LUT 16/375 FF 0/32 DSP 1/3; u_fir/u_mac0:mac LUT 180/180 FF 16/16 DSP 1/1; u_fir/u_mac1:mac_0 LUT 180/180 FF 16/16 DSP 1/1");
    check("its stage", vivado.tool + " " + vivado.stage + " " + std::to_string(vivado.rank), "Vivado Routed 6");
    {
        ModuleUse m;
        std::string why;
        check("anything else is not one", module_use_is("| Site Type | Used |") || module_use_is("{\"fmax\": {}}") || module_use_read("hello", &m, &why) ? "read" : why, "not a netlist or a report with each module's utilization");
        check("a netlist cut short", module_use_read(slurp(dir + "/flat.json").substr(0, 90'000), &m, &why) ? "read" : why.substr(0, 14), "not whole JSON");
    }

    // One against another: a module that grew, one new, one gone.
    ModuleUse now = vivado;
    now.nodes[3].own[0] += 60, now.nodes[4].name = "u_mac9";
    module_use_total(&now);
    const std::vector<ModuleGrowth> g = modules_grown(now, vivado, UseKind::kLut);
    check("what grew", modules_grown_words(g, 4), "u_fir/u_mac9 (mac_0) +180 new, u_fir/u_mac0 (mac) +60");
    std::string gone;
    for (const ModuleGrowth& x : g)
        if (!x.now) gone += x.path + " " + use_change(x.now - x.before);
    check("what went", gone.empty() ? "none" : gone, "u_fir/u_mac1 \xE2\x88\x92" "180");
    check("no more than asked for", modules_grown_words(g, 1), "u_fir/u_mac9 (mac_0) +180 new, 1 more");
    check("several of a module grown alike: said once",
          modules_grown_words({{"u_fir/u_mac0", "mac", 90, 150, false}, {"u_fir/u_mac1", "mac", 90, 150, false}, {"u_fir/u_mac2", "mac", 90, 150, false}, {"u_buf", "buffer", 20, 32, false}}, 4),
          "u_fir/u_mac0 and 2 more (mac) +60 each, u_buf (buffer) +12");
    module_use_compare(&now, vivado);
    module_use_sort(&now, UseKind::kLut);
    check("what changed most first", now.nodes[now.nodes[0].kids[0]].name + " " + now.nodes[now.nodes[2].kids[0]].name, "u_fir u_mac9");

    // The tab's text: what is open, each number's change, the chosen kind's share.
    UseView view;
    view.open = {0, 2};
    view.from = "hierarchy.rpt";
    const UseText plain = module_use_text(vivado, view);
    check("the modules' tree", plain.text,
          "top  LUT 403  FF 68  BRAM 2.5  DSP 3\n"
          "from hierarchy.rpt (Vivado, Routed)\n"
          "\n"
          "module               LUT         FF  BRAM  DSP\n"
          "\xE2\x96\xBE top                403 100.0%  68   2.5    3\n"
          "    (itself)           9   2.2%   9     \xC2\xB7    \xC2\xB7\n"
          "    u_buf  buffer     20   5.0%  27   2.5    \xC2\xB7\n"
          "  \xE2\x96\xBE u_fir  fir       375  93.1%  32     \xC2\xB7    3\n"
          "      (itself)        16   4.0%   \xC2\xB7     \xC2\xB7    1\n"
          "      u_mac0  mac    180  44.7%  16     \xC2\xB7    1\n"
          "      u_mac1  mac_0  180  44.7%  16     \xC2\xB7    1\n");
    check("a line for each and its module", std::to_string(plain.node.size()) + " " + std::to_string(std::ranges::count(plain.text, '\n')), "11 11");
    view.against = "the last build";
    check("set against another", module_use_text(now, view).text,
          "top  LUT 465 +62  FF 68  BRAM 2.5  DSP 3\n"
          "from hierarchy.rpt (Vivado, Routed) \xC2\xB7 set against the last build\n"
          "LUT grew in: u_fir/u_mac9 (mac_0) +180 new, u_fir/u_mac0 (mac) +60\n"
          "\n"
          "module               LUT              FF      BRAM  DSP   \n"
          "\xE2\x96\xBE top                465 +62  100.0%  68       2.5    3\n"
          "    (itself)           9        1.9%   9         \xC2\xB7    \xC2\xB7\n"
          "  \xE2\x96\xBE u_fir  fir       436 +61   93.8%  32         \xC2\xB7    3\n"
          "      (itself)        16        3.4%   \xC2\xB7         \xC2\xB7    1\n"
          "      u_mac9  mac_0  180 +180  38.7%  16 +16     \xC2\xB7    1 +1  new\n"
          "      u_mac1  mac_0    0 \xE2\x88\x92" "180          0 \xE2\x88\x92" "16     \xC2\xB7    0 \xE2\x88\x92" "1  gone\n"
          "      u_mac0  mac    240 +60   51.6%  16         \xC2\xB7    1\n"
          "    u_buf  buffer     20        4.3%  27       2.5    \xC2\xB7\n");
    view.filter = "MAC9";
    check("filtered", module_use_text(now, view).text,
          "top  LUT 465 +62  FF 68  BRAM 2.5  DSP 3\n"
          "from hierarchy.rpt (Vivado, Routed) \xC2\xB7 set against the last build \xC2\xB7 \"MAC9\"\n"
          "LUT grew in: u_fir/u_mac9 (mac_0) +180 new, u_fir/u_mac0 (mac) +60\n"
          "\n"
          "module               LUT              FF      BRAM  DSP   \n"
          "\xE2\x96\xBE top                465 +62  100.0%  68       2.5    3\n"
          "  \xE2\x96\xBE u_fir  fir       436 +61   93.8%  32         \xC2\xB7    3\n"
          "      u_mac9  mac_0  180 +180  38.7%  16 +16     \xC2\xB7    1 +1  new\n");

    // The treemap: each box's area its share, those within a box inside it.
    const std::vector<ModuleBox> boxes = module_treemap(vivado, 0, UseKind::kLut, 1000, 600, 3);
    std::string names;
    double area = 0;
    for (const ModuleBox& b : boxes) {
        names += (names.empty() ? "" : " ") + std::to_string(b.level) + vivado.nodes[b.node].name + (b.own ? "(own)" : "");
        if (b.level == 1) area += static_cast<double>(b.w) * b.h;
    }
    check("the treemap's boxes", names, "1u_fir 2u_mac0 2u_mac1 2u_fir(own) 1u_buf 1top(own)");
    check("they fill it", std::to_string(std::lround(area / 1000)), "600");
    check("a kind with none has no boxes", std::to_string(module_treemap(vivado, 0, UseKind::kUram, 1000, 600, 2).size()), "0");

    ModuleUse back;
    check("kept and read back", module_use_parse(module_use_json(flat), &back) ? tree(back) + " " + back.nodes[1].file : "not read", tree(flat) + " top.v");
    check("not one kept", module_use_parse("{\"nodes\":[[1]]}", &back) ? "read" : "no", "no");
    {
        ModuleUse many;
        many.add(0, "top", "top");
        for (int i = 0; i < 9000; ++i) many.nodes[many.add(i % 3 ? 1 + static_cast<u32>(i / 3 * 3) : 0, "u" + std::to_string(i), "m")].own[0] = 1 + i % 7;
        module_use_total(&many);
        check("too many modules to keep: the total stays", module_use_parse(module_use_json(many), &back) ? std::to_string(back.nodes.size() <= 4100) + " " + use_words(back.nodes[0].all[0]) : "not read", "1 " + use_words(many.nodes[0].all[0]));
        double own = 0;
        for (const ModuleNode& n : back.nodes) own += n.own[0];
        check("and is still what they add up to", use_words(own), use_words(many.nodes[0].all[0]));
    }
    check("counts in words", use_words(1204567) + " " + use_words(0.5) + " " + use_words(999) + " " + use_change(-1500), "1,204,567 0.5 999 \xE2\x88\x92" "1,500");
    if (!failed) std::printf("moduleuse: ok\n");
    return failed ? 1 : 0;
}
