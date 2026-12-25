// A Verilog, SystemVerilog or VHDL design's schematic in a tab of its own
// (schematic.hpp draws it, netlist.hpp reads yosys's netlist). "Show the
// schematic" runs yosys on the project's sources (its file list, filelist.hpp,
// else the .sv, .v and .vhd files in the file's folder), with its include folders
// and defines, on a thread: `read_slang` where the yosys there has that
// front end (asked once), else `read_verilog -sv`, and VHDL through GHDL's
// plugin where it has that (hdlyosys.hpp); then hierarchy, proc and
// opt, and the netlist as JSON. A module of it is laid out and painted on
// another thread, and shown as a picture (the picture tab's: its zoom, its
// moving about). Keys: h j k l choose the cell or port that way, Enter on a
// submodule goes into it and Backspace back out, gd goes to the chosen
// one's source, r makes the netlist again.
#include <SDL3/SDL.h>

#include <cctype>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "apphdl.hpp"
#include "diagram.hpp"
#include "diagramtab.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "filelist.hpp"
#include "frame.hpp"
#include "fsm.hpp"
#include "hdlgen.hpp"
#include "hdlindex.hpp"
#include "hdlyosys.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "jobqueue.hpp"
#include "missing.hpp"
#include "netlist.hpp"
#include "picturestore.hpp"
#include "remote.hpp"
#include "schematic.hpp"
#include "wake.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);

constexpr float kSchSide = 4096;  // pixels a schematic's picture may have on a side

struct SchView {
    std::string root;                      // where yosys runs, and the sources' paths are from
    std::vector<std::string> files, incdirs, defines;
    std::string top;                       // (empty: the one yosys finds)
    std::shared_ptr<const Netlist> nl;
    std::vector<std::string> stack;        // the modules gone into, the one shown last
    std::shared_ptr<const Schematic> sch;  // as laid out
    int lit = -1;
    u64 gen = 0;                           // (each picture painted: its name's number)
    std::string picture;                   // the picture shown
    std::string message;                   // what went wrong, or what it is doing
    bool making = false, painting = false, g = false;
    // ("Show the state machines": the netlist's, the one shown, the state chosen)
    bool fsm_mode = false;
    std::vector<Fsm> fsms;
    int fsm = -1, state = -1;
    u64 wave_key = 0;  // (the wave tab's, when the state at its cursor was last looked at)
    // (the gate view, v: yosys's synth of the same sources, made once; the
    // module shown as a cone back from `roots`, `cone` its cells)
    bool gate = false;
    std::shared_ptr<const Netlist> gate_nl;
    std::vector<std::string> root_names;  // (what the cone is drawn back from, by name: the ports or nets chosen in the RTL view)
    std::vector<i64> roots;
    std::vector<bool> cone;
    u32 depth = 2;
    std::string cone_at;  // (shown first as the gate view's cone back from this cell or net, "u_cnt/q_reg[3]", once the netlist is made)
    std::string choose_module, choose_name;  // (shown first: the source's module, and its signal's or instance's node chosen once laid out)
};

struct HdlFeature::SchUi {
    struct Done {
        u64 doc = 0;
        bool painted = false;  // (else a netlist)
        bool gate = false;     // (a gate netlist)
        std::shared_ptr<const Netlist> nl;
        std::shared_ptr<const Schematic> sch;
        std::shared_ptr<const Drawing> drawn;  // (what it was painted from)
        std::vector<u8> rgba;
        int w = 0, h = 0;
        u64 gen = 0;
        std::string why, said;
    };
    std::mutex mu;
    std::vector<Done> done;
    std::map<std::string, int> slang;  // (under mu) whether yosys has read_slang: 1 yes, 0 no
    std::map<std::string, int> ghdl;   // (under mu) whether it reads VHDL (yosys_ghdl)
    // (main thread) Each tab's yosys, a lane of its own; the painting, one at a
    // time, and what stops each tab's last, which a newer one makes useless.
    std::map<u64, JobLane> makes;
    JobLane paints{"schematic:paint"};
    std::map<u64, std::stop_source> painting;
    int busy = 0;
};

namespace {

// The first module (or entity) a source declares ("" none), as the index reads it: not a word in a comment.
std::string first_module(const std::string& path, const std::string& text) {
    const HdlFileIndex one = hdl_index_file(path, text);
    const HdlIndex ix = hdl_index_merge({&one});
    const HdlModule* first = nullptr;
    for (const auto& [name, m] : ix.modules)
        if (!first || std::pair(m.at.line, m.at.col) < std::pair(first->at.line, first->at.col)) first = &m;
    return first ? first->name : std::string();
}

std::string source_module(std::string module);
const NlModule* shown_module(const SchView& v);
}  // namespace

// The design's sources, as yosys is to read them: the project's file list,
// else another machine's sources as read there, else the file in front's
// folder's; its top the list's, else the module of the file in front that
// nothing instantiates, else that file's first. False (and said) if none.
bool HdlFeature::hdl_sources(HdlSources* out) {
    std::string list;
    const std::shared_ptr<const FileList> fl = hdl_project_list(&list);
    const std::string here = full_path(docs_.front_doc()->ed.path);
    out->listed = fl && !fl->files.empty();
    const std::string* proot = workspace_.open_folder();
    if (fl && !fl->files.empty()) {
        out->root = list.substr(0, list.rfind('/'));
        out->files = fl->files, out->incdirs = fl->incdirs, out->defines = fl->defines, out->top = fl->top;
    } else if (is_remote(here) || (proot && is_remote(*proot))) {  // (another machine's, with no list: the sources read there)
        out->files = hdl_far_files();
        out->root = is_remote(here) ? here.substr(0, here.rfind('/')) : *proot;
        if (out->files.empty()) return status_.notify("No Verilog, SystemVerilog or VHDL files in " + out->root + ", and no file list (files.f) in the working folder", 1), false;
    } else if (const std::vector<std::string> made = here.empty() || !hdl_source_name(here) ? hdl_generated() : std::vector<std::string>(); !made.empty()) {
        // (the Verilog that Veryl, Amaranth or SpinalHDL made of the project's sources: the
        // index's, so that a module two of them have is read once)
        out->root = proot ? *proot : here.substr(0, here.rfind('/'));
        std::set<std::string> used;
        if (const std::shared_ptr<const HdlIndex> ix = hdl_index_now())
            for (const auto& [name, m] : ix->modules) used.insert(m.at.file);
        for (const std::string& f : made)
            if (used.contains(f)) out->files.push_back(f);
    } else {
        const std::string dir = here.empty() ? (workspace_.open_folder() ? *workspace_.open_folder() : workspace_.default_workdir()) : here.substr(0, here.rfind('/'));
        out->root = dir;
        for (const FsEntry& e : fs_list(dir))
            if (!e.dir && (e.name.ends_with(".sv") || e.name.ends_with(".v") || vhdl_source_name(e.name))) out->files.push_back(dir + "/" + e.name);
        if (out->files.empty()) return status_.notify("No Verilog, SystemVerilog or VHDL files in " + dir + ", and no file list (files.f) in the working folder", 1), false;
    }
    // (the top: the list's, else the module of the file in front that no
    // other module instantiates, else the file's first module)
    if (out->top.empty() && (here.ends_with(".sv") || here.ends_with(".v") || vhdl_source_name(here)) && std::ranges::find(out->files, here) != out->files.end()) {
        const std::string text = docs_.front_doc()->ed.buf.text(0, std::min<u64>(docs_.front_doc()->ed.buf.size(), 1u << 20));
        if (const std::shared_ptr<const HdlIndex> ix = hdl_index_now())
            for (const std::string& t : ix->tops)
                if (const auto it = ix->modules.find(t); it != ix->modules.end() && it->second.at.file == here) {
                    out->top = t;
                    break;
                }
        if (out->top.empty()) out->top = first_module(here, text);
    }
    if (const Doc* d = docs_.front_doc(); out->top.empty() && hdl_original(*d))  // (a source it was made from: of the modules made from the one here, one that nothing instantiates first)
        if (const HdlView v = hdl_view(); v.from)
            for (const HdlModule* m : v.from->made_here(here, static_cast<u32>(d->ed.buf.line_of(d->ed.cursor()) + 1)))
                if (hdl_source_name(m->at.file) && (out->top.empty() || std::ranges::find(v.ix->tops, m->name) != v.ix->tops.end())) out->top = m->name.substr(m->name.starts_with('\\') ? 1 : 0);
    return true;
}

