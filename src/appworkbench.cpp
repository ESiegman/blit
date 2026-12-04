// The workbench's tabs (milestone 24) woken from their workers as one
// (Wake::kWorkbench): each looks at what its own has done.
#include "app.hpp"

namespace blit {

void App::workbench_done() {
    json_done();
    log_done();
    containers_done();
    machine_done();
    hexdiff_done();
    markup_done();
}

bool App::workbench_busy() const { return json_busy() || containers_busy() || machine_busy() || hexdiff_busy() || markup_busy(); }

void App::workbench_layout() {
    containers_shown();
    machine_shown();
}

}  // namespace blit
