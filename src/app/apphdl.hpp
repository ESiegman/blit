#pragma once
// The HDL design (apphdl.cpp, apphdlwave.cpp, apphdlnet.cpp, appblocks.cpp,
// apphdlcheck.cpp, apphdlcdc.cpp, apphdlbits.cpp, appschematic.cpp): its index and file list (here or on
// another machine), the hierarchy, its signals in the waves, the netlist,
// its blocks and clock domains, its checks and lint, instances put in, and
// the schematic: a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "docsaccess.hpp"
#include "frameaccess.hpp"
#include "hdlaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
struct LspServer;
struct FileList;
struct FrameDesc;
struct HdlIndex;
struct HdlWaveMap;
struct Netlist;
struct SchView;
struct WaveView;

// A row of a signal's drivers and loads from beyond its module's own lines
// (HdlFeature::hdl_drivers_text's `more`): 0 drives, 1 wired, 2 reads.
struct HdlDriverRow {
    u8 kind = 0;
    std::string item, file;
    u32 line = 0, col = 0;
    bool own = false;  // one of its module's own lines
};

// The design's sources, as yosys reads them (HdlFeature::hdl_sources).
struct HdlSources {
    std::string root;  // where yosys runs, and the sources' paths are from
    std::vector<std::string> files, incdirs, defines;
    std::string top;   // (empty: the one yosys finds)
    bool listed = false;  // (from the project's file list)
};

// Whether a tab is a source of one of the languages that write Verilog (apphdlgen.cpp).
bool hdl_original(const Doc& d);

class HdlFeature {
public:
    HdlFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, BoardAccess& board,
               HdlAccess& hdl_tools, LspAccess& code, DocsAccess& pages, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
               ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), board_(board), hdl_tools_(hdl_tools),
          code_(code), pages_(pages), frame_(frame), layout_(layout), input_(input), views_(views) {}
    void hdl_list_check(const std::string& path);
    std::shared_ptr<const FileList> hdl_project_list(std::string* path = nullptr, const std::string& folder = {});
    std::shared_ptr<const HdlIndex> hdl_index_now();
    void file_gone(const std::string& path);  // apphdl.cpp: a file no longer on disk: the problems found in it (a file list's) gone
    void hdl_far_done();                                                     // (Wake::kHdl)
    bool hdl_far_busy() const;
    bool hdl_index_coming() const;  // a worker is making the index
    bool hdl_wait_far(std::function<void()> then);  // (true: the design is still to be read, another machine's or a large one; then run once it has been)
    bool hdl_text(const std::string& file, std::string* text);
    void hdl_hierarchy();
    void hdl_go_path(const std::string& path, const std::string& file = {}, u32 line = 0);  // (file, line: where a dump says it is declared, for a design with no index)
    void hdl_server_args(LspServer* s, const std::string& folder);
    void bd_show();  // "Show the block design…"
    void hdl_insert_instance();
    void hdl_connect_ports(bool all);
    void hdl_wave_add(const std::string& module, const std::string& name);
    void hdl_wave_add_here();
    // The sources a design's Verilog was made from (Veryl's, Amaranth's, SpinalHDL's; apphdlgen.cpp, hdlgen.hpp).
    void hdl_made_here();                                              // "Show the Verilog made from this line"
    void hdl_problems_original(std::vector<struct BuildProblem>* found);  // problems in generated Verilog, put where it came from
    bool hdl_net_busy() const;
    void hdl_cdc_show();   // "Show the clock domains and their crossings" (apphdlcdc.cpp)
    void hdl_cdc_waive();  // "Waive the clock-domain problem…"
    void cdc_marks(FrameDesc& fd, Font& font);  // each signal's width and clock domain, after the line that declares it
    int cdc_wait_ms();     // until the design is to be read again for what was typed (-1: it is not)
    bool cdc_busy() const;
    std::string cdc_marks_dump();
    bool hdl_bits_hover(u64 off, std::function<void(const std::vector<struct BitsLine>&)> then);  // (HdlAccess; apphdlbits.cpp)
    void hdl_drivers_here();
    void hdl_drivers_path(const std::string& path);
    void hdl_wave_marks(FrameDesc& fd, Font& font);
    bool state_machine_shown(const Doc& d, std::string* name, std::string* mermaid) const;  // (HdlAccess)
    void schematic_wave_follow();  // (each frame) a state machine on show lit at the state the waves' cursor is in
    std::string hdl_wave_marks_dump();
    void schematic_open(bool fsm = false, std::string cone = {}, std::string module = {}, std::string name = {});  // (fsm: its state machines, as state diagrams; cone: the gate view, back from that cell or net, "u_cnt/q_reg[3]"; module and name: that module shown, its signal's or instance's node chosen)
    void schematic_here();  // the module the cursor is in, the signal or instance at the cursor chosen
    void schematic_done();                         // (Wake::kSchematic)
    bool schematic_key(const SDL_KeyboardEvent& k);
    bool schematic_idle() const;                   // (tests) nothing being made
    std::string schematic_dump();                  // (tests) the tab in front's schematic
    bool schematic_click(Doc& d, float px, float py);  // a click on a node (window pixels): it chosen
    bool schematic_node_at(const std::string& name, float* x, float* y);  // (tests) where a node is in the window, in points
    void schematic_cone(SchView& v, bool fresh);                // (the gate view's cone of the module shown, made again from its roots when fresh)
    void hdl_blocks_show(const std::string& module = {});  // "Show the block diagram" (hdlblocks.hpp): the module the cursor is in, else the top  // "Show which interrupts and tasks share which globals" (irqshare.hpp)  // "Show the energy per region" (energy.hpp)