void HdlFeature::schematic_open(bool fsm, std::string cone, std::string module, std::string name) {
    if (!schui_) schui_ = std::make_shared<SchUi>();
    // The sources: the project's file list, else this file's folder's.
    if (hdl_wait_far([this, fsm, cone, module, name] { schematic_open(fsm, cone, module, name); })) return;  // (another machine's design, or a large one: once it has been read)
    HdlSources src;
    if (!hdl_sources(&src)) return;
    // (A schematic of the design open already, made and not a cone: that one,
    // the module asked for gone into and the name chosen in it.)
    if (cone.empty())
        for (Doc* dp : docs_.open_docs()) {
            Doc& d = *dp;
            if (!d.sch || d.sch->fsm_mode != fsm || d.sch->gate || d.sch->making || !d.sch->nl || d.sch->root != src.root || d.sch->top != src.top) continue;
            SchView& v = *d.sch;
            docs_.show_doc(d.id);
            const NlModule* shown = shown_module(v);
            if (!module.empty() && !fsm && shown && source_module(shown->name) != module) {
                const auto it = std::ranges::find_if(v.nl->modules, [&](const NlModule& m) { return source_module(m.name) == module; });
                if (it == v.nl->modules.end()) return status_.notify(module + " is not in the netlist of " + shown->shown, 1);
                v.stack.push_back(it->name);
                v.lit = -1;
                d.title = "Schematic: " + it->shown;
                v.choose_name = std::move(name);  // (chosen once it is laid out: schematic_done)
                ++schui_->busy;
                schematic_paint(d.id, v, true);
                return;
            }
            if (!name.empty() && !fsm && v.sch) {
                v.choose_name = std::move(name);
                schematic_choose(d, v);
            }
            status_.redraw();
            return;
        }
    auto v = std::make_shared<SchView>();
    v->cone_at = std::move(cone);
    v->choose_module = std::move(module), v->choose_name = std::move(name);
    v->root = std::move(src.root), v->files = std::move(src.files), v->incdirs = std::move(src.incdirs), v->defines = std::move(src.defines), v->top = std::move(src.top);
    v->message = "Making the netlist with yosys\xE2\x80\xA6";
    v->making = true;
    v->fsm_mode = fsm;
    if (fsm) v->message = "Finding the state machines with yosys\xE2\x80\xA6";
    Doc* d = docs_.new_doc();
    d->title = std::string(fsm ? "FSM: " : "Schematic: ") + (v->top.empty() ? std::string("design") : v->top);
    d->read_only = true;
    d->sch = v;
    v->picture = "schematic:" + std::to_string(d->id) + ":0";
    static const u8 kClear[4] = {0, 0, 0, 0};
    panels_.picture_made(v->picture, kClear, 1, 1);
    d->image = panels_.picture_view(v->picture);
    docs_.show_doc(d->id);
    status_.redraw();

    schematic_make(d->id, *v, fsm ? 1 : 0);
}

