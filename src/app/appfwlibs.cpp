// "Add a library to the project…" for firmware (fwlibs.hpp): the
// registry of the project's system searched through its own tool
// (PlatformIO's `pio pkg search`, `arduino-cli lib search`, the ESP
// Component Registry's API), the one chosen added the way that system adds
// one (`pio pkg install --library` writes lib_deps in platformio.ini,
// `arduino-cli lib install`, `idf.py add-dependency` writes
// main/idf_component.yml), in a terminal, then the compile database made
// again so the language server finds its headers. On an #include line the
// search starts with the header's name; a header the compiler did not find
// offers it as a fix (applsp.cpp).

#include "appfwlibs.hpp"
#include "doc.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "fwlibs.hpp"
#include "remote.hpp"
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

void FwLibsFeature::add(const std::string& query) {
    BuildTask sys;
    if (!system_task(&sys, nullptr)) return status_.notify("No PlatformIO, Arduino or ESP-IDF project here (the Build tab has none of their tasks)", 1);
    std::string typed = query;
    if (typed.empty()) {  // (on an #include line: its header's name)
        const Editor& ed = docs_.front_doc()->ed;
        const u64 line = ed.buf.line_of(ed.cursor());
        typed = include_wanted(ed.buf.text(ed.buf.line_start(line), std::min<u64>(ed.line_end(line) - ed.buf.line_start(line), 400)));
    }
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

}  // namespace blit
