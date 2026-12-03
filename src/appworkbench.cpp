// The workbench's tabs (milestone 24) woken from their workers as one
// (Wake::kWorkbench): each looks at what its own has done.
#include "app.hpp"

namespace blit {

void App::workbench_done() {
    json_done();
    log_done();
}

bool App::workbench_busy() const { return json_busy(); }

}  // namespace blit
