// "Package the MATLAB toolbox (.mltbx)" and "Show what the function needs
// (files and toolboxes)" (mltbx.hpp): both asked of the MATLAB kept at its
// prompt (blit_session's 'package' and 'depends').

#include <algorithm>

#include "appmltbx.hpp"
#include "cxxtext.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "markdown.hpp"
#include "matlab.hpp"
#include "mdtext.hpp"
#include "missing.hpp"
#include "mltbx.hpp"
#include "paths.hpp"
#include "remote.hpp"

namespace blit {

namespace {

std::vector<MlProduct> products_of(json::Value v) {
    std::vector<MlProduct> out;
    for (const json::Value p : v) {
        MlProduct m;
        m.name = std::string(p["name"].str());
        m.version = std::string(p["version"].str());
        m.certain = p["certain"].boolean(true);
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<std::string> strings_of(json::Value v) {
    std::vector<std::string> out;
    if (v.is_string()) out.emplace_back(v.str());
    else
        for (const json::Value s : v) out.emplace_back(s.str());
    return out;
}

}  // namespace

void MatlabToolsFeature::toolbox_package() {
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("Package a toolbox: a project folder on this machine", 1);
    // (A toolbox/ folder of the project's is the toolbox, as MathWorks' layout has it; else the project.)
    const std::string folder = fs_kind(root + "/toolbox") == 2 ? root + "/toolbox" : root;
    std::string name = root.substr(root.rfind('/') + 1), prj, text;
    std::string contents;
    if (!fs_read(folder + "/Contents.m", &contents, 1u << 20)) fs_read(root + "/Contents.m", &contents, 1u << 20);
    const std::string version = mltbx_version(contents);
    for (const FsEntry& f : fs_list(root))
        if (!f.dir && f.name.ends_with(".prj") && fs_read(root + "/" + f.name, &text, 8u << 20) && mltbx_is_toolbox_prj(text)) prj = root + "/" + f.name;
    const std::string id = mltbx_uuid(name);
    const std::string out = root + "/release/" + name + ".mltbx";
    std::string err;
    (void)fs_mkdirs(root + "/release", &err);  // (what is made in it says if this failed)
    status_.notify("Packaging the toolbox " + name + " " + version + " (MATLAB)\xE2\x80\xA6");
    matlab_.matlab_question("package", {folder, name, version, id, out, prj}, [this, root, name, version, id](const std::string& json, const std::string& why) {
        status_.unnotify("Packaging the toolbox " + name + " " + version + " (MATLAB)\xE2\x80\xA6");
        if (!why.empty()) return status_.notify("The toolbox not packaged: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return status_.notify("The toolbox: MATLAB's answer could not be read", 1);
        MlPackaged p;
        p.path = std::string(doc.root()["path"].str());
        p.name = std::string(doc.root()["name"].str());
        p.version = std::string(doc.root()["version"].str());
        p.id = id;
        p.files = strings_of(doc.root()["files"]);
        p.products = products_of(doc.root()["products"]);
        std::string bytes;
        if (fs_read(p.path, &bytes, 1u << 30)) p.bytes = bytes.size();
        panels_.open_page("Toolbox " + p.name, mltbx_markdown(p, root));
        status_.notify("Packaged " + p.path.substr(p.path.rfind('/') + 1) + ": " + std::to_string(p.files.size()) + (p.files.size() == 1 ? " file" : " files"));
    });
}

void MatlabToolsFeature::depends() {
    const std::string file = docs_.front_path();
    if (file.empty()) return status_.notify("What it needs: a MATLAB file (.m, .mlx) in front", 1);
    if (!file.ends_with(".m") && !file.ends_with(".mlx")) return status_.notify("What it needs: a MATLAB file (.m, .mlx) in front", 1);
    if (docs_.front_modified()) return status_.notify("Save the file first: MATLAB reads it to say what it needs", 1);
    if (is_remote(file)) return status_.notify("What it needs: asked of the MATLAB here, on this machine's files", 1);
    const std::string root = workspace_.build_root();
    const std::string name = file.substr(file.rfind('/') + 1);
    status_.notify("Asking MATLAB what " + name + " needs\xE2\x80\xA6");
    matlab_.matlab_question("depends", {file}, [this, file, root, name](const std::string& json, const std::string& why) {
        status_.unnotify("Asking MATLAB what " + name + " needs\xE2\x80\xA6");
        if (!why.empty()) return status_.notify("What it needs: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return status_.notify("What it needs: MATLAB's answer could not be read", 1);
        const std::vector<std::string> files = strings_of(doc.root()["files"]);
        const std::vector<MlProduct> products = products_of(doc.root()["products"]);
        panels_.open_page("Needs: " + name, mldeps_markdown(file, files, products, root));
        size_t others = 0;
        for (const MlProduct& p : products) others += p.name != "MATLAB";
        status_.notify(name + " needs " + std::to_string(files.empty() ? 0 : files.size() - 1) + (files.size() == 2 ? " other file" : " other files") + " and " +
               (others == 0 ? std::string("no toolbox") : std::to_string(others) + (others == 1 ? " toolbox" : " toolboxes")));
    });
}

// "Generate C from the MATLAB function (MATLAB Coder)…": its inputs asked
// (as codegen's -args, the file's "% codegen -args {...}" first), then
// what to make: a C library for a firmware (Embedded Coder's, where it is
// licensed), MATLAB Coder's plain C library, or a MEX to test it with. The
// kept MATLAB runs codegen into codegen/<kind>/<function> beside it; its
// messages go to a page with their places, and the C can be copied into a
// firmware project from there.
void MatlabToolsFeature::codegen() {
    const std::string file = docs_.front_path();
    if (file.empty() || !file.ends_with(".m")) return status_.notify("MATLAB Coder: a MATLAB function (.m) in front", 1);
    if (is_remote(file)) return status_.notify("MATLAB Coder: asked of the MATLAB here, on this machine's files", 1);
    if (docs_.front_modified()) return status_.notify("Save the function first: MATLAB Coder reads the file", 1);
    const std::string text = docs_.front_text();
    const std::string fn = file.substr(file.rfind('/') + 1, file.size() - file.rfind('/') - 3);
    status_.ask("Its inputs, as examples (codegen -args)", codegen_default_args(text), [this, file, fn](const std::string& args) {
        const std::vector<std::string> kinds = {"C for a firmware (Embedded Coder)", "C library (MATLAB Coder)", "MEX, to test it in MATLAB"};
        status_.choose("Generate", kinds, [this, file, fn, args](int i) {
            if (i < 0) return;
            const std::string kind = i == 0 ? "ert" : i == 1 ? "lib" : "mex";
            const std::string dir = file.substr(0, file.rfind('/'));
            const std::string out = dir + "/codegen/" + kind + "/" + fn;
            // (codegen/ is what MATLAB Coder made: kept out of git, as a build's folder is.)
            const std::string git = workspace_.git_root();
            if (!git.empty() && dir.starts_with(git)) {
                std::string ignore;
                fs_read(git + "/.gitignore", &ignore);
                if (ignore.find("codegen/") == std::string::npos) {
                    std::string err;
                    if (!ignore.empty() && ignore.back() != '\n') ignore += '\n';
                    (void)fs_write(git + "/.gitignore", ignore + "# MATLAB Coder's output\ncodegen/\n", &err);  // (a convenience)
                }
            }
            const std::string busy = "MATLAB Coder: generating " + fn + "\xE2\x80\xA6";
            status_.notify(busy);
            matlab_.matlab_question("codegen", {file, args, kind, out}, [this, busy, fn, out, kind, dir](const std::string& json, const std::string& why) {
                status_.unnotify(busy);
                if (!why.empty()) {
                    // (A product that is not installed: its Install.)
                    for (const std::string& p : matlab_missing_products(why)) missing_note("matlab:" + p, "");
                    if (why.find("License checkout failed") != std::string::npos || why.find("license") != std::string::npos)
                        return status_.notify("MATLAB Coder: " + why.substr(0, why.find('\n')) + (kind == "ert" ? " (Embedded Coder's C needs its license: \"C library\" needs MATLAB Coder's only)" : ""), 1);
                    return status_.notify("MATLAB Coder: " + why.substr(0, why.find('\n')), 1);
                }
                json::Doc doc;
                if (!doc.parse(json)) return status_.notify("MATLAB Coder: MATLAB's answer could not be read", 1);
                const std::string failed(doc.root()["error"].str());
                std::string md = "# MATLAB Coder: " + fn + "\n\n";
                md += failed.empty() ? "Generated into " + md_file_link(out.substr(dir.size() + 1), out, 0) + ".\n\n" : "**Not generated:** " + failed + "\n\n";
                size_t errors = 0;
                std::string listed;
                for (const json::Value m : doc.root()["messages"]) {
                    const std::string sev(m["severity"].str()), said(m["text"].str()), where(m["file"].str());
                    const int line = static_cast<int>(m["line"].integer());
                    errors += sev == "Error" || sev == "error";
                    listed += "- **" + (sev.empty() ? std::string("Note") : sev) + "**: " + said;
                    if (!where.empty()) listed += " (" + md_file_link(where.substr(where.rfind('/') + 1), where, static_cast<u64>(std::max(0, line))) + ")";
                    listed += "\n";
                }
                if (!listed.empty()) md += "## Messages\n\n" + listed + "\n";
                std::vector<std::string> files;
                for (const json::Value f : doc.root()["files"]) files.emplace_back(f.str());
                if (!files.empty()) {
                    md += "## Files (" + std::to_string(files.size()) + ")\n\n";
                    for (const std::string& f : files) md += "- " + md_file_link(f, out + "/" + f, 0) + "\n";
                }
                const std::string report(doc.root()["report"].str());
                if (!report.empty()) md += "\nMATLAB's report: " + report + " (opens in MATLAB's Report Viewer).\n";
                panels_.open_page("Coder: " + fn, md);
                if (!failed.empty() || errors) return status_.notify("MATLAB Coder could not generate " + fn + ": its page says why", 1);
                if (kind == "mex") return status_.notify("Generated " + fn + "_mex: call it in MATLAB as you call " + fn);
                status_.notify_act("Generated " + fn + "'s C (" + std::to_string(files.size()) + " files)", 0, "Copy into a firmware", [this, out, fn] { codegen_handoff(out, fn); });
            });
        });
    });
}

// The C MATLAB Coder made, copied into a firmware project's <fn>_coder/
// (its .c and headers, and MATLAB's tmwtypes.h where they include it), and
// added to a target its CMakeLists.txt makes (asked which, of several);
// else said what to add to its build.
void MatlabToolsFeature::codegen_handoff(const std::string& folder, const std::string& fn) {
    const std::string typed = home_dir().empty() ? std::string() : home_dir() + "/";
    status_.ask_folder("Copy " + fn + "'s C into the firmware project", typed, [this, folder, fn](const std::string& to) -> std::string {
        if (to.empty()) return {};
        std::string target = to;
        while (target.size() > 1 && target.back() == '/') target.pop_back();
        const std::string sub = fn + "_coder";
        const std::string dest = target + "/" + sub;
        std::string err;
        std::vector<FileWrite> files;
        bool tmw = false;
        const auto copy = [&](const std::string& name, std::string bytes) {
            FileWrite w(dest + "/" + name, {}, FileWrite::kChanged);
            w.text = std::move(bytes), w.folder = true;
            files.push_back(std::move(w));
        };
        for (const FsEntry& e : fs_list(folder)) {
            if (e.dir || !codegen_copied(e.name)) continue;
            std::string bytes;
            if (!fs_read(folder + "/" + e.name, &bytes, 64u << 20)) continue;
            tmw = tmw || bytes.find("tmwtypes.h") != std::string::npos;
            copy(e.name, std::move(bytes));
        }
        if (files.empty()) return status_.notify("Nothing copied from " + folder + ": no C there", 1), std::string();
        if (tmw && fs_kind(dest + "/tmwtypes.h") == 0) {
            std::string bytes;
            if (const std::string root = matlab_root(); !root.empty() && fs_read(root + "/extern/include/tmwtypes.h", &bytes, 1u << 20)) copy("tmwtypes.h", std::move(bytes));
        }
        const size_t copied = files.size();
        const WriteAccess::Wrote wrote = writes_.write_files(fn + "'s C copied", std::move(files), &err);
        if (wrote == WriteAccess::kLeft) return {};
        if (wrote == WriteAccess::kFailed) return "Not copied: " + err;
        const std::string did = "Copied " + std::to_string(copied) + " files into ", by_hand = "add " + sub + "/*.c to its build and " + sub + " to its include folders";
        const std::string call = ": call " + fn + "() from the firmware (#include \"" + fn + ".h\")";
        std::string cmake;
        if (!fs_read(target + "/CMakeLists.txt", &cmake, 4u << 20)) return status_.notify(did + dest + ": " + by_hand, 1), std::string();
        if (cmake.find(sub + "/") != std::string::npos) return status_.notify(did + sub + "/, which its CMakeLists.txt names already" + call), std::string();
        const std::vector<std::string> names = cmake_targets(cmake);
        if (names.empty()) return status_.notify(did + dest + ", but its CMakeLists.txt makes no target to add them to (in an ESP-IDF project, main's does): " + by_hand, 1), std::string();
        const auto add = [this, file = target + "/CMakeLists.txt", sub, did, call](const std::string& name) {
            std::string text, why;  // (as it is now: it may have been a while)
            if (!fs_read(file, &text, 4u << 20)) return status_.notify(did + sub + "/, but " + file + " cannot be read", 1);
            if (!text.empty() && text.back() != '\n') text += '\n';
            FileWrite w(file, sub + " added to CMakeLists.txt");
            if (!w.look(&why) || !w.put(text + codegen_cmake_block(sub, name), &why)) return status_.notify("Copied, but CMakeLists.txt not written: " + why, 1);
            writes_.write_kept(std::move(w));
            status_.notify(did + sub + "/ and added them to " + name + " in its CMakeLists.txt" + call);
        };
        if (names.size() == 1) return add(names[0]), std::string();
        status_.choose("Add " + sub + " to the target", names, [names, add](int i) {
            if (i >= 0 && static_cast<size_t>(i) < names.size()) add(names[static_cast<size_t>(i)]);
        });
        return {};
    });
}

// "Install a MATLAB toolbox…": one MathWorks names (as its product's
// name, "Robotics System Toolbox"), added to the MATLAB blit runs by mpm.
void MatlabToolsFeature::toolbox_install() {
    if (matlab_root().empty()) return status_.notify("No MATLAB here to add a toolbox to", 1);
    status_.ask("The product, as MathWorks names it (Robotics System Toolbox, MATLAB Coder)", {}, [this](const std::string& typed) {
        std::string name = typed;
        while (!name.empty() && name.back() == ' ') name.pop_back();
        while (!name.empty() && name.front() == ' ') name.erase(0, 1);
        if (name.empty()) return;
        std::ranges::replace(name, '_', ' ');
        status_.install_offer("matlab:" + name, "");
    });
}

}  // namespace blit