// yosys, on a thread: its front end asked about once, then the netlist
// (mode 0 the RTL view's, 1 for the state machines, 2 the gate view's).
void HdlFeature::schematic_make(u64 id, const SchView& v, int mode) {
    std::shared_ptr<SchUi> keep = schui_;
    ++schui_->busy;
    const std::string root = v.root;
    std::string top = v.top;
    if (top.empty() && v.nl)  // (the gate view: the top the RTL view's yosys found)
        for (const NlModule& m : v.nl->modules)
            if (m.top) top = m.name;
    std::vector<std::string> files = v.files, incdirs = v.incdirs, defines = v.defines;
    if (!files.empty() && std::ranges::all_of(files, [](const std::string& f) { return vhdl_source_name(f); }))  // (GHDL names a VHDL design's entities in lower case)
        for (char& c : top) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool fsm = mode == 1, gate = mode == 2;
    // (another machine's design: yosys run there, on the paths as that machine names them)
    std::string host, there_root = root;
    if (split_remote(root, &host, &there_root)) {
        for (std::vector<std::string>* list : {&files, &incdirs})
            for (std::string& f : *list)
                if (std::string h, t; split_remote(f, &h, &t)) f = t;
    }
    schui_->makes.try_emplace(id, "schematic:make").first->second.post([keep, id, root = there_root, host, top, files, incdirs, defines, fsm, gate](const CancelToken& tok) {
        const std::stop_token stop = tok.stop();
        SchUi::Done r;
        r.doc = id;
        r.gate = gate;
        auto run = [&](const std::vector<std::string>& argv, std::string* out, std::string* err) {
            EngineSpec spec;
            spec.host = host;
            spec.argv = argv;
            spec.cwd = root;
            spec.timeout_ms = 300'000;
            std::mutex m;
            EngineExit ex;
            auto e = Engine::run(
                std::move(spec),
                [&](std::string_view line, Engine::Stream st) {
                    std::lock_guard l(m);
                    std::string& to = st == Engine::kErr ? *err : *out;
                    to.append(line).push_back('\n');
                },
                [&](const EngineExit& x) {
                    std::lock_guard l(m);
                    ex = x;
                });
            while (!e->wait(100))
                if (stop.stop_requested()) e->cancel();
            return ex;
        };
        int slang = -1;
        {
            std::lock_guard l(keep->mu);
            if (const auto it = keep->slang.find(host); it != keep->slang.end()) slang = it->second;
        }
        if (slang < 0) {
            std::string out, err;
            // (yosys says "No such command" and still ends well, and -q keeps
            // even that back: asked without it, the command's own help is what tells)
            const EngineExit ex = run({"yosys", "-p", "help read_slang"}, &out, &err);
            if (!ex.started || (ex.code == 127)) {
                r.why = not_installed("yosys", host);
            } else {
                const std::string said = out + err;
                slang = ex.code == 0 && said.find("No such command") == std::string::npos ? 1 : 0;  // ("No such command or cell type: read_slang")
                std::lock_guard l(keep->mu);
                keep->slang[host] = slang;
            }
        }
        // (VHDL sources: read through GHDL's plugin, where the yosys there has it)
        int ghdl = -1;
        if (r.why.empty() && hdl_has_vhdl(files)) {
            {
                std::lock_guard l(keep->mu);
                if (const auto it = keep->ghdl.find(host); it != keep->ghdl.end()) ghdl = it->second;
            }
            if (ghdl < 0) {
                ghdl = yosys_ghdl(run, host, &r.why);
                std::lock_guard l(keep->mu);
                if (ghdl >= 0) keep->ghdl[host] = ghdl;
            } else if (ghdl == 0) {
                r.why = yosys_no_ghdl(host);
            }
        }
        if (std::optional<std::string> script = r.why.empty() ? hdl_yosys_read(files, incdirs, defines, top, slang == 1, &r.why) : std::nullopt) {
            // (the state machines: found before opt merges their registers' enables and resets, which hides them)
            if (gate) *script += "synth" + (top.empty() ? std::string(" -auto-top") : " -top " + yosys_word(top).value_or(top)) + "; write_json -compat-int";  // (synth keeps the hierarchy)
            else *script += fsm ? "proc; opt_clean; fsm_detect; fsm_extract; write_json -compat-int" : "proc; opt -purge; write_json -compat-int";
            std::string out, err;
            std::vector<std::string> argv = {"yosys", "-q"};
            if (ghdl == 2) argv.insert(argv.end(), {"-m", "ghdl"});
            argv.insert(argv.end(), {"-p", *script});
            const EngineExit ex = run(argv, &out, &err);
            if (!ex.started) {
                r.why = !ex.error.empty() ? ex.error : not_installed("yosys", host);
                if (ex.error.find("not installed") == std::string::npos && ex.error.find("No such file") != std::string::npos) r.why = not_installed("yosys", host);
            } else if (ex.code != 0) {
                // (yosys's first ERROR line says why)
                std::string said = err + out;
                const size_t at = said.find("ERROR:");
                r.why = "yosys could not make the netlist" + (at == std::string::npos ? std::string() : ": " + said.substr(at + 7, said.find('\n', at) - at - 7));
            } else {
                auto nl = std::make_shared<Netlist>();
                std::string why;
                if (netlist_parse(out, nl.get(), &why)) r.nl = std::move(nl);
                else r.why = "yosys's netlist could not be read: " + why;
            }
            if (slang == 0 && !std::ranges::all_of(files, [](const std::string& f) { return vhdl_source_name(f); })) r.said = "SystemVerilog read by yosys's own reader (read_slang is not in the yosys here): some of it may not be";
        }
        {
            std::lock_guard l(keep->mu);
            keep->done.push_back(std::move(r));
        }
        post_wake(Wake::kSchematic);
    }, {.supersede = false});
}

namespace {

// A source file as the netlist names it (yosys's src: as it was handed the
// file, or from where it ran), as this machine names it: another machine's
// design's with its ssh://host before it.
std::string src_path(const SchView& v, const std::string& file) {
    if (file.empty()) return file;
    if (file[0] != '/') return v.root + "/" + file;
    std::string host, there;
    if (split_remote(v.root, &host, &there)) return remote_prefix(host) + file;
    return file;
}

// The source's name of a module yosys names: its $paramod\counter\W=... is
// counter, \uart_rx is uart_rx, yosys-slang's counter$top.u_cnt is counter
// (as netlist.cpp's shown_of has it).
std::string source_module(std::string module) {
    if (module.starts_with("$paramod")) {
        const size_t a = module.find('\\'), b = a == std::string::npos ? a : module.find('\\', a + 1);
        if (a != std::string::npos) module = module.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
    }
    if (module.starts_with('\\')) module.erase(0, 1);
    if (const size_t d = module.find('$'); d != std::string::npos && d > 0) module.resize(d);
    return module;
}

// The module a view shows: the one gone into last, else the top.
// (In the gate view, the gate netlist's: the same module there, else its top.)
const NlModule* shown_module(const SchView& v) {
    const std::shared_ptr<const Netlist>& nl = v.gate ? v.gate_nl : v.nl;
    if (!nl) return nullptr;
    if (!v.stack.empty())
        if (const NlModule* m = nl->find(v.stack.back()); m || !v.gate) return m;
    for (const NlModule& m : nl->modules)
        if (m.top) return &m;
    return nl->modules.empty() ? nullptr : &nl->modules.front();
}

// The words before a module's name in its tab's title.
const char* title_of(const SchView& v) { return v.gate ? "Gates: " : "Schematic: "; }

}  // namespace


// A state machine on show follows the waves: when the wave tab's cursor (or
// the row chosen, or what is read) has changed, the state its signal is in
// there is the one chosen and lit.
void HdlFeature::schematic_wave_follow() {
    if (!schui_ || hdl_tools_.wave_views(false).empty()) return;
    for (Doc* d : layout_.front_docs()) {
        if (!d || !d->sch || !d->sch->fsm_mode || d->sch->fsm < 0) continue;
        SchView& v = *d->sch;
        const Fsm& f = v.fsms[static_cast<size_t>(v.fsm)];
        std::string bits;
        u64 key = 0;
        if (!hdl_wave_bits(source_module(f.module), f.signal, &bits, &key)) {
            v.wave_key = key;
            continue;
        }
        if (key == v.wave_key) continue;
        v.wave_key = key;
        // (its code as the dump writes it: the same bits, the shorter padded with 0s)
        int at = -1;
        for (size_t i = 0; i < f.states.size(); ++i) {
            std::string a = f.states[i].code, b = bits;
            const size_t n = std::max(a.size(), b.size());
            a.insert(0, n - a.size(), '0'), b.insert(0, n - b.size(), '0');
            if (a == b) at = static_cast<int>(i);
        }
        if (at < 0 || at == v.state) continue;
        v.state = at;
        ++schui_->busy;
        schematic_paint(d->id, v, false);
    }
}

