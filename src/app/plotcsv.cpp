// A device's plotted numbers saved as CSV (plotcsv.hpp).
#include "plotcsv.hpp"

#include <ctime>
#include <utility>

#include "fsio.hpp"
#include "writeaccess.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "status.hpp"
#include "streamplot.hpp"
#include "workspace.hpp"

namespace blit {

void csv_path_ask(Workspace& workspace, Status& status, WriteAccess& writes, const std::string& what, std::string name, std::function<std::string(std::shared_ptr<FileWrite> to)> save) {
    std::string dir = workspace.build_root();
    if (dir.empty() || is_remote(dir)) dir = workspace.default_workdir();
    for (char& c : name)
        if (c == ' ' || c == ':' || c == '/') c = '-';
    const time_t now = std::time(nullptr);
    tm t{};
    ::localtime_r(&now, &t);
    char when[32];
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", &t);
    status.ask(what + " to", dir + "/" + name + "-" + when + ".csv", [&writes, save = std::move(save)](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        auto to = std::make_shared<FileWrite>(full_path(typed), "the numbers saved");
        std::string why;
        return writes.write_ask(*to, &why) ? save(std::move(to)) : why;
    });
}

void plot_csv_ask(Workspace& workspace, Status& status, WriteAccess& writes, std::string name, const std::shared_ptr<StreamPlot>& plot) {
    csv_path_ask(workspace, status, writes, "Save the plot's numbers", "plot-" + std::move(name), [&status, &writes, w = std::weak_ptr<StreamPlot>(plot)](const std::shared_ptr<FileWrite>& to) -> std::string {
        const std::shared_ptr<StreamPlot> p = w.lock();
        if (!p) return {};
        std::string why;
        if (!to->put(p->csv(), &why)) return "Not saved: " + why;
        status.notify("Saved " + std::to_string(p->lines()) + " lines of numbers to " + to->path);
        writes.write_kept(std::move(*to));
        return {};
    });
}

}  // namespace blit
