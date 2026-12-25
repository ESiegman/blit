// The design's clock domains, read from its sources as they are now
// (cdcsource.hpp, on a worker; no synthesis and no vendor's tool):
//   - its unsafe clock and reset crossings, under "Clock domains" in the
//     Problems tab, looked for again as a source is opened or saved; those
//     the project accepts (.blit/cdc-waivers.txt, cdcwaive.hpp) left out,
//     and a line there that waives nothing said;
//   - "Waive the clock-domain problem…": the one picked in Problems, or on
//     the cursor's line, written there with the reason asked for;
//   - each signal's width and domain after the line that declares it,
//     quietly, following what is typed;
//   - "Show the clock domains and their crossings" (cdc.hpp): a report of
//     the design as yosys elaborates it, or of the sources where yosys is
//     not there, with what is waived and why.
#include <algorithm>
#include <map>
#include <memory>
#include <set>

#include "apphdl.hpp"
#include "buildscan.hpp"
#include "cdc.hpp"
#include "cdcsource.hpp"
#include "cdcwaive.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "remote.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u64 kPauseNs = 400'000'000;    // typing let be this long before the design is read again
constexpr u64 kAgainNs = 1'000'000'000;  // and the other files looked at no more often than this

// A source as last read, and what it was read from.
struct ReadSource {
    std::shared_ptr<const HdlFileIndex> part;
    std::string text;  // (VHDL's: read again as the design's entities change)
    std::shared_ptr<const RtlFile> rtl;
};

std::string md_esc(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '*' || c == '_' || c == '[' || c == ']' || c == '<' || c == '`') out += '\\';
        out += c;
    }
    return out;
}

struct SignalNote {
    std::string name, text;
};

}  // namespace

struct HdlFeature::HdlCdcUi {
    std::map<std::string, ReadSource> sources;
    std::shared_ptr<const HdlIndex> ix;  // what `now` is of
    std::shared_ptr<const CdcSources> now;
    std::map<std::string, std::map<u32, std::vector<SignalNote>>> notes;  // by file and line (from 1)
    u64 made = 0;        // how many times it has been read
    bool busy = false, again = false;
    bool problems = false;  // they are to be said once it is read
    std::vector<std::function<void()>> then;
    u64 problems_id = 0, waivers_id = 0;
    std::vector<CdcFound> said;  // the problems in the list, in its order
    std::vector<BuildProblem> said_as;
    // When the design was last looked at, and the tab in front then.
    u64 looked_ns = 0, looked_doc = 0, looked_rev = 0;
    struct Drawn {
        u64 doc = 0;
        u64 key[5] = {};
        std::vector<std::pair<u64, std::vector<u32>>> lines;
        std::vector<std::string> texts;
    };
    Drawn drawn[kMaxViews];  // (each split's own, as the frame points into them: one file can be in two, each at other lines)
    std::vector<GridNote> view_notes[kMaxViews];
};

namespace {

bool hdl_doc(const Doc* d) {
    if (!d || d->loading || d->wave || d->sch) return false;
    return hdl_source_name(d->ed.path);
}

bool has_word(std::string_view line, std::string_view word, bool any_case) {
    auto same = [&](char a, char b) { return a == b || (any_case && std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b))); };
    auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; };
    for (size_t i = 0; i + word.size() <= line.size(); ++i)
        if (std::equal(word.begin(), word.end(), line.begin() + static_cast<std::ptrdiff_t>(i), same) && (i == 0 || !part(line[i - 1])) && (i + word.size() == line.size() || !part(line[i + word.size()]))) return true;
    return false;
}

// What is said after a line: of one signal, or of several that are alike,
// "8 bits, clk_a"; of others each by its name.
std::string line_text(std::vector<SignalNote> v) {
    std::vector<std::pair<std::string, std::string>> by;  // the text, its names
    for (const SignalNote& n : v) {
        const auto it = std::ranges::find(by, n.text, &std::pair<std::string, std::string>::first);
        if (it == by.end()) by.push_back({n.text, n.name});
        else it->second += ", " + n.name;
    }
    if (by.size() == 1) return by[0].first;
    std::string out;
    for (const auto& [text, names] : by) out += (out.empty() ? "" : "; ") + names + ": " + text;
    return out;
}

}  // namespace

