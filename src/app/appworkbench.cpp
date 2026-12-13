// The workbench's tabs (milestone 24) woken from their workers as one
// (Wake::kWorkbench): each looks at what its own has done.
#include "app.hpp"
#include "appmachine.hpp"
#include "apphexdiff.hpp"
#include "appcontainers.hpp"
#include "appjson.hpp"
#include "applog.hpp"
#include "appdocsets.hpp"

namespace blit {

void App::workbench_done() {
    json_trees().done();
    system_log().done();
    container_tabs().done();
    machine().done();
    hexdiffs().done();
    docset_pages().markup_done();
}

bool App::workbench_busy() const { return feature_busy("json") || feature_busy("containers") || feature_busy("machine") || feature_busy("hexdiff") || feature_busy("markup"); }

void App::workbench_layout() {
    container_tabs().shown();
    machine().shown();
}

}  // namespace blit
