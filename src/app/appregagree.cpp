// Whether a project's register maps, its RTL and its firmware say the same
// of its registers (docs/hdl.md, "Maps, RTL and firmware that disagree";
// regagree.hpp does the comparing, on a worker): what differs in Problems,
// under "Registers", with a note at the map's line, and a report of all of
// it, with what could not be checked and why. Asked for by the command; then,
// and in a design with register maps of its own, made again as a source, a
// header or a map is saved. (A chip vendor's SVD is not a design's own map,
// unless .blit/registers.json names it: with nothing but that, only the
// command compares the firmware with it.)
#include <algorithm>
#include <map>
#include <set>

#include "appbusregs.hpp"
#include "buildscan.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "regagree.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr size_t kMostText = 64u << 20;  // of a side read, and of one file of it
constexpr size_t kMostFile = 4u << 20;
constexpr std::initializer_list<std::string_view> kRtlEnds = {".v", ".sv", ".vhd", ".vhdl"};
constexpr std::initializer_list<std::string_view> kRtlHeaderEnds = {".vh", ".svh"};
constexpr std::initializer_list<std::string_view> kFirmwareEnds = {".c", ".h", ".cc", ".cpp", ".cxx", ".hpp", ".hh", ".rs"};

bool ends_in(std::string_view path, std::initializer_list<std::string_view> ends) {
    return std::ranges::any_of(ends, [&](std::string_view e) { return path.ends_with(e); });
}
bool is_config(std::string_view path) { return path.ends_with("/.blit/registers.json"); }

// One side as last compared: what it was made of, so that it is made again
// only when that has changed.
struct AgreeSide {
    std::shared_ptr<const RegSpace> of;
    std::vector<std::pair<std::string, size_t>> files;  // each with its text's hash
    std::shared_ptr<const RegSide> side;                // (null: the project has none)
    size_t left_out = 0;                                // files, past kMostText
};

std::string in_root(const std::string& root, const std::string& path) { return path.starts_with(root + "/") ? path.substr(root.size() + 1) : path; }

std::string counts(const char* name, const RegSide& s) {
    const RegCounts c = reg_counts(s);
    return std::string(name) + ": " + std::to_string(c.differ) + (c.differ == 1 ? " differs, " : " differ, ") + std::to_string(c.agree) + (c.agree == 1 ? " agrees, " : " agree, ") + std::to_string(c.unread) + " not checked";
}

}  // namespace

struct BusRegsFeature::AgreeUi {
    std::string root;
    AgreeSide rtl, firmware;
    u64 problems_id = 0;
    bool asked = false;   // by the command, here: kept up from then on
    bool looked = false;  // (whether the design has maps of its own is known)
    bool own = false;     // and it has
    bool busy = false, again = false, report = false;
};

bool BusRegsFeature::agree_busy() const { return agree_ && agree_->busy; }

// "Check the registers against the RTL and the firmware"
void BusRegsFeature::agree() {
    if (workspace_.build_root().empty()) return status_.notify("Open the project's folder first", 1);
    agree_look(true);
}

void BusRegsFeature::agree_file(const std::string& path, bool saved) {
    const std::string full = full_path(path), root = workspace_.build_root();
    const bool map = ends_in(full, kRegFileEnds) || is_config(full), rtl = ends_in(full, kRtlEnds) || ends_in(full, kRtlHeaderEnds);
    if (!workspace_.config().hdl_checks || !workspace_.open_folder() || root.empty() || !full.starts_with(root + "/") || !(map || rtl || (saved && ends_in(full, kFirmwareEnds)))) return;
    const bool known = agree_ && agree_->root == root;
    if (is_remote(root) && !(known && agree_->asked)) return;  // (another machine's is read only when asked for)
    if (known && agree_->looked && (!saved || !(map || agree_->own || agree_->asked))) return;
    agree_look(false);
}

