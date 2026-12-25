// The GPU's commands: its code (ISA, hipify), its architectures and
// ROCm, its dumps, frame capture and parameter sweeps.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "appasm.hpp"
#include "appcapture.hpp"
#include "appgpu.hpp"
#include "appgpucheck.hpp"
#include "appgraphics.hpp"
#include "appgpurace.hpp"
#include "appomniprobe.hpp"
#include "appshader.hpp"
#include "appslurm.hpp"
#include "appvalidusage.hpp"

namespace blit {

BLIT_COMMANDS(Gpu, 2600) {
    cmds.own("Run the shader live", {}, [this] { shaders().run(); });
    cmds.own("Show the Vulkan spec's statement of the picked problem's VUID", {}, [this] { valid_usage().picked(); });
    cmds.own("Show a program's GPU code (ISA)\xE2\x80\xA6", {}, [this] { assembly().isa_binary_pick(); }).needs |= kNeedGpuCode | kNeedReady;
    cmds.own("Show another form of the GPU code", {}, [this] { assembly().isa_next_form(); }).needs |= kNeedGpuCode;
    cmds.own("Check the file's GPU kernels (divergence, barriers, spills)", {}, [this] { assembly().kernels_check(); }).needs |= kNeedGpuCode;
    cmds.own("Compare the ISA with its build before", {}, [this] { assembly().isa_compare_before(); });
    cmds.own("Compare two kernels of the ISA\xE2\x80\xA6", {}, [this] { assembly().isa_compare_kernels(); });
    cmds.own("Work out a kernel's occupancy\xE2\x80\xA6", {}, [this] { assembly().isa_occupancy(); });
    cmds.own("Work out a GPU memory access\xE2\x80\xA6", {}, [this] { assembly().gpu_access(); });
    cmds.own("Show the GPU architectures' figures", {}, [this] { assembly().gpu_specs(); }).needs |= kNeedGpu;
    cmds.own("Choose the project's ROCm\xE2\x80\xA6", {}, [this] { assembly().gpu_rocm_choose(); });
    cmds.own("Choose the GPU architectures to build for\xE2\x80\xA6", {}, [this] { assembly().gpu_archs_choose(); }).needs |= kNeedGpu;
    cmds.own("Choose the GPUs the runs see\xE2\x80\xA6", {}, [this] { assembly().gpu_devices_choose(); }).needs |= kNeedGpu;
    cmds.own("Switch clangd between the host's and the GPU's view of HIP files", {}, [this] { assembly().gpu_hip_pass_toggle(); }).needs |= kNeedGpu;
    cmds.own("Port the file from CUDA (hipify, shown first)", {}, [this] { assembly().hipify_preview(); });
    cmds.own("Look for CUDA's assumptions in the file (porting lint)", {}, [this] { assembly().port_lint(); });
    cmds.own("Check the GPU kernels' memory accesses (Omniprobe)\xE2\x80\xA6", {}, [this] { omniprobe().check(); }).needs |= kNeedGpu;
    cmds.own("Check a GPU program for memory errors and races\xE2\x80\xA6", {}, [this] { gpu_check().check(); }).needs |= kNeedGpu;
    cmds.own("Open an Omniprobe report of the GPU's memory accesses\xE2\x80\xA6", {}, [this] { omniprobe().open_pick(); }).needs |= kNeedGpu;
    cmds.own("Find races between the CPU and the GPU", {}, [this] { gpu_races().find(false); }).needs |= kNeedGpu;
    cmds.own("Find races between the CPU and the GPU with\xE2\x80\xA6", {}, [this] { gpu_races().find(true); }).needs |= kNeedGpu;
    cmds.own("Show the races between the CPU and the GPU", {}, [this] { gpu_races().show(); }).needs |= kNeedGpu;
    cmds.own("Open a report of races between the CPU and the GPU\xE2\x80\xA6", {}, [this] { gpu_races().open_pick(); }).needs |= kNeedGpu;
    cmds.own("Sweep a command over parameters\xE2\x80\xA6", {}, [this] { assembly().sweep_ask(); });
    cmds.own("Sweep a GPU kernel over parameters\xE2\x80\xA6", {}, [this] { assembly().sweep_ask(true); }).needs |= kNeedGpu;
    cmds.own("Stop the sweep", {}, [this] { assembly().sweep_stop(); });
    cmds.own("Capture a frame", {}, [this] { frame_capture().frame(); });
    cmds.own("Open a graphics capture\xE2\x80\xA6", {}, [this] { graphics().choose(); });
    cmds.own("Show a GPU graph or a frame's commands as a diagram\xE2\x80\xA6", {}, [this] { graphics().graph(); });
    cmds.own("Open a GPU dump\xE2\x80\xA6", {}, [this] { gpu_dumps().dump_pick(); }).needs |= kNeedGpu;
    cmds.own("Dump the GPU's waves", {}, [this] { gpu_dumps().dump_waves(); }).needs |= kNeedGpu;
    cmds.own("Dump a batch job's GPU waves", {}, [this] { slurm().job_dump_waves(); }).needs |= kNeedGpu;
    cmds.own("Show the GPU machine's report", {}, [this] { gpu_dumps().report(); }).needs |= kNeedGpu;
    cmds.own("Show a Triton kernel's GPU code\xE2\x80\xA6", {}, [this] { assembly().triton_pick(); }).needs |= kNeedGpu;
    cmds.own("Follow a Triton kernel through its compile\xE2\x80\xA6", {}, [this] { assembly().triton_pick(true); }).needs |= kNeedGpu;
    cmds.own("Show another stage of the Triton kernel's compile\xE2\x80\xA6", {}, [this] { assembly().triton_stage_pick(); }).needs |= kNeedGpu;
    cmds.own("Show the next stage of the Triton kernel's compile", {}, [this] { assembly().triton_stage_step(1); }).needs |= kNeedGpu;
    cmds.own("Show the stage before of the Triton kernel's compile", {}, [this] { assembly().triton_stage_step(-1); }).needs |= kNeedGpu;
}

}  // namespace blit