void HdlFeature::schematic_done() {
    if (!schui_) return;
    std::vector<SchUi::Done> done;
    {
        std::lock_guard l(schui_->mu);
        done.swap(schui_->done);
    }
    for (SchUi::Done& r : done) {
        --schui_->busy;
        Doc* d = docs_.find_doc(r.doc);
        if (!d || !d->sch) {
            schui_->painting.erase(r.doc);  // (its tab is closed)
            continue;
        }
        SchView& v = *d->sch;
        if (!r.painted) {  // a netlist
            v.making = false;
            if (v.message.ends_with("\xE2\x80\xA6")) status_.unnotify(v.message);  // (its "Making ...": done)
            if (!r.why.empty()) {
                v.message = r.why;
                status_.notify(r.why, 2);
                continue;
            }
            if (r.gate) {  // the gate view's netlist: the module shown as a cone in it
                v.gate_nl = std::move(r.nl);
                v.gate = true;
                v.lit = -1;
                schematic_cone(v, true);
                if (const NlModule* m = shown_module(v)) d->title = title_of(v) + m->shown;
                ++schui_->busy;
                schematic_paint(d->id, v, true);
                continue;
            }
            v.nl = std::move(r.nl);
            v.stack.clear();
            if (v.fsm_mode) {  // the state machines in it, each condition yosys made named by its source
                std::map<std::string, std::vector<std::string>> files;
                auto source = [&](const std::string& src) -> std::string {
                    std::string file;
                    u32 line = 0, col = 0;
                    if (!netlist_src(src, &file, &line, &col) || !col) return {};
                    const size_t dash = src.rfind('-'), dot = src.rfind('.');  // (the range's dash: the last; a path may have its own)
                    if (dash == std::string::npos || dot == std::string::npos || dot < dash) return {};
                    const u32 end_line = static_cast<u32>(std::atoi(src.c_str() + dash + 1)), end_col = static_cast<u32>(std::atoi(src.c_str() + dot + 1));
                    if (end_line != line || end_col <= col) return {};
                    file = src_path(v, file);
                    auto [it, fresh] = files.try_emplace(file);
                    if (fresh) {
                        std::string text;
                        if (hdl_text(file, &text)) {
                            size_t at = 0;
                            while (at <= text.size()) {
                                const size_t nl = std::min(text.find('\n', at), text.size());
                                it->second.push_back(text.substr(at, nl - at));
                                at = nl + 1;
                            }
                        }
                    }
                    if (line == 0 || line > it->second.size() || col - 1 >= it->second[line - 1].size()) return {};
                    return it->second[line - 1].substr(col - 1, end_col - col);
                };
                v.fsms.clear();
                for (const NlModule& m : v.nl->modules)
                    for (Fsm& f : fsm_from_netlist(m, source)) v.fsms.push_back(std::move(f));
                // (States known only by their codes, as yosys-slang leaves them:
                // named from the enum their signal is declared as, in the source.)
                std::vector<std::string> texts;  // (the sources', read once, at the first that needs them)
                for (Fsm& f : v.fsms) {
                    if (std::ranges::none_of(f.states, [](const FsmState& st) { return st.name == "S" + st.code; })) continue;
                    std::string file, decl, all;
                    u32 line = 0, col = 0;
                    if (netlist_src(f.src, &file, &line, &col)) {
                        file = src_path(v, file);
                        if (hdl_text(file, &all)) {
                            size_t at = 0;
                            for (u32 l = 1; l < line && at != std::string::npos; ++l) {
                                at = all.find('\n', at);
                                if (at != std::string::npos) ++at;
                            }
                            if (at != std::string::npos) decl = all.substr(at, all.find('\n', at) - at);
                        }
                    }
                    if (texts.empty()) {
                        texts.resize(v.files.size());
                        for (size_t i = 0; i < texts.size(); ++i) (void)hdl_text(v.files[i], &texts[i]);
                    }
                    for (size_t i = 0; i < texts.size(); ++i)
                        if (v.files[i] != file) all += "\n" + texts[i];
                    if (fsm_names_from_source(&f, decl, all)) continue;
                    // (A plain-Verilog machine, its states localparams: their
                    // names as the index has them, from the case on the signal.)
                    if (const std::shared_ptr<const HdlIndex> ix = hdl_index_now()) {
                        const std::string mod = source_module(f.module);
                        std::string sig = f.signal;
                        if (sig.starts_with('\\')) sig.erase(0, 1);
                        HdlEnum names;
                        if (const auto m = ix->modules.find(mod); m != ix->modules.end() && hdl_signal_names(*ix, m->second, sig, &names))
                            fsm_names_from_values(&f, names);
                    }
                }
                if (v.fsms.empty()) {
                    v.message = "yosys found no state machine in it";
                    status_.notify(v.message, 1);
                    continue;
                }
                auto show = [this, id = d->id](int which) {
                    Doc* dd = docs_.find_doc(id);
                    if (!dd || !dd->sch || which < 0) return;
                    SchView& vv = *dd->sch;
                    vv.fsm = which, vv.state = vv.fsms[static_cast<size_t>(which)].reset;
                    const Fsm& f = vv.fsms[static_cast<size_t>(which)];
                    dd->title = "FSM: " + (f.module.starts_with('\\') ? f.module.substr(1) : f.module) + "." + f.signal;
                    ++schui_->busy;
                    schematic_paint(id, vv, true);
                };
                if (v.fsms.size() == 1) {
                    show(0);
                } else {
                    std::vector<std::string> items;
                    for (const Fsm& f : v.fsms) items.push_back(f.module + "." + f.signal + " (" + std::to_string(f.states.size()) + " states)");
                    status_.choose("Which state machine", std::move(items), show);
                }
                continue;
            }
            if (const NlModule* m = shown_module(v)) {
                v.stack.push_back(m->name);
                d->title = "Schematic: " + m->shown;
            }
            if (!r.said.empty()) status_.notify(r.said, 1);
            if (!v.choose_module.empty()) {  // (from the source: its module, gone into from the top)
                const NlModule* top = shown_module(v);
                if (top && source_module(top->name) != v.choose_module) {
                    const auto it = std::ranges::find_if(v.nl->modules, [&](const NlModule& m) { return source_module(m.name) == v.choose_module; });
                    if (it != v.nl->modules.end()) {
                        v.stack.push_back(it->name);
                        d->title = "Schematic: " + it->shown;
                    } else {
                        status_.notify(v.choose_module + " is not in the netlist of " + top->shown, 1);
                        v.choose_name.clear();
                    }
                }
                v.choose_module.clear();
            }
            if (!v.cone_at.empty()) {  // (asked for as a cone: into the instances its path names, then the gate view back from its last part)
                std::vector<std::string> parts;
                for (size_t a = 0; a <= v.cone_at.size();) {
                    const size_t e = std::min(v.cone_at.find_first_of("/.", a), v.cone_at.size());
                    if (e > a) parts.push_back(v.cone_at.substr(a, e - a));
                    a = e + 1;
                }
                v.cone_at.clear();
                auto bare = [](std::string s) {
                    if (s.starts_with('\\')) s.erase(0, 1);
                    if (const size_t b = s.find('['); b != std::string::npos && b > 0) s.resize(b);
                    if (s.ends_with("_reg")) s.resize(s.size() - 4);
                    return s;
                };
                for (size_t i = 0; i + 1 < parts.size(); ++i) {
                    const NlModule* m = shown_module(v);
                    if (!m) break;
                    const std::string want = bare(parts[i]);
                    const auto c = std::ranges::find_if(m->cells, [&](const NlCell& x) { return x.submodule && bare(x.name) == want; });
                    if (c == m->cells.end()) break;
                    v.stack.push_back(c->type);
                }
                if (!parts.empty()) {
                    v.root_names = {bare(parts.back())};
                    v.depth = 2;
                    v.lit = -1;
                    v.making = true;
                    v.message = "Making the gate netlist with yosys\xE2\x80\xA6";
                    status_.notify(v.message, 0);
                    schematic_make(d->id, v, 2);
                    continue;
                }
            }
            v.lit = -1;
            ++schui_->busy;
            schematic_paint(d->id, v, true);
            continue;
        }
        if (r.gen != v.gen) continue;  // (another since)
        v.painting = false;
        if (!r.why.empty()) {
            v.message = r.why;
            continue;
        }
        if (r.sch) v.sch = std::move(r.sch);
        d->drawn = std::move(r.drawn);
        v.picture = "schematic:" + std::to_string(d->id) + ":" + std::to_string(r.gen) + "/" + d->title;  // (the picture tab's bottom row shows what is after the slash)
        panels_.picture_made(v.picture, r.rgba.data(), r.w, r.h, true);  // (painted over the theme's background)
        if (d->image) ImageTabs::repoint(*d->image, v.picture);
        v.message = v.sch && !v.sch->note.empty() ? v.sch->note : std::string();
        // (Its bottom row: what is shown and chosen, and its own keys, not a picture's.)
        if (d->image) {
            if (v.fsm_mode) {
                std::string info = std::to_string(v.fsms.size()) + (v.fsms.size() == 1 ? " state machine" : " state machines");
                if (v.fsm >= 0 && static_cast<size_t>(v.fsm) < v.fsms.size()) info = v.fsms[static_cast<size_t>(v.fsm)].signal + " \xC2\xB7 " + info;
                ImageTabs::footer(*d->image, info, {{"j k", "state"}, {"Enter", "its source"}, {"g w", "in the waves"}, {"+ - 0", "zoom"}});
            } else {
                std::string info;
                if (const NlModule* m = shown_module(v)) info = std::to_string(m->cells.size()) + (m->cells.size() == 1 ? " cell" : " cells");
                if (v.sch && v.lit >= 0 && static_cast<size_t>(v.lit) < v.sch->nodes.size()) {
                    const SchNode& n = v.sch->nodes[static_cast<size_t>(v.lit)];
                    info = (n.name.empty() ? n.label : n.label.empty() || n.label == n.name ? n.name : n.label + " " + n.name) + (info.empty() ? "" : " \xC2\xB7 " + info);
                }
                ImageTabs::footer(*d->image, info,
                                  {{"h j k l", "move"}, {"Enter", "into"}, {"Backspace", "up"}, {"g d", "source"}, {"g w", "waves"}, {"v", v.gate ? "RTL" : "gates"}, {"+ - 0", "zoom"}});
            }
        }
        if (v.gate)
            if (const NlModule* m = shown_module(v)) {
                const size_t in = static_cast<size_t>(std::ranges::count(v.cone, true));
                std::string from;
                for (const std::string& n : v.root_names) from += (from.empty() ? "" : ", ") + n;
                v.message = "Gates: " + std::to_string(in) + " of " + std::to_string(m->cells.size()) + " cells, back from " + (from.empty() ? std::string("its outputs") : from) +
                            (v.message.empty() ? "" : " \xC2\xB7 " + v.message);
            }
        views_.pictures_unmade([&](const std::string& n) { return !n.starts_with("schematic:" + std::to_string(d->id) + ":") || n == v.picture; });
        if (!v.choose_name.empty() && v.sch && !v.gate && !v.fsm_mode) schematic_choose(*d, v);
    }
    status_.redraw();
}

