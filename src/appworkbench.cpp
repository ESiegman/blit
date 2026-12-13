// The workbench's tabs (milestone 24) woken from their workers as one
// (Wake::kWorkbench): each looks at what its own has done.
#include "app.hpp"
#include "appjson.hpp"
#include "applog.hpp"
#include "appdocsets.hpp"

namespace blit {

void App::workbench_done() {
    json_trees().done();
    system_log().done();
    containers_done();
    machine_done();
    hexdiff_done();
    docset_pages().markup_done();
}

bool App::workbench_busy() const { return feature_busy("json") || containers_busy() || machine_busy() || hexdiff_busy() || feature_busy("markup"); }

void App::workbench_layout() {
    containers_shown();
    machine_shown();
}

}  // namespace blit
