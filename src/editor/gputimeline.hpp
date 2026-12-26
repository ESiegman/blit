#pragma once
// A GPU's kernels and copies put on a trace's timeline, one way whichever of
// rocprofv3's formats they are read from (its database, tracerocpd.cpp; its
// CSV files, tracecsv.cpp): each GPU a group with its queues under it, the
// copies a group of their own with a track for each direction, both under
// their process where the trace has several of them. What is known of a
// kernel or a copy is said in the same words and order, what is not is left
// out, and TraceAbout's counts, its use (gpuuse.hpp) and what the GPUs sent
// each other (gpulinks.hpp) are filled in from the same call. Header only.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "amdtools.hpp"
#include "amount.hpp"
#include "gpulinks.hpp"
#include "tracereaders.hpp"

namespace blit {

class GpuTimeline {
public:
    // Whose GPUs these are: a process's, in a trace of several (its group,
    // its name), else the machine's.
    struct Of {
        i32 group = -1;
        std::string process;
    };
    struct Kernel {
        u64 gpu = 0;
        std::string queue;  // "Queue 0" ("": not known)
        std::string name;
        u64 t0 = 0, t1 = 0, corr = 0;
        std::string id;         // its dispatch's number ("" where it is not known, as all of these)
        std::string registers;  // "VGPRs 64, SGPRs 32"
        std::string grid, workgroup;  // "64×64×1"
        std::optional<u64> lds, scratch;  // bytes
    };
    struct Copy {
        std::string name;  // "MEMORY_COPY_HOST_TO_DEVICE"
        u64 t0 = 0, t1 = 0, corr = 0;
        std::optional<u64> bytes;
        std::string from, to;              // in words
        u64 from_agent = 0, to_agent = 0;  // the GPU's number, where that side is one
        bool between = false;              // both are GPUs
    };

    GpuTimeline(TraceIndex* out, TraceAbout* about) : out_(out), about_(about) {}

    GpuTraffic traffic;

    void name_gpu(const Of& of, u64 gpu, const std::string& name) {
        names_[{of.process, gpu}] = name;
        if (about_->gpu.empty()) about_->gpu = name;
    }

    // A GPU as TraceAbout::use names it.
    u32 device(const Of& of, u64 gpu) { return about_->use->device((of.process.empty() ? std::string() : of.process + ", ") + "GPU " + std::to_string(gpu)); }

    void kernel(const Of& of, const Kernel& k) {
        const u32 on = queue(of, k.gpu, k.queue);
        about_->use->queue(on, device(of, k.gpu));
        std::string said;
        const auto say = [&said](const std::string& what) { said += (said.empty() ? "" : " \xC2\xB7 ") + what; };
        if (!k.id.empty()) say("dispatch " + k.id);
        if (!k.registers.empty()) say(k.registers);
        if (!k.grid.empty()) say("grid " + k.grid);
        if (!k.workgroup.empty()) say("workgroup " + k.workgroup);
        if (k.lds) say("LDS " + size_text(*k.lds));
        if (k.scratch) say("scratch " + size_text(*k.scratch));
        out_->span(on, k.t0, k.t1, k.name, k.corr, std::move(said));
        ++about_->dispatches;
    }

    void copy(const Of& of, const Copy& c) {
        const std::string name = rocm_copy_name(c.name);
        const u32 on = direction(of, name);
        const u64 bytes = c.bytes.value_or(0);
        if (GpuUse::Way way; GpuUse::way_of(name, &way))
            about_->use->copies.push_back({c.t0, c.t1, bytes, c.corr, device(of, way == GpuUse::Way::kIn ? c.to_agent : c.from_agent), on, way, false, -1});
        const std::string size = c.bytes ? size_text(bytes) : std::string();
        out_->span(on, c.t0, c.t1, name + (c.bytes ? " " + size : ""), c.corr, c.from + " \xE2\x86\x92 " + c.to + (c.bytes ? " \xC2\xB7 " + size : ""));
        ++about_->copies;
        if (c.between && c.from_agent != c.to_agent)
            traffic.copies.push_back({c.t0, c.t1, bytes, c.corr, traffic.gpu(about_->host, static_cast<u32>(c.from_agent)), traffic.gpu(about_->host, static_cast<u32>(c.to_agent)), ""});
    }

private:
    // (Under one process or none, in the same order: its GPUs, then its copies.)
    static constexpr u32 kGpus = 1000, kCopies = 2000;

    u32 queue(const Of& of, u64 gpu, const std::string& name) {
        const auto [it, first] = queues_.try_emplace({of.process, gpu, name}, 0);
        if (!first) return it->second;
        const auto [group, fresh] = gpus_.try_emplace({of.process, gpu}, 0);
        if (fresh) {
            const auto called = names_.find({of.process, gpu});
            group->second = out_->track("GPU " + std::to_string(gpu) + (called != names_.end() ? " \xC2\xB7 " + called->second : std::string()), of.group, TraceKind::kGroup, kGpus + static_cast<u32>(gpu));
        }
        return it->second = out_->track(name.empty() ? std::string("Queue") : name, static_cast<i32>(group->second), TraceKind::kQueue, static_cast<u32>(queues_.size() - 1));
    }
    u32 direction(const Of& of, const std::string& name) {
        const auto [it, first] = directions_.try_emplace({of.process, name}, 0);
        if (!first) return it->second;
        const auto [group, fresh] = copies_.try_emplace(of.process, 0);
        if (fresh) group->second = out_->track("Memory copies", of.group, TraceKind::kGroup, kCopies);
        return it->second = out_->track(name, static_cast<i32>(group->second), TraceKind::kCopy, static_cast<u32>(directions_.size() - 1));
    }

    TraceIndex* out_;
    TraceAbout* about_;
    std::map<std::pair<std::string, u64>, std::string> names_;
    std::map<std::pair<std::string, u64>, u32> gpus_;
    std::map<std::tuple<std::string, u64, std::string>, u32> queues_;
    std::map<std::string, u32> copies_;
    std::map<std::pair<std::string, std::string>, u32> directions_;
};

}  // namespace blit