// How the schematic's points are its picture's pixels, as schematic_paint paints it.
static SchPlace sch_place(const Schematic& s, const TabLooks& lk) {
    const float density = std::max(1.0f, lk.density);
    return schematic_place(s, lk.font->px() / density, density, kSchSide);
}

// The node of the name asked for (v.choose_name: a signal's or an
// instance's, else the cell that drives its net) chosen, and the view
// zoomed to where it can be read, centred on it.
void HdlFeature::schematic_choose(Doc& d, SchView& v) {
    const std::string want = std::exchange(v.choose_name, {});
    int found = -1;
    for (size_t i = 0; i < v.sch->nodes.size() && found < 0; ++i)
        if (v.sch->nodes[i].name == want) found = static_cast<int>(i);
    for (size_t i = 0; i < v.sch->wires.size() && found < 0; ++i)
        if (v.sch->wires[i].net == want || v.sch->wires[i].net == "\\" + want) found = v.sch->wires[i].from;
    if (found < 0) return status_.notify(want + " is not drawn in the schematic: yosys optimised it away", 1);
    if (found != v.lit) {
        v.lit = found;
        ++schui_->busy;
        schematic_paint(d.id, v, false);
    }
    if (!d.image) return;
    const TabLooks lk = panels_.tab_looks();
    const SchPlace at = sch_place(*v.sch, lk);
    const SchNode& n = v.sch->nodes[static_cast<size_t>(found)];
    const float W = v.sch->w + 2 * at.margin, H = v.sch->h + 2 * at.margin;
    if (W > 0 && H > 0) ImageTabs::center(*d.image, (n.x + n.w / 2 + at.margin) / W, (n.y + n.h / 2 + at.margin) / H, at.density);
}

