// "Add a library to the project…". For firmware (fwlibs.hpp): the
// registry of the project's system searched through its own tool
// (PlatformIO's `pio pkg search`, `arduino-cli lib search`, the ESP
// Component Registry's API), the one chosen added the way that system adds
// one (`pio pkg install --library` writes lib_deps in platformio.ini,
// `arduino-cli lib install`, `idf.py add-dependency` writes
// main/idf_component.yml), in a terminal, then the compile database made
// again so the language server finds its headers. On an #include line the
// search starts with the header's name; a header the compiler did not find
// offers it as a fix (applsp.cpp). For a CMake project: one of vcpkg's
// ports (libraries.hpp), put in vcpkg.json's dependencies (vcpkgstate.hpp;
// made where there is none), and a page of what CMakeLists.txt then says.

#include "appfwlibs.hpp"
#include "doc.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "cxxtext.hpp"
#include "filetx.hpp"
#include "fwlibs.hpp"
#include "libraries.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "vcpkgstate.hpp"
#include "webget.hpp"

namespace blit {

namespace {

std::string setup_then(const BuildTask& t, const std::string& cmd) { return t.setup.empty() ? cmd : t.setup + " && " + cmd; }

}  // namespace

// The project's firmware system, as the Build tab found it: its build task
// (its environment's setup is the one to run the tools with), and the task
// that makes its compile database, if it has one.
bool FwLibsFeature::system_task(BuildTask* build, BuildTask* compile_db) {
    for (const BuildTask& t : build_.build_tasks()) {
        if (t.system != "PlatformIO" && t.system != "Arduino" && t.system != "ESP-IDF") continue;
        if (build->system.empty()) *build = t;
        if (t.system == build->system && compile_db && compile_db->name.empty() && (t.name.starts_with("Compile database") || (t.system == "ESP-IDF" && t.name == "Reconfigure"))) *compile_db = t;
    }
    return !build->system.empty();
}

// Where the CMake project's CMakeLists.txt is, that vcpkg.json goes beside ("": there is none).
std::string FwLibsFeature::cmake_folder() {
    for (const BuildTask& t : build_.build_tasks())
        if (t.system == "CMake") return t.cwd.empty() ? workspace_.build_root() : path_join(workspace_.build_root(), t.cwd);
    return {};
}

bool FwLibsFeature::here() {
    BuildTask sys;
    return system_task(&sys, nullptr) || !cmake_folder().empty();
}

void FwLibsFeature::add(const std::string& header) {
    BuildTask sys;
    const bool firmware = system_task(&sys, nullptr);
    const std::string cmake = firmware ? std::string() : cmake_folder();
    if (!firmware && cmake.empty()) return status_.notify("No PlatformIO, Arduino, ESP-IDF or CMake project here (the Build tab has none of their tasks)", 1);
    std::string line = "#include <" + header + ">";
    if (header.empty()) {  // (on an #include line: its header's name)
        const Editor& ed = docs_.front_doc()->ed;
        const u64 at = ed.buf.line_of(ed.cursor());
        line = ed.buf.text(ed.buf.line_start(at), std::min<u64>(ed.line_end(at) - ed.buf.line_start(at), 400));
    }
    const std::string typed = include_wanted(line, !firmware);
    if (!firmware) return port_pick(cmake, typed);
    status_.ask("Search the " + sys.system + " libraries for", typed, [this](const std::string& q) {
        if (!q.empty()) search_run(q);
    });
}

void FwLibsFeature::search_run(const std::string& query) {
    BuildTask sys;
    if (!system_task(&sys, nullptr)) return;
    const std::string root = workspace_.build_root(), system = sys.system;
    status_.notify("Searching the " + system + " libraries for " + query + "\xE2\x80\xA6");
    if (system == "ESP-IDF")  // (its registry is asked from here: no tool of the project's does)
        return static_cast<void>(tasks_.job([this, system, query](std::stop_token stop) -> std::function<void()> {
            std::string out, why;
            const bool ok = web_text({.what = "ESP-IDF component search", .url = idf_search_url(query)}, &out, &why, stop);
            return [this, system, query, out = ok ? std::move(out) : std::move(why), ok] { found(system, query, out, ok); };
        }));
    const std::string cmd = setup_then(sys, fw_lib_search(system, query) + " 2>&1");
    tasks_.job_at(is_remote(root), [this, root, system, cmd, query](std::stop_token) -> std::function<void()> {
        std::string out;
        const bool ok = fs_run(root, cmd, &out, 90000);
        return [this, system, query, out = std::move(out), ok] { found(system, query, out, ok); };
    });
}

void FwLibsFeature::found(const std::string& system, const std::string& query, const std::string& out, bool ok) {
    std::vector<FwLib> libs = system == "PlatformIO" ? pio_search_parse(out) : system == "Arduino" ? arduino_search_parse(out) : idf_search_parse(out);
    if (libs.empty()) {
        // (The registry's API not reached, or a name given whole: added as typed.)
        if (system == "ESP-IDF" && query.find('/') != std::string::npos) libs.push_back({query, {}, "as typed"});
        else {
            std::string said = out.substr(0, out.find('\n'));
            return status_.notify(!ok && !said.empty() ? "The search failed: " + said.substr(0, 200) : "No " + system + " library found for " + query, 1);
        }
    }
    std::vector<std::string> items;
    for (const FwLib& l : libs) items.push_back(l.id + (l.version.empty() ? "" : "  " + l.version) + (l.about.empty() ? "" : "  \xE2\x80\x94 " + l.about));
    status_.choose("Add a library (" + system + ")", items, [this, libs, system](int i) {
        if (i < 0 || static_cast<size_t>(i) >= libs.size()) return;
        install_run(system, libs[static_cast<size_t>(i)]);
    });
}

void FwLibsFeature::install_run(const std::string& system, const FwLib& lib) {
    BuildTask sys, db;
    if (!system_task(&sys, &db) || sys.system != system) return;
    const std::string root = workspace_.build_root();
    if (!build_.trusted_for(root, sys)) return;
    std::string cmd = setup_then(sys, fw_lib_install(system, lib));
    if (!db.cmd.empty()) cmd += " && " + db.cmd;  // (its headers, for the language server)
    tasks_.run_command(root, cmd, "Add " + lib.id, [this, id = lib.id, system](int status) {
        status_.notify(status == 0 ? id + " added to the project (" + system + ")" : "Adding " + id + " failed: what was said is in its terminal", status == 0 ? 0 : 1);
        if (status == 0) build_.build_changed();
    });
}

// vcpkg's ports, one of them to choose, `typed` looked for to start.
void FwLibsFeature::port_pick(const std::string& folder, const std::string& typed) {
    status_.notify("Reading vcpkg's ports\xE2\x80\xA6");
    const bool far = is_remote(folder);
    tasks_.job_at(far, [this, folder, typed, far](std::stop_token) -> std::function<void()> {
        std::string vcpkg = vcpkg_root(folder), host, there;
        if (vcpkg.empty())
            return [this, far] {
                status_.notify(far ? "vcpkg is not to be found on that machine (looked for in ~/vcpkg and /opt/vcpkg there)" : "vcpkg is not to be found: VCPKG_ROOT says where it is, or clone it to ~/vcpkg", 1);
            };
        if (split_remote(folder, &host, &there)) vcpkg = remote_path(host, vcpkg);
        std::vector<VcpkgPort> ports = vcpkg_ports(vcpkg, !far);  // (a description each: a file each, too many round trips there)
        return [this, folder, typed, vcpkg, ports = std::move(ports)] {
            if (ports.empty()) return status_.notify("vcpkg in " + vcpkg + " has no ports", 1);
            std::vector<std::string> items;
            for (const VcpkgPort& p : ports) items.push_back(p.name + (p.version.empty() ? "" : "  " + p.version) + (p.description.empty() ? "" : "  \xE2\x80\x94 " + p.description));
            status_.choose("Add a library (vcpkg)", std::move(items), [this, folder, vcpkg, ports](int i) {
                if (i >= 0 && static_cast<size_t>(i) < ports.size()) port_add(folder, vcpkg, ports[static_cast<size_t>(i)]);
            }, typed);
        };
    });
}

// The port in vcpkg.json (the tab's text, where one has it), and how it is used said on a page.
void FwLibsFeature::port_add(const std::string& folder, const std::string& vcpkg, const VcpkgPort& port) {
    struct Adding {
        FilesChange change;
        std::string text, usage, why;
        bool made = false;
    };
    const auto a = std::make_shared<Adding>();
    const std::string file = path_join(folder, "vcpkg.json");
    const Doc* open = layout_.tab_of_file(file, nullptr);
    if (open) a->text = open->ed.buf.text(0, open->ed.buf.size());
    a->change.tx.what = "Add " + port.name + " to vcpkg.json";
    tasks_.job_at(is_remote(folder), [this, a, folder, file, vcpkg, port, tab = open ? open->id : 0](std::stop_token) -> std::function<void()> {
        std::string before, lists;
        a->made = !tab && fs_kind(file) == 0;
        if (!a->made && !tab && !fs_read(file, &before, 16u << 20)) a->why = "vcpkg.json cannot be read";
        (void)fs_read(path_join(folder, "CMakeLists.txt"), &lists, 4u << 20);
        std::string project, target = cmake_program(lists, &project);
        if (project.empty()) project = std::string(path_base(folder));
        if (a->why.empty()) a->text = vcpkg_with_port(tab ? a->text : before, project, vcpkg_baseline(vcpkg), port.name, &a->why);
        if (a->why.empty() && !tab) {
            FileStep step{a->made ? FileStep::kMake : FileStep::kText, file, {}, std::move(before), a->text};
            a->change.tx.steps.push_back(std::move(step));
            FileDisk disk;
            (void)filetx_run(a->change.tx, TxWay::kDo, disk, &a->change.failed);
            a->change.written = true;
        }
        a->usage = vcpkg_usage(vcpkg, port.name);
        if (!target.empty())  // (its notes say "main" for whatever uses it)
            for (size_t at = 0; (at = a->usage.find("(main ", at)) != std::string::npos; at += target.size()) a->usage.replace(at + 1, 4, target);
        return [this, a, file, vcpkg, port, tab] {
            if (!a->why.empty()) return status_.notify(a->why, 1);
            if (Doc* d = tab ? docs_.find_doc(tab) : nullptr)
                a->change.tab(*d, "vcpkg.json", [a](Doc& to) -> u64 {
                    const std::string was = to.ed.buf.text(0, to.ed.buf.size());
                    size_t head = 0, tail = 0;  // (only what is new put in: the cursor stays)
                    while (head < was.size() && head < a->text.size() && was[head] == a->text[head]) ++head;
                    while (tail < was.size() - head && tail < a->text.size() - head && was[was.size() - 1 - tail] == a->text[a->text.size() - 1 - tail]) ++tail;
                    to.ed.begin_group();
                    to.ed.replace(head, was.size() - tail, a->text.substr(head, a->text.size() - head - tail));
                    to.ed.end_group();
                    return 1;
                });
            else if (tab) return status_.notify("vcpkg.json was closed meanwhile: nothing was changed", 1);
            if (!session_.files_apply(a->change)) return status_.notify(port.name + " was not added, " + a->change.why, 1);
            build_.build_changed();  // (with a manifest, a configure is given vcpkg's toolchain)
            status_.notify(port.name + (a->made ? " added to the project, in a new vcpkg.json" : " added to vcpkg.json") + a->change.unsaved);
            std::string md = "# " + port.name + " added to vcpkg.json\n\n" + (port.description.empty() ? std::string() : port.description + "\n\n");
            if (a->usage.empty()) md += "The port has no notes on its use: vcpkg says what to write in `CMakeLists.txt` when it installs it.\n\n";
            else md += "In `CMakeLists.txt`, for the target that uses it:\n\n```cmake\n" + a->usage + "```\n\n";
            md += "vcpkg installs it the next time the project is configured, through its toolchain, which the CMake tasks give to `cmake` where `VCPKG_ROOT` is set (`" + path_there(vcpkg) +
                  "` here). A preset names the toolchain itself. A build folder configured without it is to be made again: CMake takes a toolchain only the first time.\n";
            panels_.open_page("Add " + port.name, std::move(md));
        };
    });
}

}  // namespace blit
