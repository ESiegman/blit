// "Show which interrupts and tasks share which globals" (irqshare.hpp):
// the project's C and C++ read on a worker, the report written to the
// project's state and opened as Markdown.
#include <memory>

#include "appirqshare.hpp"
#include "archmodel.hpp"
#include "fsio.hpp"
#include "irqshare.hpp"
#include "remote.hpp"

namespace blit {

void IrqShareFeature::show() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("Shared globals: a firmware project folder on this machine", 1);
    const std::string r = *root;
    status_.notify("Reading the firmware's sources\xE2\x80\xA6");
    tasks_.job([this, r](std::stop_token) -> std::function<void()> {
        std::vector<IrqFile> files;
        for (ArchFile& f : arch_files(r)) {
            const std::string& p = f.path;
            if (p.ends_with(".c") || p.ends_with(".h") || p.ends_with(".cpp") || p.ends_with(".cc") || p.ends_with(".hpp") || p.ends_with(".cxx") || p.ends_with(".ino"))
                files.push_back({p, std::move(f.text)});
        }
        auto report = std::make_shared<IrqReport>(irq_share(files));
        return [this, r, report] {
            status_.unnotify("Reading the firmware's sources\xE2\x80\xA6");
            if (!report->files) return status_.notify("No C or C++ files in the project", 1);
            const std::string md = irq_share_markdown(*report, [&](const std::string& path, u32 line) {
                return "[" + path + ":" + std::to_string(line) + "](" + r + "/" + path + "#L" + std::to_string(line) + ")";
            });
            const std::string dir = project_state(r, "firmware");
            std::string err;
            if (!fs_mkdirs(dir, &err)) return status_.notify("Could not make " + dir + ": " + err, 1);
            const std::string path = dir + "/shared-globals.md";
            if (!fs_write(path, md, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
            if (!panels_.open_report(path, nullptr)) return;
            const size_t n = report->candidates.size();
            status_.notify(n ? std::to_string(n) + (n == 1 ? " candidate race" : " candidate races") + " among " + std::to_string(report->entries.size()) + " entry points" : "No candidate race among " + std::to_string(report->entries.size()) + " entry points");
        };
    });
}

}  // namespace blit