// Where the project keeps what it accepts ("": no folder of this machine's).
std::string HdlFeature::cdc_waivers_path() {
    const std::string* open = workspace_.open_folder();
    const std::string root = open ? *open : workspace_.build_root();
    return root.empty() || is_remote(root) ? std::string() : root + "/.blit/cdc-waivers.txt";
}

// The design read again where it has changed; its problems said (`problems`)
// and `then` run, once it is read.
void HdlFeature::cdc_look(bool problems, std::function<void()> then) {
    if (!cdc_) cdc_ = std::make_shared<HdlCdcUi>();
    HdlCdcUi& u = *cdc_;
    u.problems |= problems;
    if (then) u.then.push_back(std::move(then));
    if (u.busy) {
        u.again = true;
        return;
    }
    u.looked_ns = now_ns();
    if (const Doc* d = docs_.front_doc()) u.looked_doc = d->id, u.looked_rev = d->ed.revision();
    if (!docs_.front_doc()) return cdc_ready();
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (hdl_index_coming()) return;  // (a large design's: looked at again once it has come, cdc_marks)
    if (!ix) u.ix = nullptr, u.now = nullptr, u.notes.clear(), ++u.made;
    if (ix == u.ix) return cdc_ready();
    struct Input {
        std::string path;
        std::shared_ptr<const HdlFileIndex> part;
        std::string text;
        bool have = false;
    };
    std::vector<Input> in;
    std::set<std::string> open;
    for (const Doc* d : docs_.open_docs()) open.insert(d->ed.path);
    for (auto& [path, part] : hdl_design_files()) {
        const auto had = u.sources.find(path);
        Input x{path, part, {}, false};
        const bool same = part && had != u.sources.end() && had->second.part == part;
        if (!same && (!part || open.contains(path))) x.have = hdl_text(path, &x.text);  // (the rest read on the worker)
        in.push_back(std::move(x));
    }
    u.busy = true;
    tasks_.job([this, ix, in = std::move(in), had = u.sources](std::stop_token stop) mutable -> std::function<void()> {
        std::map<std::string, ReadSource> sources;
        std::vector<CdcSourceFile> files;
        for (Input& x : in) {
            if (stop.stop_requested()) return [] {};
            ReadSource s;
            const bool vhdl = vhdl_source_name(x.path);
            const auto was = had.find(x.path);
            if (x.part && was != had.end() && was->second.part == x.part) {
                s = was->second;
                if (vhdl) s.rtl = std::make_shared<const RtlFile>(rtl_read_vhdl(s.text, ix.get()));
            } else {
                s.part = x.part;
                if (!x.have && !fs_read(x.path, &x.text, 16u << 20)) continue;
                s.rtl = std::make_shared<const RtlFile>(vhdl ? rtl_read_vhdl(x.text, ix.get()) : rtl_read_verilog(x.text));
                if (vhdl) s.text = std::move(x.text);
            }
            files.push_back({x.path, s.rtl});
            sources.emplace(x.path, std::move(s));
        }
        auto now = std::make_shared<const CdcSources>(cdc_sources(*ix, files, stop));
        std::map<std::string, std::map<u32, std::vector<SignalNote>>> notes;
        for (const auto& [module, signals] : now->signals) {
            const auto m = ix->modules.find(module);
            if (m == ix->modules.end()) continue;
            std::vector<std::pair<HdlPlace, SignalNote>> at;
            for (const auto& [name, s] : signals)
                if (const auto p = m->second.signals.find(name); p != m->second.signals.end())
                    at.push_back({p->second, {name, s.width + (s.width.empty() || s.domain.empty() ? "" : ", ") + s.domain}});
            std::ranges::sort(at, [](const auto& a, const auto& b) { return a.first.col < b.first.col; });
            for (auto& [p, n] : at) notes[p.file][p.line].push_back(std::move(n));
        }
        return [this, ix, now, sources = std::move(sources), notes = std::move(notes)]() mutable {
            HdlCdcUi& to = *cdc_;
            to.sources = std::move(sources), to.notes = std::move(notes);
            to.ix = ix, to.now = now, ++to.made;
            to.busy = false;
            if (std::exchange(to.again, false)) return cdc_look(false, {});
            cdc_ready();
        };
    });
}

// The design is read: its problems said, what waited for it run.
void HdlFeature::cdc_ready() {
    HdlCdcUi& u = *cdc_;
    if (std::exchange(u.problems, false)) cdc_problems();
    for (const std::function<void()>& f : std::exchange(u.then, {})) f();
    status_.redraw();
}