// A click on a node of the schematic in front chooses it, as h j k l do
// (gd then goes to its source, Enter into it); a click off the nodes is
// the picture's (it is dragged). Not a state machine's diagram: Mermaid's
// layout, not the schematic's.
bool HdlFeature::schematic_click(Doc& d, float px, float py) {
    if (!d.sch || !d.image || !d.sch->sch || d.sch->fsm_mode) return false;
    SchView& v = *d.sch;
    double ix = 0, iy = 0;
    if (!ImageTabs::picture_at(*d.image, px, py, &ix, &iy)) return false;
    const SchPlace at = sch_place(*v.sch, panels_.tab_looks());
    const int node = schematic_hit(*v.sch, static_cast<float>(ix / at.scale) - at.margin, static_cast<float>(iy / at.scale) - at.margin);
    if (node < 0) return false;
    if (node != v.lit) {
        v.lit = node;
        ++schui_->busy;
        schematic_paint(d.id, v, false);
    }
    return true;
}

bool HdlFeature::schematic_node_at(const std::string& name, float* x, float* y) {
    Doc* d = docs_.front_doc();
    if (!d || !d->sch || !d->sch->sch || !d->image) return false;
    const Schematic& s = *d->sch->sch;
    const SchPlace at = sch_place(s, panels_.tab_looks());
    for (const SchNode& n : s.nodes) {
        if (n.name != name) continue;
        float wx = 0, wy = 0;
        if (!ImageTabs::window_at(*d->image, (n.x + n.w / 2 + at.margin) * at.scale, (n.y + n.h / 2 + at.margin) * at.scale, &wx, &wy)) return false;
        *x = wx / frame_.density(), *y = wy / frame_.density();
        return true;
    }
    return false;
}

// The view's module laid out (when it is another) and painted with its
// chosen node lit, on a thread; its picture comes back as Wake::kSchematic.
void HdlFeature::schematic_paint(u64 id, SchView& v, bool relayout) {
    std::shared_ptr<SchUi> ui = schui_;
    const TabLooks lk = panels_.tab_looks();
    const NlModule* m = shown_module(v);
    if (!m) {
        v.message = "No module in the netlist";
        --ui->busy;
        return;
    }
    v.painting = true;
    const u64 gen = ++v.gen;
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    const std::string font_path = lk.font->path();
    const int font_index = lk.font->index();
    const float size = lk.font->px() / std::max(1.0f, lk.density);
    const float density = std::max(1.0f, lk.density);
    const std::vector<FontFile> fallbacks = font_fallbacks();
    std::shared_ptr<const Netlist> nl = v.gate ? v.gate_nl : v.nl;
    if (relayout) v.sch = nullptr;  // (it is another module's from now on: not to be painted under this one's title while this one is laid out)
    std::shared_ptr<const Schematic> had = v.sch;
    std::vector<bool> cone = v.gate ? v.cone : std::vector<bool>{};
    const std::string module = m->name;
    const int lit = v.lit;
    // (a state machine: drawn as its Mermaid state diagram, the chosen state lit)
    std::string mermaid;
    if (v.fsm_mode && v.fsm >= 0) {
        auto hex = [](DiagramColour c) {
            char b[16];
            std::snprintf(b, sizeof b, "#%02x%02x%02x", static_cast<int>(c.r * 255), static_cast<int>(c.g * 255), static_cast<int>(c.b * 255));
            return std::string(b);
        };
        mermaid = fsm_mermaid(v.fsms[static_cast<size_t>(v.fsm)], v.state, hex(pal.tone(kMdAccent, 0.3f)), hex(pal.of(kMdAccent)));
    }
    std::stop_source& last = ui->painting[id];
    last.request_stop();
    last = std::stop_source();
    ui->paints.post([ui, id, nl, had, module, lit, gen, pal, font_path, font_index, size, density, fallbacks, mermaid, cone, mine = last](const CancelToken& tok) mutable {
        const std::stop_callback quit(tok.stop(), [&mine] { mine.request_stop(); });
        const std::stop_token stop = mine.get_token();
        SchUi::Done r;
        r.doc = id, r.painted = true, r.gen = gen;
        if (stop.stop_requested()) {  // (another asked for before this one began)
            std::lock_guard l(ui->mu);
            ui->done.push_back(std::move(r));
            post_wake(Wake::kSchematic);
            return;
        }
        DiagramFont font;
        font.open(font_path, font_index, fallbacks);
        DiagramStyle st;
        st.font = &font;
        st.size = size;
        st.room = 1e6f;
        st.palette = pal;
        st.stop = stop;
        std::shared_ptr<const Schematic> sch = had;
        if (!mermaid.empty()) {  // (a state diagram, by the diagrams' own layout)
            Drawing dr;
            std::string err;
            if (diagram_make(mermaid, st, &dr, &err) != kDiagramDrawn) {
                r.why = "The state diagram could not be drawn: " + err;
            } else {
                const float scale = std::min({density, kSchSide / std::max(1.0f, dr.w), kSchSide / std::max(1.0f, dr.h)});
                RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * scale))), std::max(1, static_cast<int>(std::ceil(dr.h * scale))));
                diagram_paint(dr, scale, font, &img);
                diagram_opaque(img, pal);
                r.w = img.w(), r.h = img.h();
                r.rgba = std::move(img.pixels());
                r.drawn = std::make_shared<const Drawing>(std::move(dr));
            }
            std::lock_guard l(ui->mu);
            ui->done.push_back(std::move(r));
            post_wake(Wake::kSchematic);
            return;
        }
        if (!sch) {
            auto s = std::make_shared<Schematic>();
            const NlModule* mod = nl->find(module);
            std::string why;
            SchOptions opt;
            if (!cone.empty()) opt.cells = &cone;
            if (!mod) r.why = "No module " + module + " in the netlist";
            else if (!schematic_build(*nl, *mod, opt, st, s.get(), &why)) r.why = why.empty() ? std::string("It could not be laid out") : why;
            else sch = std::move(s);
        }
        if (sch) {
            Drawing dr;
            schematic_draw(*sch, st, lit, &dr);
            // (at the display's density, no side more than a picture may have)
            const float scale = std::min({density, kSchSide / std::max(1.0f, dr.w), kSchSide / std::max(1.0f, dr.h)});
            RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * scale))), std::max(1, static_cast<int>(std::ceil(dr.h * scale))));
            diagram_paint(dr, scale, font, &img);
            diagram_opaque(img, pal);
            r.w = img.w(), r.h = img.h();
            r.rgba = std::move(img.pixels());
            r.drawn = std::make_shared<const Drawing>(std::move(dr));
            r.sch = std::move(sch);
        }
        {
            std::lock_guard l(ui->mu);
            ui->done.push_back(std::move(r));
        }
        post_wake(Wake::kSchematic);
    }, {.priority = Priority::kNormal, .supersede = false});
}

