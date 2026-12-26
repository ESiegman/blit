// A device's plotted numbers saved as CSV (plotcsv.hpp).
#include "plotcsv.hpp"

#include <ctime>
#include <utility>

#include "fsio.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "status.hpp"
#include "streamplot.hpp"
#include "workspace.hpp"

namespace blit {

void csv_path_ask(Workspace& workspace, Status& status, const std::string& what, std::string name, std::function<void(const std::string& path)> save) {
    std::string dir = workspace.build_root();
    if (dir.empty() || is_remote(dir)) dir = workspace.default_workdir();
    for (char& c : name)
        if (c == ' ' || c == ':' || c == '/') c = '-';
    const time_t now = std::time(nullptr);
    tm t{};
    ::localtime_r(&now, &t);
    char when[32];
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", &t);
    status.ask(what + " to", dir + "/" + name + "-" + when + ".csv", [save = std::move(save)](const std::string& typed) {
        if (!typed.empty()) save(full_path(typed));
    });
}

void plot_csv_ask(Workspace& workspace, Status& status, std::string name, const std::shared_ptr<StreamPlot>& plot) {
    csv_path_ask(workspace, status, "Save the plot's numbers", "plot-" + std::move(name), [&status, w = std::weak_ptr<StreamPlot>(plot)](const std::string& path) {
        const std::shared_ptr<StreamPlot> p = w.lock();
        if (!p) return;
        std::string why;
        if (!fs_write(path, p->csv(), &why)) return status.notify("Not saved: " + why, 1);
        status.notify("Saved " + std::to_string(p->lines()) + " lines of numbers to " + path);
    });
}

}  // namespace blit
