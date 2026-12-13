#pragma once
// Which interrupts and tasks share which globals (the research notes' A7,
// after SDRacer, Wang et al., 2023): a firmware's C sources read for its
// entry points (interrupt handlers, main, RTOS tasks and the callbacks an
// interrupt calls), the functions each reaches by its calls, and the
// globals each reads and writes on the way, with whether interrupts were
// off (a critical section) or a mutex was held where it did. A global an
// interrupt writes and a task reads with interrupts on, or the like, is a
// candidate race: candidates, not proof, since the sources are read by
// their words (no preprocessor, no types, calls through pointers unseen).
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct IrqFile {
    std::string path;  // as said in the report (relative to the project)
    std::string text;
};

struct IrqEntry {
    std::string name;
    enum Kind : u8 { kIsr, kTask, kMain } kind = kMain;
    std::string why;   // "an interrupt handler's name", "xTaskCreate at app.c:40", ...
    std::string path;  // where it is defined
    u32 line = 0;
};

struct IrqGlobal {
    std::string name, path;
    u32 line = 0;
    bool is_volatile = false, atomic = false;
};

// One entry point's use of one global: read, written, and the first
// access with interrupts on (and with no mutex) on some path, where.
struct IrqUse {
    bool read = false, write = false;
    bool open_read = false, open_write = false;      // (interrupts on)
    bool bare_read = false, bare_write = false;      // (interrupts on and no mutex held)
    std::string at_path, via;  // the first open access's file and the calls to it ("main > update")
    u32 at_line = 0;
};

struct IrqCandidate {
    std::string global;
    std::string what;  // in words
    std::string path;
    u32 line = 0;
    bool weak = false;  // (worth a look rather than likely: a torn read, ISRs' priorities)
};

struct IrqReport {
    std::vector<IrqEntry> entries;
    std::vector<IrqGlobal> globals;           // (those two or more entry points use)
    std::vector<std::vector<IrqUse>> uses;    // [entry][global]
    std::vector<IrqCandidate> candidates;
    u32 functions = 0, files = 0;
};

IrqReport irq_share(const std::vector<IrqFile>& files);
// As Markdown, links made by `link(path, line)`.
std::string irq_share_markdown(const IrqReport& r, const std::function<std::string(const std::string&, u32)>& link);

}  // namespace blit
