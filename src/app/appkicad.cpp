// "Show the schematic (KiCad)" and "Check the schematic against the CubeMX
// pins (KiCad)" (kicad.hpp): the project's root schematic (the .kicad_pro's,
// or the .kicad_sch in front), drawn by kicad-cli as SVG where KiCad is
// installed, its parts and nets on a page (kicad-cli's netlist, else read
// from the files here), and its MCU's pins checked against the .ioc.
#include "appkicad.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "ioc.hpp"
#include "kicad.hpp"

namespace blit {

namespace {

// kicad-cli on the PATH, in KiCad's Mac app, or in its Windows folder.
const char* kFindCli =
    "K=$(command -v kicad-cli 2>/dev/null || ls /Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli 2>/dev/null || ls '/c/Program Files/KiCad/'*/bin/kicad-cli.exe 2>/dev/null | tail -n 1); "
    "[ -n \"$K\" ] || exit 127; ";

std::string stem_of(const std::string& p) {
    const std::string n = p.substr(p.rfind('/') + 1);
    return n.substr(0, n.rfind('.'));
}

}  // namespace

void KicadFeature::root(std::function<void(const std::string&)> then) {
    std::string path = docs_.front_path();
    // (A layout in front: its schematic.)
    if (path.ends_with(".kicad_pcb") && fs_kind(path.substr(0, path.size() - 4) + "_sch") == 1) path.replace(path.size() - 4, 4, "_sch");
    if (path.ends_with(".kicad_sch")) {
        // A sheet in front: its project's root, if the folder has one.
        const std::string dir = parent_of(path);
        for (const FsEntry& e : fs_list(dir))
            if (!e.dir && e.name.ends_with(".kicad_pro") && fs_kind(dir + "/" + stem_of(e.name) + ".kicad_sch") == 1) return then(dir + "/" + stem_of(e.name) + ".kicad_sch");
        return then(path);
    }
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("No KiCad project (.kicad_pro) in the folder, nor a schematic in front", 1);
    std::vector<std::string> found;
    for (const std::string& pro : files_under(root, {".kicad_pro"}, 4, 40))
        if (fs_kind(pro.substr(0, pro.size() - 4) + "_sch") == 1) found.push_back(pro.substr(0, pro.size() - 4) + "_sch");
    if (found.empty()) return status_.notify("No KiCad project (.kicad_pro with its .kicad_sch) in the folder, nor a schematic in front", 1);
    if (found.size() == 1) return then(found[0]);
    std::vector<std::string> names;
    for (const std::string& f : found) names.push_back(f.substr(root.size() + 1));
    status_.choose("KiCad project", names, [found, then](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) then(found[static_cast<size_t>(i)]);
    });
}

// The design: kicad-cli's netlist where it runs, else read here. svg: drawn too, into the folder.
void KicadFeature::design(const std::string& sch, bool svg, std::function<void(const KicadDesign&, const KicadDrawn&)> then) {
    const std::string dir = cache_dir() + "/kicad/" + std::to_string(std::hash<std::string>{}(sch));
    std::string why;
    const std::string net = dir + "/netlist.net";
    if (!fs_mkdirs(dir, &why) || !fs_write(net, "", &why)) return status_.notify("Cannot write " + net + ": " + why, 1);
    // (The drawing apart from the netlist, which is good without it: it fails
    // by leaving no file. One of a run before is not this one's.)
    const std::string drawing = dir + "/" + stem_of(sch) + ".svg";
    std::string cmd = std::string(kFindCli) + "\"$K\" sch export netlist -o " + sh_word(net) + " " + sh_word(sch);
    if (svg) cmd = "rm -f " + sh_word(drawing) + "; " + cmd + " && { \"$K\" sch export svg -o " + sh_word(dir) + " " + sh_word(sch) + "; true; }";
    const std::string name = sch.substr(sch.rfind('/') + 1);
    status_.notify("Reading " + name + "\xE2\x80\xA6");
    ++busy_;
    tasks_.host_run({}, {"sh", "-c", cmd}, parent_of(sch), [this, sch, svg, net, drawing, name, then](int code, const std::string&, const std::string& errs) {
        status_.unnotify("Reading " + name + "\xE2\x80\xA6");
        --busy_;
        const std::string said = errs.substr(0, errs.find('\n'));
        KicadDrawn drawn;
        std::string text;
        if (code == 0 && fs_read(net, &text, 64u << 20) && !text.empty()) {
            if (svg && fs_kind(drawing) == 1) drawn.svg = drawing;
            else if (svg) drawn.why = "Not drawn: kicad-cli could not export the schematic as SVG" + (said.empty() ? "." : ": " + said);
            return then(kicad_netlist(text), drawn);
        }
        drawn.why = code == 127 ? "Read from the schematic's files: kicad-cli, which draws it, was not found." : "Read from the schematic's files: kicad-cli could not read it" + (said.empty() ? "." : ": " + said);
        if (code != 127 && !said.empty()) status_.notify("kicad-cli: " + said + " (reading the schematic here instead)", 1);
        std::string root;
        if (!fs_read(sch, &root, 64u << 20)) return status_.notify("Cannot read " + sch, 1);
        const std::string folder = parent_of(sch);
        then(kicad_schematic(root, [folder](const std::string& f) {
                 std::string t;
                 fs_read(f.starts_with("/") ? f : folder + "/" + f, &t, 64u << 20);
                 return t;
             }),
             drawn);
    });
}

