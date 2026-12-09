// "Show the Simulink model" (slx.hpp): an .slx read as it is, without
// Simulink, its systems drawn on a page; "Run the Simulink model (sim)":
// sim() in the MATLAB kept at its prompt, each logged signal a figure (the
// Plots tab's, as any MATLAB figure).

#include <memory>

#include "app.hpp"
#include "fsio.hpp"
#include "matlabsession.hpp"
#include "slx.hpp"

namespace blit {

void App::slx_pick(std::function<void(const std::string&)> then) {
    if (pane_ && pane_->doc && is_slx_path(pane_->doc->ed.path)) return then(full_path(pane_->doc->ed.path));
    const std::string root = build_root();
    if (root.empty() || is_remote(root)) return notify("A Simulink model: an .slx in the project", 1);
    auto files = std::make_shared<std::vector<std::string>>(files_under(root, {".slx", ".SLX"}, 6, 500));
    if (files->empty()) return notify("The project has no Simulink model (.slx)", 1);
    if (files->size() == 1) return then(files->front());
    std::vector<std::string> items;
    for (const std::string& f : *files) items.push_back(f.substr(root.size() + 1));
    find_choose_item("Simulink model", std::move(items), [files, then = std::move(then)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < files->size()) then((*files)[static_cast<size_t>(i)]);
    });
}

void App::slx_show() {
    slx_pick([this](const std::string& path) {
        std::string bytes, why;
        if (!fs_read(path, &bytes, 512u << 20)) return notify("Could not read " + path, 1);
        std::string name = path.substr(path.rfind('/') + 1);
        name = name.substr(0, name.size() - 4);
        SlxModel m;
        if (!slx_read(std::move(bytes), name, &m, &why)) return notify(path.substr(path.rfind('/') + 1) + ": " + why, 1);
        docs_open("Simulink: " + m.name, slx_markdown(m, path));
    });
}

void App::slx_run() {
    slx_pick([this](const std::string& path) {
        const std::string dir = parent_of(path);
        std::string name = path.substr(path.rfind('/') + 1);
        name = name.substr(0, name.size() - 4);
        // (Its folder on the path for the run; the logged signals and the outputs, each plotted.)
        const std::string code = "addpath(" + matlab_quote(dir) + "); blit_out = sim(" + matlab_quote(name) + "); "
                                 "for blit_d = intersect({'logsout', 'yout'}, who(blit_out)), blit_s = blit_out.get(blit_d{1}); "
                                 "if isa(blit_s, 'Simulink.SimulationData.Dataset'), for blit_k = 1:blit_s.numElements, blit_e = blit_s.getElement(blit_k); "
                                 "figure('Name', char(blit_e.Name)); plot(blit_e.Values); title(char(blit_e.Name), 'Interpreter', 'none'); grid on; end, end, end; "
                                 "clear blit_d blit_s blit_k blit_e; disp(blit_out)";
        matlab_command(code, true, [this, name](int status) {
            notify(status == 0 ? name + " simulated: its logged signals in the Plots tab, its output in blit_out" : name + " did not simulate: see the command window", status == 0 ? 0 : 1);
        });
    });
}

}  // namespace blit