void HdlFeature::cdc_problems() {
    HdlCdcUi& u = *cdc_;
    if (!u.problems_id) u.problems_id = layout_.new_id(), u.waivers_id = layout_.new_id();
    build_.forget_problems(u.problems_id);
    build_.forget_problems(u.waivers_id);
    u.said.clear(), u.said_as.clear();
    if (!u.now || !workspace_.config().hdl_checks) return;
    const std::string path = cdc_waivers_path();
    const CdcWaivers waivers = cdc_waivers_now();
    std::set<u32> used;
    for (const CdcFound& f : u.now->found) {
        if (const CdcWaiver* w = waivers.find(f.reset, f.from, f.to)) {
            if (f.flagged) used.insert(w->line);
            continue;
        }
        if (!f.flagged) continue;
        BuildProblem b;
        b.path = f.at.file, b.line = f.at.line, b.col = f.at.col, b.severity = 2, b.message = f.message, b.code = "cdc";
        u.said.push_back(f);
        u.said_as.push_back(std::move(b));
    }
    if (!u.said_as.empty()) build_.build_crashes(u.problems_id, "Clock domains", u.said_as);
    // The waivers' own: a line that is none, and one of this design's modules that waives nothing (any more).
    std::vector<BuildProblem> wrong;
    auto say = [&](u32 line, u8 severity, std::string message) {
        BuildProblem b;
        b.path = path, b.line = line, b.col = 1, b.severity = severity, b.message = std::move(message), b.code = "cdc";
        wrong.push_back(std::move(b));
    };
    for (const auto& [line, why] : waivers.wrong) say(line, 2, why);
    auto here = [&](const std::string& name) { return u.ix && u.ix->modules.contains(name.substr(0, name.find('.'))); };
    for (const CdcWaiver& w : waivers.list)
        if (!used.contains(w.line) && !u.now->cut && here(w.from) && (w.reset || here(w.to))) say(w.line, 3, "This waives nothing: the design has no such problem now");
    std::ranges::sort(wrong, {}, &BuildProblem::line);
    if (!wrong.empty()) build_.build_crashes(u.waivers_id, "Clock-domain waivers", std::move(wrong));
}

CdcWaivers HdlFeature::cdc_waivers_now() {
    std::string text;
    if (const std::string path = cdc_waivers_path(); !path.empty()) fs_read(path, &text, 1u << 20);
    return cdc_waivers(text);
}

// "Waive the clock-domain problem…"
void HdlFeature::hdl_cdc_waive() {
    const std::vector<BuildProblem>& all = build_.build_problems();
    auto ours = [&](const BuildProblem& p) -> const CdcFound* {
        if (!cdc_) return nullptr;
        for (size_t i = 0; i < cdc_->said_as.size(); ++i) {
            const BuildProblem& q = cdc_->said_as[i];
            if (p.code == q.code && p.path == q.path && p.line == q.line && p.message == q.message) return &cdc_->said[i];
        }
        return nullptr;
    };
    // The one picked in Problems while its keys are there; else the cursor's
    // line's (the picked one, where it has several); else the picked one.
    const size_t i = panels_.panel_problem();
    const CdcFound* const picked = i < all.size() ? ours(all[i]) : nullptr;
    const CdcFound* f = panels_.panel_has_keyboard() ? picked : nullptr;
    if (!f && docs_.front_doc()) {
        const std::string path = full_path(docs_.front_doc()->ed.path);
        const u32 line = static_cast<u32>(docs_.front_cursor_line()) + 1;
        for (const BuildProblem& p : all)
            if (p.path == path && p.line == line)
                if (const CdcFound* x = ours(p); x && (!f || x == picked)) f = x;
    }
    if (!f) f = picked;
    if (!f) return status_.notify("No clock-domain problem here: pick one in Problems, or put the cursor on its line", 1);
    const std::string path = cdc_waivers_path();
    if (path.empty()) return status_.notify("Waivers are kept in the project's folder: open one on this machine", 1);
    const std::string what = f->reset ? f->from + " in " + f->to : f->from + " \xE2\x86\x92 " + f->to;
    auto last = [](const std::string& name) { return name.substr(name.rfind('.') + 1); };  // (its name alone: the box is narrow)
    status_.ask("Why is " + last(f->from) + (f->reset ? " in " + f->to : " \xE2\x86\x92 " + last(f->to)) + " safe?", "", [this, path, what, w = CdcWaiver{f->reset, f->from, f->to, {}, 0}](const std::string& reason) mutable {
        if (reason.find_first_not_of(" \t") == std::string::npos) return status_.notify("Not waived: a waiver needs its reason", 1);
        w.reason = reason.substr(reason.find_first_not_of(" \t"));
        std::string had, err;
        fs_read(path, &had, 1u << 20);
        if (!fs_mkdirs(path.substr(0, path.rfind('/')), &err) || !fs_write(path, cdc_waiver_added(had, w), &err)) return status_.notify("Could not write " + path + ": " + err, 1);
        cdc_look(true, {});
        status_.notify("Waived: " + what + " (.blit/cdc-waivers.txt)");
    });
}

