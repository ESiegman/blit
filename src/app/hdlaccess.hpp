#pragma once
// HdlAccess: the HDL tools as a feature sees them: Vivado's Tcl console, the
// design's index and projects, its testbenches and simulations, the waves,
// the schematic, timing, an XDC file's names, the FPGA reports' outline.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "trigseq.hpp"

namespace blit {

struct HdlPlace;
struct BitsLine;  // (bitslice.hpp)
struct Doc;
struct TclEvent;
struct HdlIndex;
struct FileList;
struct Wave;
struct WaveFirst;
struct WaveView;
struct SimConfig;
struct SimConfigs;
class RegSpace;  // (regspace.hpp)
struct TimingPath;
struct TextPlace;
struct CompletionItem;  // (lsp.hpp)
struct LspServer;  // (lsp.hpp)

class HdlAccess {
public:
    virtual ~HdlAccess() = default;

    // Whether Vivado's Tcl session runs here; a command sent to it, its
    // answer given to `quiet` (none: shown in the Tcl console), always: also
    // that the session has ended, or that there is none (0, `quiet` told
    // before this returns); its number.
    // (there: whether it runs, here or on another machine.)
    virtual bool tcl_vivado_running() = 0;
    virtual bool tcl_vivado_there() = 0;
    virtual u64 tcl_send(const std::string& cmd, std::function<void(const TclEvent&)> quiet) = 0;
    // The same for the FPGA on the board, through the one hardware session that
    // has its cable (the ILA tab's), connected first where it is not; `then`
    // given its answer, or why there is none.
    virtual void hw_tcl(const std::string& tcl, std::function<void(bool ok, const std::string& text)> then) = 0;
    // The probes a trigger of the FPGA's ILA can compare, with their widths
    // (none: it is not connected); and that ILA armed with a trigger state
    // machine `make` writes for them (false, and why), for so many minutes,
    // its capture opened (IlaFeature::run_program).
    virtual std::vector<TrigSignal> ila_probes() = 0;
    virtual void ila_run_program(const std::string& name, u32 minutes, std::function<bool(const std::vector<TrigSignal>& probes, std::string* text, std::string* why)> make, std::function<void(const std::string& capture)> done) = 0;

    // The project's register maps in one address space, given once they are read.
    virtual void design_registers(std::function<void(std::shared_ptr<const RegSpace>)> then) = 0;

    // The HDL project's index (its modules, ports and signals) as it is now;
    // its list of files (*path: the list's own file in blit's cache).
    virtual std::shared_ptr<const HdlIndex> hdl_index_now() = 0;
    virtual std::shared_ptr<const FileList> hdl_project_list(std::string* path = nullptr, const std::string& folder = {}) = 0;  // (folder: one added beside the working folder, "" the working folder's)

    // An HDL file's testbenches: each one's line and name.
    virtual const std::vector<std::pair<u32, std::string>>& hdl_benches(const Doc& d) = 0;

    // The waves' tabs open, in their order (front: only those in front of
    // their splits).
    virtual std::vector<WaveView*> wave_views(bool front) = 0;

    // What a design's hierarchical name (a cell, a net, a register) names in
    // its sources, gone to (file, line: where a dump says it is declared, for a
    // design with no index).
    virtual void hdl_go_path(const std::string& path, const std::string& file = {}, u32 line = 0) = 0;

    // Vivado's Tcl session, started if it is not running (false: it could not
    // be, or another session it would end is to be kept).
    virtual bool tcl_vivado() = 0;

    // Whether the HDL design is still to be read (another machine's, or a
    // large one's first index: `then` run once it has been); a signal of a module added to the waves; the schematic
    // opened (fsm: its state machines; cone: the gates back from that cell or
    // net).
    virtual bool hdl_wait_far(std::function<void()> then) = 0;
    virtual void hdl_wave_add(const std::string& module, const std::string& name) = 0;
    virtual void schematic_open(bool fsm, std::string cone) = 0;
    // The state machine a tab of an HDL design's shows (false: none): its
    // name, and it as a Mermaid state diagram.
    virtual bool state_machine_shown(const Doc& d, std::string* name, std::string* mermaid) = 0;

    // For the tests: a counterexample's dump's failed property; a Verilog
    // testbench at a line, run.
    virtual void counterexample(const std::string& dump, const std::string& path, u32 line) = 0;
    virtual bool hdl_bench_at(const Doc& d, u64 line, std::string* name) = 0;
    virtual void hdl_run_testbench(const std::string& which) = 0;
    // The Verilog testbench in front as a simulation's configuration, and the
    // folder it runs in (false: none is in front).
    virtual bool testbench_in_front(SimConfig* out, std::string* folder) = 0;