void BusRegsFeature::agree_look(bool report) {
    if (!agree_) agree_ = std::make_shared<AgreeUi>();
    AgreeUi& u = *agree_;
    const std::string root = workspace_.build_root();
    if (root != u.root) {
        if (u.problems_id) build_.forget_problems(u.problems_id);
        const bool busy = u.busy;  // (what is under way ends for nothing, then this is looked at)
        const u64 id = u.problems_id;
        u = AgreeUi{};
        u.root = root, u.busy = busy, u.problems_id = id;
    }
    u.report |= report, u.asked |= report;
    if (u.busy) return void(u.again = true);
    u.busy = true;
    if (report) status_.notify("Checking the registers\xE2\x80\xA6");
    look([this, root] {
        AgreeUi& v = *agree_;
        const auto over = [this] {
            agree_->busy = false;
            if (std::exchange(agree_->again, false)) agree_look(false);
        };
        const Maps m = maps();
        if (v.root != root || m.root != root) return over();
        v.looked = true;
        v.own = m.space && std::ranges::any_of(m.files, [&](const std::string& f) {
            return !f.ends_with(".svd") || std::ranges::any_of(m.space->config().maps, [&](const RegMapUse& use) { return f == use.file || f.ends_with("/" + use.file); });
        });
        if (!m.space || m.space->empty() || !(v.own || v.asked)) {
            if (v.problems_id) build_.forget_problems(v.problems_id);
            v.rtl = v.firmware = {};
            if (std::exchange(v.report, false)) status_.notify(kNoRegisterMaps, 1);
            return over();
        }
        // The design's sources: those of its file list, else every one in the project.
        std::vector<std::string> listed, incdirs;
        std::string defines;
        if (const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list(); fl && !fl->files.empty()) {
            listed = fl->files, incdirs = fl->incdirs;
            for (std::string d : fl->defines) {
                if (const size_t eq = d.find('='); eq != std::string::npos) d[eq] = ' ';
                defines += "`define " + d + "\n";
            }
        }
        std::map<std::string, std::string> unsaved;
        for (const Doc* d : docs_.open_docs())
            if (!d->ed.path.empty() && d->ed.modified() && d->ed.buf.size() < kMostFile) unsaved[full_path(d->ed.path)] = d->ed.buf.text(0, d->ed.buf.size());
        tasks_.job([this, root, space = m.space, listed = std::move(listed), incdirs = std::move(incdirs), defines = std::move(defines), unsaved = std::move(unsaved), was_rtl = v.rtl,
                    was_firmware = v.firmware, over](std::stop_token stop) mutable -> std::function<void()> {
            const auto stopped = [&] { return stop.stop_requested(); };
            const auto read = [&](const std::vector<std::string>& paths, AgreeSide* side) {
                std::vector<std::pair<std::string, std::string>> texts;
                size_t bytes = 0;
                for (const std::string& p : paths) {
                    if (stopped()) break;
                    std::string t;
                    if (const auto it = unsaved.find(p); it != unsaved.end()) t = it->second;
                    else if (!fs_read(p, &t, kMostFile)) continue;
                    if (bytes += t.size(); bytes > kMostText) {
                        ++side->left_out;
                        continue;
                    }
                    side->files.push_back({p, std::hash<std::string>{}(t)});
                    texts.push_back({p, std::move(t)});
                }
                return texts;
            };
            const auto text_of = [&](const std::string& p) {
                std::string t;
                fs_read(p, &t, 32u << 20);
                return t;
            };
            AgreeSide rtl, firmware;
            rtl.of = firmware.of = space;
            // (The headers, of `define`s, whether or not a list names their folders.)
            const bool any_rtl = !listed.empty() || !(listed = register_files(root, kRtlEnds)).empty();
            if (any_rtl) {
                std::set<std::string> have(listed.begin(), listed.end());
                std::vector<std::string> headers = register_files(root, kRtlHeaderEnds);
                for (const std::string& d : incdirs)
                    if (!is_remote(d) && !d.starts_with(root + "/")) headers.append_range(files_under(d, kRtlHeaderEnds, 1, 1000));
                for (std::string& h : headers)
                    if (have.insert(h).second) listed.push_back(std::move(h));
                std::vector<std::pair<std::string, std::string>> texts = read(listed, &rtl);
                if (!defines.empty()) {
                    rtl.files.push_back({"", std::hash<std::string>{}(defines)});
                    texts.insert(texts.begin(), {"", std::move(defines)});
                }
                if (was_rtl.of == space && was_rtl.files == rtl.files) {
                    rtl = std::move(was_rtl);
                } else {
                    RegSide s = regs_in_rtl(*space, std::move(texts), stopped);
                    reg_map_lines(*space, text_of, &s);
                    rtl.side = std::make_shared<const RegSide>(std::move(s));
                }
            }
            std::vector<RegText> code;
            for (auto& [p, t] : read(register_files(root, kFirmwareEnds), &firmware)) code.push_back({p, std::move(t), p.ends_with(".rs") ? "rust" : "c"});
            if (was_firmware.of == space && was_firmware.files == firmware.files) {
                firmware = std::move(was_firmware);
            } else if (!code.empty()) {
                RegSide s = regs_in_firmware(*space, code, stopped);
                reg_map_lines(*space, text_of, &s);
                firmware.side = std::make_shared<const RegSide>(std::move(s));
            }
            if (stopped()) return [] {};
            return [this, root, over, rtl = std::move(rtl), firmware = std::move(firmware)]() mutable {
                AgreeUi& w = *agree_;
                if (w.root != root) return over();
                w.rtl = std::move(rtl), w.firmware = std::move(firmware);
                agree_problems();
                const bool asked = std::exchange(w.report, false);
                if (agree_report(asked) && asked) {
                    std::string said;
                    if (w.rtl.side) said = counts("RTL", *w.rtl.side) + (w.firmware.side ? "; " : "");
                    if (w.firmware.side) said += counts("Firmware", *w.firmware.side);
                    status_.notify(said.empty() ? "The project has no RTL and no firmware to hold its register maps against" : said, said.empty() ? 1 : 0);
                }
                over();
            };
        });
    });
}