void KicadFeature::show() {
    root([this](const std::string& sch) {
        design(sch, true, [this, sch](const KicadDesign& d, const KicadDrawn& drawn) {
            const std::string name = sch.substr(sch.rfind('/') + 1);
            std::string md = kicad_design_markdown(d, name);
            if (!drawn.why.empty()) md.insert(md.find("\n\n") + 2, drawn.why + "\n\n");
            // The drawing as a picture, the page in front of it.
            if (!drawn.svg.empty()) panels_.open_picture(drawn.svg);
            panels_.open_page("KiCad: " + name, md);
        });
    });
}

void KicadFeature::check() {
    root([this](const std::string& sch) {
        std::vector<std::string> iocs;
        const std::string root = workspace_.build_root().empty() ? parent_of(sch) : workspace_.build_root();
        for (const std::string& f : files_under(root, {".ioc"}, 4, 40)) iocs.push_back(f);
        if (iocs.empty()) return status_.notify("No CubeMX project (.ioc) in the folder to check " + sch.substr(sch.rfind('/') + 1) + " against", 1);
        auto go = [this, sch](const std::string& ioc_path) {
            design(sch, false, [this, sch, ioc_path](const KicadDesign& d, const KicadDrawn&) {
                std::string text, why;
                Ioc ioc;
                if (!fs_read(ioc_path, &text, 16u << 20) || !ioc.read(text, &why)) return status_.notify("Cannot read " + ioc_path + (why.empty() ? "" : ": " + why), 1);
                const KicadIocCheck c = kicad_check_ioc(d, ioc.pins(), ioc.part());
                const std::string name = sch.substr(sch.rfind('/') + 1), ioc_name = ioc_path.substr(ioc_path.rfind('/') + 1);
                // Each disagreement on the .ioc's line for the pin (its Signal), else on Mcu.Name's.
                std::vector<std::string> lines;
                for (size_t at = 0; at <= text.size();) {
                    size_t nl = text.find('\n', at);
                    if (nl == std::string::npos) nl = text.size();
                    lines.push_back(text.substr(at, nl - at));
                    at = nl + 1;
                }
                auto line_of = [&](const std::string& pin) {
                    u32 mcu = 1;
                    for (size_t i = 0; i < lines.size(); ++i) {
                        const std::string& l = lines[i];
                        if (l.starts_with("Mcu.Name=")) mcu = static_cast<u32>(i + 1);
                        if (!pin.empty() && l.starts_with(pin) && kicad_port_pin(l) == pin && l.find(".Signal=") != std::string::npos) return static_cast<u32>(i + 1);
                    }
                    return mcu;
                };
                std::vector<BuildProblem> problems;
                for (const KicadPinCheck& p : c.pins) {
                    if (!p.severity) continue;
                    BuildProblem b;
                    b.path = ioc_path, b.line = line_of(p.pin), b.severity = p.severity;
                    b.message = p.pin + ": " + p.note;
                    b.code = "kicad";
                    problems.push_back(std::move(b));
                }
                const size_t n = problems.size();
                panels_.problems(&problems_, "KiCad", std::move(problems));
                panels_.open_page("KiCad: " + name + " and " + ioc_name, kicad_check_markdown(c, name, ioc_name));
                if (c.mcu.empty()) return status_.notify(c.why, 1);
                status_.notify(n == 0 ? name + " and " + ioc_name + " agree on " + c.mcu + "'s pins" : name + " and " + ioc_name + ": " + std::to_string(n) + (n == 1 ? " pin to look at" : " pins to look at"), n ? 1 : 0);
            });
        };
        if (iocs.size() == 1) return go(iocs[0]);
        std::vector<std::string> names;
        for (const std::string& f : iocs) names.push_back(f.substr(root.size() + 1));
        status_.choose("CubeMX project", names, [iocs, go](int i) {
            if (i >= 0 && static_cast<size_t>(i) < iocs.size()) go(iocs[static_cast<size_t>(i)]);
        });
    });
}

}  // namespace blit
