// Names in a design looked up in its sources' index (hdlindex.hpp): a
// signal called state_reg and Vivado's state_reg for state; and VHDL's
// declarations gone past to what comes after them.
#include "hdlindex.hpp"

#include <cstdio>
#include <string>

using namespace blit;

static int failed = 0;
static void same(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAILED: %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

static std::string place(const HdlIndex& ix, const char* path) {
    HdlPlace at;
    std::string what;
    return hdl_path_place(ix, path, &at, &what) ? std::to_string(at.line) + " " + what : "none";
}
static std::string signal(const HdlIndex& ix, const char* path) {
    std::string s;
    const HdlModule* m = hdl_path_signal(ix, path, &s);
    return m ? m->name + "." + s : "none";
}

int main() {
    const HdlIndex v = hdl_index({{"/p/top.sv", "module top;\n"
                                                "  logic [3:0] state_reg;\n"
                                                "  logic count;\n"
                                                "  sub_reg u_reg();\n"
                                                "  sub_reg u_b();\n"
                                                "endmodule\n"
                                                "module sub_reg;\n"
                                                "  logic a, a_reg;\n"
                                                "endmodule\n"}});
    const std::string line = place(v, "top.state_reg").substr(0, place(v, "top.state_reg").find(' '));
    same("a signal called _reg", place(v, "top.state_reg"), line + " signal state_reg in top");
    same("a bit of it", place(v, "TOP.top.state_reg[2]"), line + " signal state_reg in top");
    same("its name for its values", signal(v, "top.state_reg[2]"), "top.state_reg");
    same("Vivado's register of a signal", signal(v, "top.count_reg"), "top.count");
    same("and its place", place(v, "top/count_reg[0]").substr(2), "signal count in top");
    same("an instance called _reg", signal(v, "top.u_reg.a"), "sub_reg.a");
    same("a module called _reg", signal(v, "sub_reg.a_reg"), "sub_reg.a_reg");
    same("of both, the one named", signal(v, "top.u_b.a_reg") + " " + signal(v, "top.u_b.a"), "sub_reg.a_reg sub_reg.a");

    for (const std::string type : {"record x : integer; end record", "record x : integer; end record p", "protected procedure go; end protected p"}) {
        const HdlIndex h = hdl_index({{"/p/a.vhd", "entity e is port (c : in bit); end entity;\n"
                                                   "architecture rtl of e is\n"
                                                   "  function f(n : integer) return integer is\n"
                                                   "    type p is " + type + ";\n"
                                                   "    variable v : integer;\n"
                                                   "  begin\n"
                                                   "    if n > 0 then return 1; end if;\n"
                                                   "    return 0;\n"
                                                   "  end function;\n"
                                                   "  signal after_it : bit;\n"
                                                   "begin\n"
                                                   "  u : entity work.later port map (c => c);\n"
                                                   "end architecture;\n"
                                                   "entity later is port (c : in bit); end entity;\n"}});
        const auto e = h.modules.find("e");
        same("VHDL after a function with a type: " + type,
             e == h.modules.end() ? "no e" : std::to_string(e->second.instances.size()) + (e->second.signals.contains("after_it") ? " signal" : "") + (h.modules.contains("later") ? " later" : ""),
             "1 signal later");
    }
    if (!failed) std::puts("hdlnames: ok");
    return failed ? 1 : 0;
}