bool HdlFeature::schematic_key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->sch || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    SchView& v = *d->sch;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    auto relight = [&](int to) {
        if (to < 0 || to == v.lit || !v.sch) return;
        v.lit = to;
        ++schui_->busy;
        schematic_paint(d->id, v, false);
    };
    auto into = [&](const std::string& module) {
        v.stack.push_back(module);
        v.lit = -1;
        if (v.gate) v.root_names.clear(), v.depth = 2, schematic_cone(v, true);  // (a cone of its own, back from its outputs)
        if (const NlModule* m = shown_module(v)) d->title = title_of(v) + m->shown;
        ++schui_->busy;
        schematic_paint(d->id, v, true);
    };
    if (v.fsm_mode) {  // a state machine: j/k the states, Enter or gd the chosen one's case in the source
        if (v.fsm < 0) return false;
        const Fsm& f = v.fsms[static_cast<size_t>(v.fsm)];
        const int n = static_cast<int>(f.states.size());
        auto pick = [&](int to) {
            if (n == 0) return;
            v.state = (to % n + n) % n;
            ++schui_->busy;
            schematic_paint(d->id, v, false);
        };
        auto to_source = [&] {
            if (v.state < 0) return;
            std::string file;
            u32 line = 0, col = 0;
            if (!netlist_src(f.src, &file, &line, &col)) return status_.notify("No source place for it in the netlist", 1);
            file = src_path(v, file);
            // (its case item: the state's name and a colon, after the declaration)
            std::string text;
            if (hdl_frontend_of(file)) return hdl_go_name(source_module(f.module), f.signal, file, line, col);
            const std::string& name = f.states[static_cast<size_t>(v.state)].name;
            if (hdl_text(file, &text)) {
                u32 ln = 1;
                size_t at = 0;
                while (at < text.size()) {
                    const size_t nl = std::min(text.find('\n', at), text.size());
                    const std::string_view l(text.data() + at, nl - at);
                    if (ln > line)
                        for (size_t p = l.find(name); p != std::string_view::npos; p = l.find(name, p + 1)) {
                            const bool start = p == 0 || !(std::isalnum(static_cast<unsigned char>(l[p - 1])) || l[p - 1] == '_');
                            size_t q = p + name.size();
                            while (q < l.size() && (l[q] == ' ' || l[q] == '\t')) ++q;
                            if (start && q < l.size() && l[q] == ':' && (q + 1 >= l.size() || l[q + 1] != ':')) return hdl_go(file, ln, static_cast<u32>(p + 1));
                        }
                    ++ln;
                    at = nl + 1;
                }
            }
            hdl_go(file, line, col);  // (no case item found: its declaration)
        };
        if (v.g) {
            v.g = false;
            if (k.key == SDLK_D && !shift) to_source();
            if (k.key == SDLK_W && !shift) hdl_wave_add(source_module(f.module), f.signal);  // (g w: its state signal in the waves)
            return true;
        }
        switch (k.key) {
            case SDLK_J: case SDLK_L: if (shift) return false; pick(v.state + 1); return true;
            case SDLK_K: case SDLK_H: if (shift) return false; pick(v.state - 1); return true;
            case SDLK_G: if (shift) return false; v.g = true; return true;
            case SDLK_RETURN: case SDLK_KP_ENTER: to_source(); return true;
            default: return false;
        }
    }
    if (v.g) {
        v.g = false;
        if (k.key == SDLK_W && !shift) {  // g w: the chosen port's or cell's net in the waves
            if (!v.sch || v.lit < 0) return true;
            const NlModule* m = shown_module(v);
            const SchNode& n = v.sch->nodes[static_cast<size_t>(v.lit)];
            std::string net;
            if (n.sym == SchNode::kPort) {
                net = n.name;
            } else if (m && n.index >= 0 && static_cast<size_t>(n.index) < m->cells.size()) {
                for (const NlConn& c : m->cells[static_cast<size_t>(n.index)].conns)
                    if (c.dir == NlDir::kOut && !c.bits.empty())
                        if (const NlNet* nn = m->net_of(c.bits[0]); nn && !nn->hidden) {
                            net = nn->name;
                            break;
                        }
            }
            if (!m || net.empty()) {
                status_.notify("No named net to add: it is yosys's own", 1);
                return true;
            }
            net = net.substr(0, net.find('['));
            hdl_wave_add(source_module(m->name), net);
            return true;
        }
        if (k.key == SDLK_D && !shift && v.sch && v.lit >= 0) {  // gd: the chosen one's source
            std::string file;
            u32 line = 0, col = 0;
            const SchNode& n = v.sch->nodes[static_cast<size_t>(v.lit)];
            if (!netlist_src(n.src, &file, &line, &col)) {
                status_.notify("No source place for it in the netlist", 1);
                return true;
            }
            file = src_path(v, file);
            if (const NlModule* m = shown_module(v)) hdl_go_name(source_module(m->name), n.name, file, line, col);
            else hdl_go(file, line, col);
            return true;
        }
        return true;
    }
    if (!v.sch && (k.key == SDLK_H || k.key == SDLK_J || k.key == SDLK_K || k.key == SDLK_L) && !shift) return true;  // (nothing drawn: yosys could not make it, or it is still being made)
    switch (k.key) {
        case SDLK_H: if (shift) return false; relight(schematic_step(*v.sch, v.lit, -1, 0)); return true;
        case SDLK_L: if (shift) return false; relight(schematic_step(*v.sch, v.lit, 1, 0)); return true;
        case SDLK_J: if (shift) return false; relight(schematic_step(*v.sch, v.lit, 0, 1)); return true;
        case SDLK_K: if (shift) return false; relight(schematic_step(*v.sch, v.lit, 0, -1)); return true;
        case SDLK_G:
            if (shift) return false;
            v.g = true;
            return true;
        case SDLK_RETURN: case SDLK_KP_ENTER: {
            if (!v.sch || v.lit < 0) return true;
            const SchNode& n = v.sch->nodes[static_cast<size_t>(v.lit)];
            if (n.kind != SchNode::kSub) {
                status_.notify("Not a submodule", 1);
                return true;
            }
            into(n.type);
            return true;
        }
        case SDLK_BACKSPACE:
            if (v.stack.size() <= 1) return true;
            v.stack.pop_back();
            v.lit = -1;
            if (v.gate) v.root_names.clear(), v.depth = 2, schematic_cone(v, true);
            if (const NlModule* m = shown_module(v)) d->title = title_of(v) + m->shown;
            ++schui_->busy;
            schematic_paint(d->id, v, true);
            return true;
        case SDLK_R:
            if (shift) return false;
            status_.notify("The netlist is made again when the schematic is shown again (Show the schematic)", 0);
            return true;
        case SDLK_V: {  // the gate view, a cone back from what is chosen; or back to the RTL view
            if (shift || v.making) return !shift;
            if (v.gate) {
                v.gate = false;
                v.lit = -1;
                if (const NlModule* m = shown_module(v)) d->title = title_of(v) + m->shown;
                ++schui_->busy;
                schematic_paint(d->id, v, true);
                return true;
            }
            v.root_names.clear();
            v.depth = 2;
            if (v.sch && v.lit >= 0)
                if (const NlModule* m = shown_module(v)) {
                    const SchNode& n = v.sch->nodes[static_cast<size_t>(v.lit)];
                    if (n.sym == SchNode::kPort) {
                        v.root_names.push_back(n.name);
                    } else if (n.index >= 0 && static_cast<size_t>(n.index) < m->cells.size()) {
                        for (const NlConn& c : m->cells[static_cast<size_t>(n.index)].conns)
                            if (c.dir == NlDir::kOut && !c.bits.empty())
                                if (const NlNet* net = m->net_of(c.bits[0]); net && !net->hidden) v.root_names.push_back(net->name);
                    }
                }
            if (!v.gate_nl) {
                v.making = true;
                v.message = "Making the gate netlist with yosys\xE2\x80\xA6";
                status_.notify(v.message, 0);
                schematic_make(d->id, v, 2);
                return true;
            }
            v.gate = true;
            v.lit = -1;
            schematic_cone(v, true);
            if (const NlModule* m = shown_module(v)) d->title = title_of(v) + m->shown;
            ++schui_->busy;
            schematic_paint(d->id, v, true);
            return true;
        }
        case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS:  // (the gate view: its cone one level deeper)
            if (!v.gate || (k.key == SDLK_EQUALS && !shift)) return false;
            ++v.depth;
            schematic_cone(v, true);
            ++schui_->busy;
            schematic_paint(d->id, v, true);
            return true;
        case SDLK_PERIOD: case SDLK_GREATER: {  // (the gate view: what drives the chosen cell's inputs, added)
            if (!v.gate || (k.key == SDLK_PERIOD && !shift)) return false;
            const NlModule* m = shown_module(v);
            if (!m || !v.sch || v.lit < 0) return true;
            const SchNode& n = v.sch->nodes[static_cast<size_t>(v.lit)];
            if (n.sym == SchNode::kPort || n.index < 0) return true;
            const size_t before = static_cast<size_t>(std::ranges::count(v.cone, true));
            schematic_cone_behind(*m, static_cast<size_t>(n.index), &v.cone);
            if (static_cast<size_t>(std::ranges::count(v.cone, true)) == before) {
                status_.notify("Nothing more drives it in this module", 0);
                return true;
            }
            v.lit = -1;
            ++schui_->busy;
            schematic_paint(d->id, v, true);
            return true;
        }
        default: break;
    }
    return false;
}

