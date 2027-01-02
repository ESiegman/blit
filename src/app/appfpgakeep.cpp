// An FPGA build kept at the commit of its sources (appfpgakeep.hpp): the
// project's state.db written.
#include "appfpgakeep.hpp"

#include <ctime>
#include <memory>
#include <utility>

#include "blitstate.hpp"
#include "fpgaresults.hpp"
#include "statedb.hpp"

namespace blit {

bool modules_take(std::string_view text, ModuleUse* best) {
    if (!module_use_is(text)) return false;
    ModuleUse m;
    std::string why;
    if (!module_use_read(text, &m, &why) || m.empty() || (!best->empty() && m.rank < best->rank)) return false;
    *best = std::move(m);
    return true;
}

bool fpga_run_keep(const std::string& root, const std::string& task, SourceState sources, const FpgaResults& r, const ModuleUse& modules) {
    FpgaRun run;
    run.task = task;
    run.at = static_cast<i64>(std::time(nullptr));
    run.numbers = fpga_run_numbers(r, modules);
    if (run.numbers.empty()) return false;
    if (sources.known && sources.clean()) run.commit = sources.base;
    run.sources = std::move(sources);
    const std::shared_ptr<StateDb> db = project_state_db(root);
    return db && fpga_run_add(*db, run, modules);
}

}  // namespace blit