private:
    struct HdlView {
        std::shared_ptr<const HdlIndex> ix;
        std::shared_ptr<const class HdlOrigins> from;  // (null: the design is its own source)
    };
    struct HdlGenUi;
    HdlGenUi* hdl_gen();
    std::vector<std::string> hdl_generated();
    HdlView hdl_view();  // the design as its waves and its hierarchy see it
    bool hdl_far_view(HdlView* v);
    void hdl_go(const std::string& file, u32 line, u32 col);  // (a place of the design: in its original, where it has one)
    void hdl_go_name(const std::string& module, const std::string& name, const std::string& file, u32 line, u32 col);
    bool hdl_original_names(std::vector<std::pair<std::string, std::string>>* out, bool instances = false);
    void hdl_wave_add_any(const std::vector<std::pair<std::string, std::string>>& which);
    void hdl_net_done(struct HdlNetAnswer& r);
    void hdl_lint_done(const std::string& file, const std::string& tool, const std::string& why, std::vector<BuildProblem> found);
    struct HdlCheckUi;
    struct HdlCdcUi;
    struct HdlBitsUi;
    // The design as last read (cdc_look), for what asks of its signals.
    struct HdlRead {
        std::shared_ptr<const HdlIndex> ix;
        std::shared_ptr<const struct CdcSources> now;
        std::vector<struct CdcSourceFile> files;
    };
    HdlRead cdc_read() const;
    void cdc_look(bool problems, std::function<void()> then);
    void cdc_ready();
    void cdc_problems();
    std::string cdc_root();
    struct AcceptedStore cdc_accepted();
    void cdc_report_open(const struct CdcReport& r, const Netlist* nl, const std::string& root);
    std::vector<std::pair<std::string, std::shared_ptr<const struct HdlFileIndex>>> hdl_design_files();  // the index's sources, each as it was read (null: another machine's)
    struct HdlWaves;
    struct SchUi;
    struct HdlUi;
    bool hdl_far(const std::string& root, std::function<void()> then = {}, bool again = false);  // another machine's design read (false: still to come; again: read once more first)
    void hdl_list_problems(const std::string& list, const struct FileList& fl);
    std::vector<std::string> hdl_far_files();  // another machine's design's sources, as last read  // a source's text: its tab's, another machine's as read, else the disk's
    std::vector<std::string> hdl_hier_texts();
    bool hdl_hier_side(int index, bool right);
    void hdl_hier_tops();
    void hdl_source_check(const std::string& path);
    void hdl_waivers_saved(const std::string& path);      // a .vlt: the design linted again with it
    void hdl_waivers_look(std::shared_ptr<struct LintWaived> ask);  // whether its entries still match
    void accepted_changed(const std::string& path);
    const struct HdlWaveMap* hdl_wave_map(struct WaveView& v, u64 doc, std::shared_ptr<const struct HdlIndex> ix = nullptr);
    bool hdl_name_here(std::string* module, std::string* name, bool instances = false);  // (instances: an instance's name too)
    void hdl_drivers(const std::string& module, const std::string& name);       // through the design, else as hdl_drivers_text
    void hdl_drivers_text(const std::string& module, const std::string& name, const std::string& note = {}, const std::vector<HdlDriverRow>* more = nullptr);
    void hdl_flat_netlist(std::function<void(const Netlist&)> read, std::function<void(std::shared_ptr<const Netlist>, const std::string& why, const std::string& root)> then);
    bool hdl_sources(HdlSources* out);
    std::shared_ptr<class Yosys> yosys();  // (what every view of the design asks: hdlyosys.hpp)
    bool hdl_wave_bits(const std::string& module, const std::string& signal, std::string* bits, u64* key);
    void schematic_paint(u64 doc, SchView& v, bool relayout);  // (its module laid out again or not, painted on a thread)
    void schematic_choose(Doc& d, SchView& v);  // (v.choose_name's node chosen, the view zoomed to it)
    void schematic_make(u64 doc, const SchView& v, int mode);  // (yosys on a thread: 0 RTL, 1 state machines, 2 gates)
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BoardAccess& board_;
    HdlAccess& hdl_tools_;
    LspAccess& code_;
    DocsAccess& pages_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    ViewAccess& views_;
    std::shared_ptr<HdlCheckUi> hdlcheck_;
    std::shared_ptr<HdlCdcUi> cdc_;
    std::shared_ptr<HdlBitsUi> bits_;
    std::shared_ptr<HdlWaves> hdlw_;
    std::shared_ptr<SchUi> schui_;
    std::shared_ptr<class Yosys> yosys_;
    int nets_asked_ = 0;  // (signals whose drivers and loads yosys was asked for, and has not yet said)
    std::shared_ptr<HdlUi> hdl_;
    std::shared_ptr<HdlGenUi> gen_;
};

}  // namespace blit