// ------------------------------------------------------------ after the lines

// Until the design is to be read again for what was typed (-1: it is not).
int HdlFeature::cdc_wait_ms() {
    if (!workspace_.config().hdl_signal_notes || !cdc_ || cdc_->busy) return -1;
    const Doc* d = docs_.front_doc();
    if (!hdl_doc(d) || is_remote(d->ed.path) || (cdc_->looked_doc == d->id && cdc_->looked_rev == d->ed.revision())) return -1;
    const u64 now = now_ns(), due = cdc_->looked_ns + kPauseNs;
    return now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1;
}

void HdlFeature::cdc_marks(FrameDesc& fd, Font& font) {
    if (cdc_ && !cdc_->busy && (cdc_->problems || !cdc_->then.empty()) && !hdl_index_coming()) cdc_look(false, {});  // (what waited for a large design's index)
    if (!workspace_.config().hdl_signal_notes) return;
    bool looked = false;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!hdl_doc(d)) continue;
        if (!looked && !is_remote(d->ed.path)) {  // (another machine's design: read as its files are opened and saved)
            looked = true;
            const Doc* front = docs_.front_doc();
            const u64 since = cdc_ ? now_ns() - cdc_->looked_ns : ~0ull;
            const bool typed = cdc_ && front && (cdc_->looked_doc != front->id || cdc_->looked_rev != front->ed.revision());
            if (since > kAgainNs || (typed && since > kPauseNs)) cdc_look(false, {});
        }
        if (!cdc_ || !cdc_->now) continue;
        const std::string path = full_path(d->ed.path);
        const auto notes = cdc_->notes.find(path);
        if (notes == cdc_->notes.end()) continue;
        HdlCdcUi::Drawn& dr = cdc_->drawn[vi];
        if (dr.doc != d->id) dr = {}, dr.doc = d->id;
        const u64 key[5] = {cdc_->made, d->ed.revision(), g.top_line, g.bottom(), font.generation()};
        const Buffer& buf = d->ed.buf;
        if (!std::equal(std::begin(key), std::end(key), std::begin(dr.key))) {
            std::copy(std::begin(key), std::end(key), std::begin(dr.key));
            dr.lines.clear(), dr.texts.clear();
            const bool vhdl = vhdl_source_name(path);
            for (auto it = notes->second.lower_bound(static_cast<u32>(g.top_line + 1)); it != notes->second.end() && it->first <= g.bottom() && it->first <= buf.line_count(); ++it) {
                const u64 l = it->first - 1, start = buf.line_start(l);
                const std::string text = buf.text(start, d->ed.line_end(l) - start);
                std::vector<SignalNote> there;  // (typed in since: only what the line still names)
                for (const SignalNote& n : it->second)
                    if (has_word(text, n.name, vhdl)) there.push_back(n);
                if (there.empty()) continue;
                std::string said = line_text(std::move(there));
                TextBox box;
                box.resize(std::min<u32>(width_of(said), 120), 1);
                box.put(font, 0, 0, said, kInkMuted);
                dr.lines.push_back({l, std::move(box.cells)});
                dr.texts.push_back(std::to_string(l + 1) + ": " + said);
            }
        }
        if (dr.lines.empty()) continue;
        std::vector<GridNote>& out = cdc_->view_notes[vi];
        out.assign(g.notes.begin(), g.notes.end());
        const size_t had = out.size();
        for (const auto& [l, cells] : dr.lines) {
            if (l < g.top_line || l >= g.bottom() || l >= buf.line_count()) continue;
            bool taken = false;
            for (size_t k = 0; k < had && !taken; ++k) taken = out[k].line == l;
            if (taken) continue;
            const u64 start = buf.line_start(l), end = d->ed.line_end(l);
            out.push_back({l, d->ed.col_between(start, end) + 3, cells.data(), static_cast<u32>(cells.size())});
        }
        g.notes = out;
    }
}