    // A VHDL testbench run (which: its entity, "": the one at the cursor).
    virtual void vhdl_testbench_run(const std::string& which) = 0;

    // A folder's simulation configurations (.blit/sim.json; null: none).
    virtual const SimConfigs* sim_configs(const std::string& root) = 0;

    // The active one compiled and run (no test named).
    virtual void sim_run() = 0;

    // An HDL source's text: as it is in its tab, else as another machine's
    // design last read it, else from the disk here (false: none).
    virtual bool hdl_text(const std::string& file, std::string* text) = 0;

    // Timing paths (a report's) shown in the Timing tab, `source` said as
    // where they are from.
    virtual void timing_show(std::vector<TimingPath> paths, const std::string& source, const std::string& dir) = 0;

    // Each module's use in the Utilization tab, by a kind ("LUT": a resource's in the run's results).
    virtual void fpga_modules(const std::string& kind) = 0;

    // One of the Timing tab's paths drawn on the floorplan (appfloorplan.cpp).
    virtual void floorplan_path(size_t which) = 0;
    // One drawn from the netlist the vendor's tool made (appnetlist.cpp).
    virtual void netlist_path(size_t which) = 0;

    // A simulation's run ended (its terminal tab, folder, the waves it wrote,
    // when it started): its waves opened as a simulation's are, and `again` how it
    // is run again on a save.
    virtual void sim_ended(u64 term, const std::string& dir, const std::string& waves, i64 started, std::function<void()> again) = 0;
    // The last simulation is one a feature runs itself: how it is run again
    // on a save, and the waves it wrote.
    virtual void sim_again_by(std::function<void()> again, const std::string& waves) = 0;

    // The wave tab's cursor moved to a time read from text (false: no wave
    // tab, or not in its dump).
    virtual bool wave_go_time(const TextPlace& time) = 0;

    // The wave tab the sources talk to: the first in front of a split, else
    // the first open (null: none; *doc: its tab's number).
    virtual WaveView* wave_in_use(u64* doc) = 0;

    // A variable of a wave tab's dump added to its rows; a dump changed on
    // disk read again (its tab behind or not); the waves' states named again
    // (a state machine is new).
    virtual void wave_add_var(WaveView& v, u32 var) = 0;
    virtual void wave_read_if_changed(WaveView& v, bool known) = 0;
    virtual void wave_names_again() = 0;
    // A decoder's line given to a dump that has none and no view kept.
    virtual void wave_first_decoder(WaveView& v, const std::string& line) = 0;
    // What is found in the dump shown first, once it is read (WaveTabs::first_rows).
    virtual void wave_first_rows(WaveView& v, std::function<WaveFirst(const Wave&)> first) = 0;
    // What the run that wrote `dump` said: its setup and hold violations, if
    // it has any, marked on it where it is open.
    virtual void wave_timing_log(const std::string& dump, const std::string& text) = 0;

    // A folder's file list from its simulation configurations, the active
    // one's lists put together (null: no .blit/sim.json; *list: where it
    // was written).
    virtual std::shared_ptr<const FileList> sim_project_list(const std::string& root, std::string* list) = 0;

    // A click on a schematic's node (window pixels), or on the floorplan (which
    // is still the picture's, to be dragged: false).
    virtual bool schematic_click(Doc& d, float px, float py) = 0;

    // An XDC file's names; the FPGA reports' outline; HDL's server arguments.
    virtual void xdc_items(std::vector<CompletionItem>* out) = 0;
    virtual bool xdc_port_info(u64 off, std::vector<std::string>* lines, HdlPlace* at) = 0;
    // The bits a slice, a part-select or a concatenation at `off` of the
    // source in front stands for (false: none is there; `then` null: only
    // whether one is), given to `then` once the design is read (nothing
    // given: it is none after all).
    virtual bool hdl_bits_hover(u64 off, std::function<void(const std::vector<BitsLine>&)> then) = 0;
    virtual bool xdc_goto_port(bool beside) = 0;
    virtual bool fpga_outline() = 0;
    virtual void hdl_server_args(LspServer* s, const std::string& folder) = 0;  // (folder: a session folder's, "" the folder open's)

    // Whether a wave tab is open.
    virtual bool wave_any() = 0;
};

}  // namespace blit
