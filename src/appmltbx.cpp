// "Package the MATLAB toolbox (.mltbx)" and "Show what the function needs
// (files and toolboxes)" (mltbx.hpp): both asked of the MATLAB kept at its
// prompt (blit_session's 'package' and 'depends').

#include "app.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "mltbx.hpp"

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

void App::matlab_toolbox_package() {
    const std::string root = build_root();
    if (root.empty() || is_remote(root)) return notify("Package a toolbox: a project folder on this machine", 1);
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
    fs_mkdirs(root + "/release", &err);
    notify("Packaging the toolbox " + name + " " + version + " (MATLAB)\xE2\x80\xA6");
    matlab_question("package", {folder, name, version, id, out, prj}, [this, root, name, version, id](const std::string& json, const std::string& why) {
        unnotify("Packaging the toolbox " + name + " " + version + " (MATLAB)\xE2\x80\xA6");
        if (!why.empty()) return notify("The toolbox not packaged: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return notify("The toolbox: MATLAB's answer could not be read", 1);
        MlPackaged p;
        p.path = std::string(doc.root()["path"].str());
        p.name = std::string(doc.root()["name"].str());
        p.version = std::string(doc.root()["version"].str());
        p.id = id;
        p.files = strings_of(doc.root()["files"]);
        p.products = products_of(doc.root()["products"]);
        std::string bytes;
        if (fs_read(p.path, &bytes, 1u << 30)) p.bytes = bytes.size();
        docs_open("Toolbox " + p.name, mltbx_markdown(p, root));
        notify("Packaged " + p.path.substr(p.path.rfind('/') + 1) + ": " + std::to_string(p.files.size()) + (p.files.size() == 1 ? " file" : " files"));
    });
}

void App::matlab_depends() {
    if (!pane_ || !pane_->doc || pane_->doc->ed.path.empty()) return notify("What it needs: a MATLAB file (.m, .mlx) in front", 1);
    const std::string file = full_path(pane_->doc->ed.path);
    if (!file.ends_with(".m") && !file.ends_with(".mlx")) return notify("What it needs: a MATLAB file (.m, .mlx) in front", 1);
    if (is_remote(file)) return notify("What it needs: asked of the MATLAB here, on this machine's files", 1);
    const std::string root = build_root();
    const std::string name = file.substr(file.rfind('/') + 1);
    notify("Asking MATLAB what " + name + " needs\xE2\x80\xA6");
    matlab_question("depends", {file}, [this, file, root, name](const std::string& json, const std::string& why) {
        unnotify("Asking MATLAB what " + name + " needs\xE2\x80\xA6");
        if (!why.empty()) return notify("What it needs: " + why, 1);
        json::Doc doc;
        if (!doc.parse(json)) return notify("What it needs: MATLAB's answer could not be read", 1);
        const std::vector<std::string> files = strings_of(doc.root()["files"]);
        const std::vector<MlProduct> products = products_of(doc.root()["products"]);
        docs_open("Needs: " + name, mldeps_markdown(file, files, products, root));
        size_t others = 0;
        for (const MlProduct& p : products) others += p.name != "MATLAB";
        notify(name + " needs " + std::to_string(files.empty() ? 0 : files.size() - 1) + (files.size() == 2 ? " other file" : " other files") + " and " +
               (others == 0 ? std::string("no toolbox") : std::to_string(others) + (others == 1 ? " toolbox" : " toolboxes")));
    });
}

}  // namespace blit