// (The tests: what is after the lines of the file in front, as last drawn.)
std::string HdlFeature::cdc_marks_dump() {
    if (!cdc_ || !docs_.front_doc()) return "none";
    const auto it = std::ranges::find_if(cdc_->drawn, [id = docs_.front_doc()->id](const HdlCdcUi::Drawn& x) { return x.doc == id && !x.texts.empty(); });
    if (it == std::end(cdc_->drawn)) return "none";
    std::string out;
    for (const std::string& t : it->texts) out += (out.empty() ? "" : " | ") + t;
    return out;
}

HdlFeature::HdlRead HdlFeature::cdc_read() const {
    HdlRead out;
    if (!cdc_ || !cdc_->now) return out;
    out.ix = cdc_->ix, out.now = cdc_->now;
    for (const auto& [path, s] : cdc_->sources) out.files.push_back({path, s.rtl});
    return out;
}

bool HdlFeature::cdc_busy() const { return cdc_ && cdc_->busy; }

// ---------------------------------------------------------------- the report

// "Show the clock domains and their crossings"
void HdlFeature::hdl_cdc_show() {
    status_.notify("Reading the design\xE2\x80\xA6");
    cdc_look(false, [this] {
        auto report = std::make_shared<CdcReport>();
        hdl_flat_netlist([report](const Netlist& nl) { *report = cdc_report(nl); },
                         [this, report](std::shared_ptr<const Netlist> nl, const std::string& why, const std::string& root) {
                             status_.unnotify("Reading the design\xE2\x80\xA6");
                             if (!nl) report->why = why;
                             cdc_report_open(*report, nl.get(), root);
                         });
    });
}

