// gD, and "Show the drivers and loads of the signal at the cursor", through
// the elaborated design: yosys reads the design's sources (with slang as its
// front end where the yosys there has read_slang, else its own reader),
// elaborates and flattens it (`proc; flatten; opt_clean`), and hdlnet.hpp
// follows the signal's bits through it: what drives them wherever in the
// design, what reads them, and the names they have in other instances
// (through ports and assigns). On a worker. Where yosys is not there, or cannot
// read the design, or the signal is not in what it made: the lines of the
// signal's own module that name it (hdl_drivers_text), and why.
// blit.opt.hdl.drivers = "text" asks for those alone.
#include <algorithm>
#include <map>
#include <memory>

#include "apphdl.hpp"
#include "config.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "hdlgen.hpp"
#include "hdlindex.hpp"
#include "hdlnet.hpp"
#include "hdlyosys.hpp"
#include "netlist.hpp"

namespace blit {

// What yosys said of a signal that was asked about.
struct HdlNetAnswer {
    std::string module, name;  // (what was asked)
    std::string root;          // (the sources' paths are from here: yosys's src is as it was handed them)
    std::vector<HdlNetRow> rows;
    std::string why;           // (no rows: why not)
    std::string said;          // (rows, and a word about them)
};

namespace {

std::string leaf_of(const std::string& path) { return std::string(path_base(path)); }

constexpr const char* kFlat = "proc; flatten; opt_clean";  // (the passes that make one flat netlist of the design)

}  // namespace

std::shared_ptr<Yosys> HdlFeature::yosys() {
    if (!yosys_) yosys_ = std::make_shared<Yosys>();
    return yosys_;
}

void HdlFeature::hdl_drivers(const std::string& module, const std::string& name) {
    if (workspace_.config().hdl_drivers != "design") return hdl_drivers_text(module, name);
    if (hdl_wait_far([this, module, name] { hdl_drivers(module, name); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    const auto mit = ix ? ix->modules.find(module) : decltype(ix->modules.end()){};
    const std::shared_ptr<const HdlOrigins> from = hdl_view().from;
    if (!ix || mit == ix->modules.end()) {
        if (const HdlModule* m = from ? hdl_module_named(*from->index(), module) : nullptr)  // (a source nothing has been made from)
            if (const HdlFrontend* lang = hdl_frontend_of(m->at.file)) {
                if (!hdl_generated().empty()) return status_.notify("Drivers and loads are read from the Verilog, and " + std::string(lang->name) + " made none from " + module, 1);
                return status_.notify("Drivers and loads are read from the Verilog, and none has been made from " + module + " yet: build the design (" + lang->make + ")", 1);
            }
        return status_.notify("No module " + module + " in the sources", 1);
    }
    const auto sit = mit->second.signals.find(name);
    if (sit == mit->second.signals.end()) return hdl_drivers_text(module, name);  // (an instance's name: its lines)
    HdlSources src;
    if (!hdl_sources(&src)) return;
    // (The design's top: the list's, else the one module nothing instantiates,
    // else as yosys finds it; never the module of the file in front for its
    // own sake, which would leave out where its signals go.)
    if (!src.listed) src.top = ix->tops.size() == 1 ? ix->tops.front() : std::string();
    YosysDesign design = yosys_design(src.root, std::move(src.files), std::move(src.incdirs), std::move(src.defines), std::move(src.top));
    // (Where the signal is declared, as yosys's src names it: from where it runs.)
    // (Verilog that says in attributes where it came from: yosys names that place.)
    HdlPlace at = sit->second;
    if (HdlPlace said = from ? from->said(at) : HdlPlace{}; said.line && !hdl_source_name(said.file) && from->wrote(at.file)->attributes) at = std::move(said);
    std::string decl = at.file;
    if (std::string h, t; split_remote(decl, &h, &t)) decl = t;
    status_.notify("Following " + name + " through the design with yosys\xE2\x80\xA6");
    ++nets_asked_;
    tasks_.job([this, yosys = yosys(), module, name, decl, line = at.line, col = at.col, design = std::move(design), show_root = src.root](std::stop_token stop) -> std::function<void()> {
        HdlNetAnswer r;
        r.module = module, r.name = name, r.root = show_root;
        bool own_reader = false;
        Netlist nl;
        if (yosys->netlist(design, kFlat, stop, &nl, &own_reader, &r.why) && hdl_net_rows(nl, name, decl, line, col, &r.rows, &r.why) && own_reader)
            r.said = "read by yosys's own SystemVerilog reader (no read_slang in the yosys " + (design.host.empty() ? std::string("here") : "on " + design.host) + ")";
        return [this, r = std::move(r)]() mutable { hdl_net_done(r); };
    });
}

// The design elaborated and flattened by yosys, on a worker (this machine's
// folder only) and looked into by `read` there, then `then` on the UI
// thread with it (or why not).
void HdlFeature::hdl_flat_netlist(std::function<void(const Netlist&)> read, std::function<void(std::shared_ptr<const Netlist>, const std::string& why, const std::string& root)> then) {
    if (hdl_wait_far([this, read, then] { hdl_flat_netlist(read, then); })) return;
    HdlSources src;
    if (!hdl_sources(&src)) return;
    if (is_remote(src.root)) return status_.notify("This reads the design with yosys on this machine: a folder here", 1);
    if (!src.listed) {
        const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
        src.top = ix && ix->tops.size() == 1 ? ix->tops.front() : std::string();
    }
    tasks_.job([design = yosys_design(src.root, std::move(src.files), std::move(src.incdirs), std::move(src.defines), std::move(src.top)), root = src.root, yosys = yosys(), read = std::move(read),
                then = std::move(then)](std::stop_token stop) -> std::function<void()> {
        std::string why;
        auto nl = std::make_shared<Netlist>();
        bool own_reader = false;
        yosys->netlist(design, kFlat, stop, nl.get(), &own_reader, &why);
        if (why.empty()) read(*nl);
        return [then, nl, why, root] { then(why.empty() ? nl : nullptr, why, root); };
    });
}

bool HdlFeature::hdl_net_busy() const { return nets_asked_ > 0; }

// yosys has said what drives a signal and what reads it, or why it cannot.
void HdlFeature::hdl_net_done(HdlNetAnswer& r) {
    --nets_asked_;
    if (r.rows.empty()) return hdl_drivers_text(r.module, r.name, "Within " + r.module + " only: " + r.why);
    // (A place yosys names as it was handed the file: from where it ran.)
    std::string host, there;
    const bool far = split_remote(r.root, &host, &there);
    auto place_of = [&](const std::string& f) {
        if (f.empty()) return f;
        if (f[0] != '/') return r.root + "/" + f;
        return far ? remote_prefix(host) + f : f;
    };
    std::map<std::string, std::string> texts;
    // (A line of a source as shown: a long one, as a port list in a
    // module's header is, cut to what is around the column.)
    auto line_of = [&](const std::string& file, u32 line, u32 col) {
        auto it = texts.find(file);
        if (it == texts.end()) {
            std::string t;
            hdl_text(file, &t);
            it = texts.emplace(file, std::move(t)).first;
        }
        const std::string& t = it->second;
        size_t at = 0;
        for (u32 l = 1; l < line && at != std::string::npos; ++l) at = t.find('\n', at) == std::string::npos ? std::string::npos : t.find('\n', at) + 1;
        if (at == std::string::npos) return std::string();
        std::string s = t.substr(at, t.find('\n', at) - at);
        const size_t lead = s.find_first_not_of(" \t");
        if (lead == std::string::npos) return std::string();
        if (s.size() - lead <= 72 || !col) return s.substr(lead);
        const size_t c = std::min<size_t>(col - 1, s.size());
        size_t from = std::max(lead, c > 24 ? c - 24 : 0);
        if (from > lead)  // (from a word's start)
            if (const size_t sp = s.find(' ', from); sp != std::string::npos && sp < c) from = sp + 1;
        const size_t n = std::min<size_t>(s.size() - from, 48);
        return std::string(from > lead ? "\xE2\x80\xA6" : "") + s.substr(from, n) + (from + n < s.size() ? "\xE2\x80\xA6" : "");
    };
    // (A place in a library the design's sources use, as a clock's is, and a net's where yosys put
    // several together: its name's own, in the module it is in.)
    const HdlView view = hdl_view();
    auto at_home = [&](const HdlNetRow& row, std::string* file, u32* line, u32* col) {
        const size_t space = row.what.find("put ");
        const std::string name = row.kind == HdlNetRow::kWired ? "." + row.what : space != std::string::npos ? "." + row.what.substr(space + 4) : "";
        const bool known = view.from && view.from->known(*file);
        if (!view.from || (known && name.empty()) || view.from->wrote(*file) || hdl_source_name(*file)) return;
        HdlPlace at, from;
        std::string what;
        if (hdl_path_place(*view.ix, row.instance + name, &at, &what) && (!known || what.starts_with("signal ")) && view.from->place(at, &from)) *file = from.file, *line = from.line, *col = from.col;
    };
    std::vector<HdlDriverRow> more;
    for (const HdlNetRow& row : r.rows) {
        const bool port = row.what.starts_with("input ") || row.what.starts_with("output ") || row.what.starts_with("inout ");
        // (Cells of its own instance: its module's own lines say where, better than yosys's cells do.
        // Places yosys keeps none of: yosys's own, nothing to go to.)
        if (row.own || row.file.empty() || !row.line) continue;
        std::string file = place_of(row.file);
        u32 line = row.line, col = row.col;
        at_home(row, &file, &line, &col);
        const std::string text = line_of(file, line, col);
        HdlDriverRow d;
        d.kind = row.kind == HdlNetRow::kDrives ? 0 : row.kind == HdlNetRow::kWired ? 1 : 2;
        d.item = std::string(d.kind == 0 ? "drives  " : d.kind == 1 ? "wired   " : "reads   ") + row.instance;
        if (row.kind == HdlNetRow::kWired) d.item += "." + row.what;
        else if (port) d.item += " (" + row.what + " of the design)";
        if (!row.bits.empty()) d.item += " " + r.name + row.bits;
        d.item += "  " + leaf_of(file) + ":" + std::to_string(line) + (text.empty() ? "" : ": " + text);
        d.file = file, d.line = line, d.col = col;
        more.push_back(std::move(d));
    }
    if (!r.said.empty()) status_.notify(r.name + ": " + r.said, 1);
    hdl_drivers_text(r.module, r.name, {}, &more);
}

}  // namespace blit
