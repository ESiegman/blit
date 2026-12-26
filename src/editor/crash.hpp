#pragma once
// blit's own crashes, kept where only this machine has them (crash.reports,
// off unless turned on): a signal that ends blit (SIGSEGV, SIGBUS, SIGILL,
// SIGFPE, SIGABRT, an exception nobody caught) writes what was running (and
// the last commands run, the last frame's time and the memory: perfhud.hpp)
// into a file in the cache's crashes/ folder, and the next start offers it, its
// frames named (function, file and line) by atos or addr2line. Nothing is
// sent anywhere.

#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// The handler, from now on, writing to dir (made if it is not there).
// Again with another dir: that one. (Nothing on Windows yet.)
void crash_watch(const std::string& dir, const std::string& version);

// The reports written since the last start that are not offered yet,
// oldest first, each marked offered (so said once): their paths.
std::vector<std::string> crash_reports_new(const std::string& dir);

// What ended it, from a report: "SIGSEGV", "an exception: what() said", "".
std::string crash_report_why(std::string_view text);

// A report as a person reads it: when, what ended it, and its frames named
// where atos or addr2line can (the system's own left to the names the
// handler found). Written beside the raw one as .txt: its path ("" with why).
// A worker's call: the program that names them can take a while (`stop`
// ends it).
std::string crash_report_readable(const std::string& path, std::string* why, std::stop_token stop = {});

// For the tests: blit crashes now, as asked ("segv", "abort", "throw"; "overflow":
// a thread of its own out of stack).
[[noreturn]] void crash_now(std::string_view how);

}  // namespace blit