void HdlFeature::cdc_report_open(const CdcReport& r, const Netlist* nl, const std::string& root) {
    const std::shared_ptr<const CdcSources> src = cdc_ ? cdc_->now : nullptr;
    const std::shared_ptr<const HdlIndex> ix = cdc_ ? cdc_->ix : nullptr;
    const bool deep = r.why.empty();
    if (!deep && (!src || src->clocks.empty())) return status_.notify("Clock domains: " + r.why, 1);
    const CdcWaivers waivers = cdc_waivers_now();
    auto link = [&](const std::string& file, u32 line) {
        if (file.empty()) return std::string();
        const std::string full = file.starts_with("/") ? file : root + "/" + file;
        std::string shown = full.starts_with(root + "/") ? full.substr(root.size() + 1) : full;
        return " [" + md_esc(shown) + ":" + std::to_string(line) + "](" + full + "#L" + std::to_string(line) + ")";
    };
    // (A name in the flattened design as a waiver has it: u_rx.meta is sync.meta.)
    std::string top;
    if (nl)
        for (const NlModule& m : nl->modules)
            if (m.top) top = m.name;
    auto of_module = [&](const std::string& name) {
        std::string signal;
        const HdlModule* m = ix ? hdl_path_signal(*ix, top + "." + name, &signal) : nullptr;
        return m ? m->name + "." + signal : name;
    };
    auto mark = [](bool flagged, const CdcWaiver* w) { return std::string(flagged && !w ? "\xE2\x9C\x97 " : "\xE2\x9C\x93 "); };
    auto waived = [](const CdcWaiver* w) { return w ? " Waived: " + md_esc(w->reason) + "." : std::string(); };
    size_t domains = 0, crossings = 0, flagged = 0;
    std::string md = "# Clock domains and their crossings\n\n";
    const std::string shapes = "Synchronizers are recognized by their shape: flip-flops in a row, the first fed straight from the other domain (one bit, or a bus that is Gray-coded), "
                               "or a bus taken in under an enable that comes through one. The rest are flagged.\n\n";
    if (deep) {
        domains = r.domains.size(), crossings = r.crossings.size();
        md += "From the design as yosys elaborates and flattens it: each flip-flop by its clock, and each one fed (through logic) from a flip-flop on another clock. " + shapes +
              "## Domains\n\n| Clock | Flip-flops | Registers |\n|---|---:|---|\n";
        for (const CdcDomain& d : r.domains) {
            std::string regs;
            for (const std::string& x : d.registers) regs += (regs.empty() ? "" : ", ") + md_esc(x);
            md += "| " + md_esc(d.clock) + " | " + std::to_string(d.flops) + " | " + regs + (d.registers.size() >= 6 ? ", \xE2\x80\xA6" : "") + " |\n";
        }
        md += "\n## Crossings\n\n";
        if (r.crossings.empty()) md += "None: no flip-flop is fed from another clock's.\n";
        for (const CdcCrossing& c : r.crossings) {
            const bool bad = c.kind == CdcCrossing::kNone;
            const CdcWaiver* w = bad ? waivers.find(false, of_module(c.from_reg), of_module(c.to_reg)) : nullptr;
            flagged += bad && !w;
            md += "- " + mark(bad, w) + md_esc(c.from_reg) + " (" + md_esc(c.from_domain) + ") \xE2\x86\x92 " + md_esc(c.to_reg) + " (" + md_esc(c.to_domain) + "), " +
                  std::to_string(c.bits) + (c.bits == 1 ? " bit: " : " bits: ") + md_esc(c.what) + "." + waived(w) + link(c.file, c.line) + "\n";
        }
        md += "\n## Resets\n\n";
        if (r.resets.empty()) md += "No asynchronous resets.\n";
        for (const CdcReset& x : r.resets) {
            std::string doms;
            for (const std::string& d : x.domains) doms += (doms.empty() ? "" : ", ") + md_esc(d);
            md += "- " + std::string(x.flagged ? "\xE2\x9C\x97 " : "\xE2\x9C\x93 ") + "**" + md_esc(x.net) + "**, used asynchronously in " + doms + ": " + md_esc(x.what) + ".\n";
        }
    } else {
        domains = src->clocks.size();
        md += "From the design's sources alone, as they are now, for yosys gave no netlist of it (" + md_esc(r.why) + "). " + shapes + "## Domains\n\n";
        for (const std::string& c : src->clocks) md += "- " + md_esc(c) + "\n";
        std::string resets;
        md += "\n## Crossings\n\n";
        for (const CdcFound& f : src->found) {
            const CdcWaiver* w = f.flagged ? waivers.find(f.reset, f.from, f.to) : nullptr;
            const std::string row = "- " + mark(f.flagged, w) + (f.reset ? "**" + md_esc(f.from) + "** in " + md_esc(f.to) : md_esc(f.from) + " (" + md_esc(f.from_clock) + ") \xE2\x86\x92 " + md_esc(f.to) + " (" + md_esc(f.to_clock) + ")") +
                                    ": " + md_esc(f.what) + "." + waived(w) + link(f.at.file, f.at.line) + "\n";
            if (f.reset) {
                resets += row;
                continue;
            }
            ++crossings, flagged += f.flagged && !w;
            md += row;
        }
        if (!crossings) md += "None: no register is fed from another clock's.\n";
        md += "\n## Resets\n\n" + (resets.empty() ? std::string("No asynchronous reset is let go into a clock it is not safe in.\n") : resets);
    }
    if (src) {
        std::string rows;
        for (const CdcFound& f : src->found)
            if (const CdcWaiver* w = f.flagged ? waivers.find(f.reset, f.from, f.to) : nullptr)
                rows += "- " + md_esc(f.from) + (f.reset ? " in " : " \xE2\x86\x92 ") + md_esc(f.to) + ", " + md_esc(f.what) + ". Waived: " + md_esc(w->reason) + "." + link(cdc_waivers_path(), w->line) + "\n";
        if (!rows.empty()) md += "\n## Waived\n\nProblems this project accepts, each with its reason:\n\n" + rows;
        if (src->cut) md += "\nThe design has more instances than the sources' check follows: the Problems tab has those of the first 4,000.\n";
    }
    const std::string dir = project_state(root, "hdl");
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify("Could not make " + dir + ": " + err, 1);
    const std::string path = dir + "/clock-domains.md";
    if (!fs_write(path, md, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
    if (!panels_.open_report(path, nullptr)) return;
    status_.notify(std::to_string(domains) + (domains == 1 ? " clock domain, " : " clock domains, ") + std::to_string(crossings) + (crossings == 1 ? " crossing" : " crossings") +
                   (flagged ? ", " + std::to_string(flagged) + " with no synchronizer recognized" : ""));
}

}  // namespace blit
