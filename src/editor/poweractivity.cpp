#include "poweractivity.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "tclread.hpp"
#include "tclsession.hpp"

namespace blit {

namespace {

constexpr size_t kMostScopes = 2000;
constexpr size_t kMostNames = size_t{16} << 20;  // bytes of nets' names given to a script

bool plain_name(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

size_t depth_of(std::string_view path) { return static_cast<size_t>(std::ranges::count(path, '/')) + 1; }

// What each script starts with: the simulation's instances, each with its
// nets, and which of them is the design, by its ports' names. The design's
// testbench has them too (its own clk and rst): so a top is the last choice.
std::string scope_tcl(const PowerAsk& ask) {
    std::vector<const SaifScope*> scopes;
    for (const SaifScope& s : ask.scopes) scopes.push_back(&s);
    std::ranges::stable_sort(scopes, {}, [](const SaifScope* s) { return depth_of(s->path); });
    if (scopes.size() > kMostScopes) scopes.resize(kMostScopes);
    std::string t = "set blit_scopes {\n";
    size_t bytes = 0;
    for (const SaifScope* s : scopes) {
        if (bytes > kMostNames) break;
        t += "  {" + tcl_element(s->path) + " {";
        std::set<std::string_view> names;
        for (const std::string& n : s->nets)
            if (plain_name(n) && names.insert(n).second) t += (names.size() > 1 ? " " : "") + n, bytes += n.size() + 1;
        t += "}}\n";
    }
    t += "}\n"
         "proc blit_scope {ports} {\n"
         "  global blit_scopes\n"
         "  foreach p $ports { regsub {\\[[0-9:]+\\]$} $p {} p; set want($p) 1 }\n"
         "  set best {}; set most 0; set deep 0\n"
         "  foreach s $blit_scopes {\n"
         "    set n 0\n"
         "    foreach net [lindex $s 1] { if {[info exists want($net)]} { incr n } }\n"
         "    set d [llength [split [lindex $s 0] /]]\n"
         "    if {$d == 1} { set d 1000000 }\n"
         "    if {$n > $most || ($n > 0 && $n == $most && $d < $deep)} { set best [lindex $s 0]; set most $n; set deep $d }\n"
         "  }\n"
         "  set of [array size want]\n"
         "  if {$most == 0 || 2 * $most < $of} {\n"
         "    puts \"ERROR: no instance in the simulation has this design's ports ($most of $of at most): is it a simulation of this design?\"\n"
         "    exit 1\n"
         "  }\n"
         "  return $best\n"
         "}\n";
    return t;
}

std::string said_tcl(const PowerAsk& ask) { return "puts \"blit: activity of $blit_in in " + tcl_quote(ask.of).substr(1) + "\n"; }

std::string vivado_script(const PowerAsk& ask) {
    return "# Power from a simulation's activity (blit's \"Estimate power from activity\").\n" + scope_tcl(ask) +
           "open_checkpoint " + tcl_quote(ask.design) + "\n"
           "set blit_ports {}\n"
           "foreach p [get_ports] { lappend blit_ports [get_property NAME $p] }\n"
           "set blit_in [blit_scope $blit_ports]\n" + said_tcl(ask) +
           "# (Two warnings of every run: that the testbench's own nets are not in the design, and that the clock's rate is its constraint's.)\n"
           "set_msg_config -id {Power 33-395} -suppress\nset_msg_config -id {Power 33-330} -suppress\n"
           "read_saif -strip_path $blit_in " + tcl_quote(ask.saif) + "\n"
           "report_power\n";
}

std::string sta_script(const PowerAsk& ask) {
    // (The design's own script may end the tool: then it goes on here.)
    return "# Power from a simulation's activity (blit's \"Estimate power from activity\").\n" + scope_tcl(ask) +
           "if {[info commands read_saif] eq {}} {\n"
           "  puts \"ERROR: this OpenSTA cannot read a simulation's activity (read_saif): a newer one can\"\n"
           "  exit 1\n"
           "}\n"
           "cd " + tcl_quote(ask.folder) + "\n"
           "rename exit blit_exit\n"
           "proc exit {args} { return -code error -errorcode BLIT_EXIT \"the script ended\" }\n"
           "if {[catch {source " + tcl_quote(ask.design) + "} blit_why] && $errorCode ne {BLIT_EXIT}} {\n"
           "  puts \"ERROR: $blit_why\"\n"
           "  blit_exit 1\n"
           "}\n"
           "rename exit {}\n"
           "rename blit_exit exit\n"
           "set blit_ports {}\n"
           "foreach p [get_ports *] { lappend blit_ports [get_property $p full_name] }\n"
           "set blit_in [blit_scope $blit_ports]\n" + said_tcl(ask) +
           "read_saif -scope $blit_in " + tcl_quote(ask.saif) + "\n"
           "report_activity_annotation\n"
           "report_power\n"
           "catch { report_power -highest_power_instances 20 }\n";
}

// A design read for OpenSTA: linked, with the cells' libraries, and not by
// OpenROAD, whose scripts read the layout too.
bool sta_design(std::string_view text) {
    if (text.find("link_design") == std::string_view::npos || text.find("read_liberty") == std::string_view::npos) return false;
    bool linked = false, library = false;
    for (const TclCmd& c : tcl_commands(text)) {
        if (c.words.empty()) continue;
        const std::string& w = c.words[0];
        linked |= w == "link_design";
        library |= w == "read_liberty" || w == "foreach";  // (several libraries, gone through)
        if (w == "read_lef" || w == "read_def" || w == "read_db") return false;
    }
    return linked && library;
}

int checkpoint_stage(std::string_view path) {
    std::string leaf(path.substr(path.rfind('/') + 1));
    for (char& c : leaf) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    constexpr std::string_view kStages[] = {"synth", "opt", "plac", "phys", "rout"};
    int stage = 0;
    for (int i = 0; i < static_cast<int>(std::size(kStages)); ++i)
        if (leaf.find(kStages[i]) != std::string::npos) stage = i + 1;
    return stage;
}

}  // namespace

std::span<const PowerTool> power_tools() {
    static constexpr PowerTool kTools[] = {
        {"Vivado", "vivado", ".dcp", "a design checkpoint (.dcp)", false, nullptr, checkpoint_stage, vivado_script,
         [](std::string_view script) { return "vivado -mode batch -nojournal -nolog -source " + std::string(script); }},
        {"OpenSTA", "sta", ".tcl", "a Tcl script that reads and links the design for OpenSTA (read_liberty, read_verilog, link_design)", true, sta_design, nullptr, sta_script,
         [](std::string_view script) { return "sta -no_splash -exit " + std::string(script); }},
    };
    return kTools;
}

std::vector<PowerDesign> power_designs(const PowerTool& tool, std::vector<PowerDesign> found) {
    auto stage = [&](const PowerDesign& d) { return tool.stage ? tool.stage(d.path) : 0; };
    std::ranges::stable_sort(found, [&](const PowerDesign& a, const PowerDesign& b) {
        const int x = stage(a), y = stage(b);
        return x != y ? x > y : a.when > b.when;
    });
    if (!tool.stage) return found;
    std::set<std::string> folders;
    const bool staged = !found.empty() && stage(found.front()) > 0;
    std::erase_if(found, [&](const PowerDesign& d) {
        // (Beside a build's, one of no stage is a part's: an IP core's.)
        return (staged && stage(d) == 0) || !folders.insert(d.path.substr(0, d.path.rfind('/') + 1)).second;
    });
    return found;
}

std::string power_script_folder(std::string_view text, const std::string& script, const std::string& root, const std::function<bool(const std::string&)>& there) {
    const std::string own = script.substr(0, script.rfind('/'));
    for (const TclRan& c : tcl_run(text)) {
        if (!c.known || c.words.size() < 2 || !c.words[0].starts_with("read_")) continue;
        const std::string& file = c.words.back();
        if (file.starts_with('/') || file.find('$') != std::string::npos) continue;
        if (there(own + "/" + file)) return own;
        if (there(root + "/" + file)) return root;
    }
    return own;
}

}  // namespace blit
