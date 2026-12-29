// blit's own crashes (crash.cpp): written down while crash.reports is on,
// and the last run's said at the start with a button that opens it, its
// frames named. Nothing leaves this machine.

#include "appblitcrash.hpp"

#include <cstdlib>

#include "config.hpp"
#include "crash.hpp"
#include "fsio.hpp"

namespace blit {

namespace {
std::string crashes_dir() {
    const std::string c = cache_dir();
    return c.empty() ? std::string() : c + "/crashes";
}
}  // namespace

// (BLIT_CRASH_DIR: the tests' folder for them, whatever the settings say, so
// that a blit that dies in one leaves where: tests/drive/drive.py.)
void OwnCrashFeature::start() {
    const char* const tests = std::getenv("BLIT_CRASH_DIR");
    crash_watch(workspace_.config().crash_reports ? crashes_dir() : std::string(tests ? tests : ""), workspace_.version());
}

void OwnCrashFeature::offer() {
    if (!workspace_.config().crash_reports) return;
    const std::string dir = crashes_dir();
    if (dir.empty()) return;
    const std::vector<std::string> found = crash_reports_new(dir);
    if (found.empty()) return;
    const std::string last = found.back();
    std::string text;
    (void)fs_read(last, &text, 64u << 10);
    const std::string why = crash_report_why(text);
    const std::string more = found.size() > 1 ? " (and " + std::to_string(found.size() - 1) + " before)" : std::string();
    status_.notify_act("blit crashed the last time it ran" + std::string(why.empty() ? "" : " (" + why + ")") + more + ": its report is kept in " + dir +
                   ", on this machine only",
               1, "Open", [this, last] { open(last); });
}

// (On a worker: addr2line or atos names the frames, which takes as long as
// blit's debug information is large.)
void OwnCrashFeature::open(const std::string& path) {
    if (naming_) return;
    naming_ = true;
    status_.notify("Reading the crash report\xE2\x80\xA6");
    tasks_.job([this, path](std::stop_token stop) -> std::function<void()> {
        std::string why;
        const std::string readable = crash_report_readable(path, &why, stop);
        return [this, readable, why] {
            naming_ = false;
            if (readable.empty()) return status_.notify("Cannot open the crash report: " + why, 1);
            docs_.open_file(readable, true);
        };
    });
}

}  // namespace blit