void HdlFeature::schematic_here() {
    std::string module, name;
    if (hdl_name_here(&module, &name, true)) schematic_open(false, {}, module.substr(module.starts_with('\\') ? 1 : 0), name);
}

void HdlFeature::schematic_cone(SchView& v, bool fresh) {
    const NlModule* m = shown_module(v);
    if (!m || !v.gate) return;
    if (!fresh && v.cone.size() == m->cells.size()) return;
    v.roots.clear();
    for (const std::string& name : v.root_names) {
        const auto port = std::ranges::find_if(m->ports, [&](const NlPort& p) { return p.name == name; });
        if (port != m->ports.end()) {
            v.roots.insert(v.roots.end(), port->bits.begin(), port->bits.end());
            continue;
        }
        for (const NlNet& net : m->nets)
            if (net.name == name) {
                v.roots.insert(v.roots.end(), net.bits.begin(), net.bits.end());
                break;
            }
    }
    if (v.roots.empty()) {  // (none of those in the gates: back from the module's outputs)
        v.root_names.clear();
        for (const NlPort& p : m->ports)
            if (p.dir != NlDir::kIn) v.roots.insert(v.roots.end(), p.bits.begin(), p.bits.end());
    }
    v.cone = ::blit::schematic_cone(*m, v.roots, v.depth);
    if (std::ranges::none_of(v.cone, [](bool b) { return b; }) && !v.root_names.empty()) {  // (an input chosen: no cell drives it)
        v.root_names.clear();
        schematic_cone(v, true);
    }
}

bool HdlFeature::state_machine_shown(const Doc& d, std::string* name, std::string* mermaid) const {
    if (!d.sch || !d.sch->fsm_mode || d.sch->fsm < 0) return false;
    const Fsm& f = d.sch->fsms[static_cast<size_t>(d.sch->fsm)];
    *name = f.module.empty() ? f.signal : f.module + "." + f.signal;
    *mermaid = fsm_mermaid(f, -1, "", "");
    return true;
}

bool HdlFeature::schematic_idle() const { return !schui_ || schui_->busy == 0; }

std::string HdlFeature::schematic_dump() {
    Doc* d = docs_.front_doc();
    if (!d || !d->sch) return "no schematic";
    SchView& v = *d->sch;
    if (v.fsm_mode) {
        if (v.fsm < 0) return "fsm: " + (v.message.empty() ? std::string("none yet") : v.message);
        const Fsm& f = v.fsms[static_cast<size_t>(v.fsm)];
        return "fsm " + f.signal + " of " + std::to_string(v.fsms.size()) + " | state " + (v.state >= 0 ? f.states[static_cast<size_t>(v.state)].name : std::string("none")) + "\n" +
               fsm_mermaid(f, -1, "", "");
    }
    if (!v.sch) return "schematic: " + (v.message.empty() ? std::string("none yet") : v.message);
    std::string out = ::blit::schematic_dump(*v.sch);
    out += "\nlit " + (v.lit < 0 ? std::string("none") : (v.sch->nodes[static_cast<size_t>(v.lit)].name.empty() ? v.sch->nodes[static_cast<size_t>(v.lit)].label : v.sch->nodes[static_cast<size_t>(v.lit)].name));
    out += " | stack " + std::to_string(v.stack.size()) + (v.gate ? " | gates" : "") + (v.message.empty() ? "" : " | " + v.message);
    return out;
}

}  // namespace blit