// What differs, in Problems: where the RTL or the firmware has it, with a
// note where the map does.
void BusRegsFeature::agree_problems() {
    AgreeUi& u = *agree_;
    if (!u.problems_id) u.problems_id = layout_.new_id();
    build_.forget_problems(u.problems_id);
    std::vector<BuildProblem> out;
    for (const AgreeSide* s : {&u.rtl, &u.firmware}) {
        if (!s->side) continue;
        for (const RegDiffer& d : s->side->differ) {
            BuildProblem b;
            const bool there = !d.at.file.empty();
            const HdlPlace& at = there ? d.at : d.map;
            b.path = at.file, b.line = std::max(1u, at.line), b.col = at.col, b.severity = 2, b.message = d.message, b.code = "registers";
            if (there && !d.map.file.empty()) b.notes.push_back({d.map.file, std::max(1u, d.map.line), d.map.col, d.reg + " in the register map"});
            out.push_back(std::move(b));
        }
    }
    if (!out.empty()) build_.build_crashes(u.problems_id, "Registers", std::move(out));
}

// The report written, and shown (not `open`: only where a tab has it, read
// again there).
bool BusRegsFeature::agree_report(bool open) {
    AgreeUi& u = *agree_;
    const std::string dir = project_state(u.root, "hdl"), path = dir + "/registers.md";
    if (!open && std::ranges::none_of(docs_.open_docs(), [&](const Doc* d) { return d->ed.path == path; })) return false;
    const std::shared_ptr<const RegSpace> space = maps().space;
    if (!space) return false;
    std::string md = reg_agreement_page(
        *space, u.rtl.side.get(), u.firmware.side.get(), [&](const std::string& p) { return in_root(u.root, p); },
        [](const HdlPlace& at) { return at.file + (at.line ? "#L" + std::to_string(at.line) : ""); });
    if (const size_t n = u.rtl.left_out + u.firmware.left_out) md += "\n" + std::to_string(n) + (n == 1 ? " file was" : " files were") + " not read: blit reads the first 64 MB of the RTL, and of the firmware.\n";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify("Could not make " + dir + ": " + err, 1), false;
    if (!fs_write(path, md, &err)) return status_.notify("Could not write " + path + ": " + err, 1), false;
    if (open) return panels_.open_report(path, &md);
    panels_.report_written(path, md);
    return true;
}

}  // namespace blit
