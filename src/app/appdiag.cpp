// What blit says about itself: what it is doing and how much memory it
// holds (the self-diagnostics view, with the log of what held the main
// thread too long), what it has asked of the network, and the language
// servers (each one's state and log, the files they could not read).
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach/mach.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <set>
#include <utility>

#include "amount.hpp"
#include "appdiag.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "netlog.hpp"

namespace blit {

// ---------------------------------------------------------------- the slow-operation log

void DiagFeature::slow_note(const std::string& what, u64 ns) {
    const double ms = static_cast<double>(ns) * 1e-6;
    if (ms < static_cast<double>(workspace_.config().slow_ms)) return;
    if (slow_ops_.size() >= 200) slow_ops_.erase(slow_ops_.begin());
    const i64 when = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    slow_ops_.push_back({when, ms, what});
}

// ---------------------------------------------------------------- the self-diagnostics view

// This process's resident memory, in bytes (0: not known here).
u64 resident_bytes() {
#if defined(__APPLE__)
    mach_task_basic_info info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) return info.resident_size;
    return 0;
#else
    std::string text;
    if (!fs_read("/proc/self/statm", &text, 4096)) return 0;
    unsigned long long size = 0, rss = 0;
    if (std::sscanf(text.c_str(), "%llu %llu", &size, &rss) != 2) return 0;
    return rss * static_cast<u64>(::sysconf(_SC_PAGESIZE));
#endif
}

// Its own memory: resident and not a file's pages mapped (which the system
// takes back as it needs; a large file opened is mostly those): the
// footprint Activity Monitor shows on a Mac, RssAnon + RssShmem on Linux.
u64 own_memory_bytes() {
#if defined(__APPLE__)
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) return info.phys_footprint;
    return 0;
#else
    std::string text;
    if (!fs_read("/proc/self/status", &text, 65536)) return 0;
    u64 kb = 0;
    for (const char* key : {"RssAnon:", "RssShmem:"})
        if (const size_t at = text.find(key); at != std::string::npos) kb += std::strtoull(text.c_str() + at + std::strlen(key), nullptr, 10);
    return kb * 1024;
#endif
}

// The most it has been resident since it started (getrusage's).
u64 peak_resident_bytes() {
    rusage u{};
    if (::getrusage(RUSAGE_SELF, &u) != 0) return 0;
#if defined(__APPLE__)
    return static_cast<u64>(u.ru_maxrss);  // (bytes there)
#else
    return static_cast<u64>(u.ru_maxrss) * 1024;  // (KB here)
#endif
}

namespace {

std::string clock_of(i64 ms) {
    const std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm tm{};
    char b[16] = "";
    if (::localtime_r(&t, &tm)) std::strftime(b, sizeof b, "%H:%M:%S", &tm);
    return b;
}

}  // namespace

std::string DiagFeature::state_text() {
    std::string out = "blit's own state\n\n";
    const u64 rss = resident_bytes();
    const u64 own = own_memory_bytes();
    out += "Memory in use (resident): " + (rss ? size_text(rss) : std::string("not known here")) + (own ? ", its own " + size_text(own) + " (the rest is files' pages, mapped)" : std::string()) + "\n";
    // (Each part's share, where it is cheap to know: estimates.)
    u64 text_bytes = 0;
    size_t docs = 0, terms = 0, pictures = 0, tables = 0, waves = 0, pdfs = 0, profiles = 0;
    std::set<const Doc*> seen;
    layout_.each_tab([&](Doc& t, bool) {
        const Doc* const d = &t;
        if (!seen.insert(d).second) return;
        ++docs;
        text_bytes += d->ed.buf.size();
        terms += d->term != nullptr;
        pictures += d->image != nullptr;
        tables += d->table != nullptr;
        waves += d->wave != nullptr;
        pdfs += d->pdf != nullptr;
        profiles += d->prof != nullptr;
    });
    out += "  open tabs: " + std::to_string(docs) + ", their text " + size_text(text_bytes) + " (and as much again for undo, at most)\n";
    out += "  terminals: " + std::to_string(terms) + ", pictures: " + std::to_string(pictures) + ", PDFs: " + std::to_string(pdfs) + ", tables: " + std::to_string(tables) +
           ", waves: " + std::to_string(waves) + ", profiles: " + std::to_string(profiles) + "\n";
    if (u64 lua = 0; scripts_.lua_memory(&lua)) out += "  Lua (init.lua and plugins): " + size_text(lua) + "\n";
    const std::vector<Lsp::ServerRow> servers = code_.language_servers().server_rows();
    out += "  language servers: " + std::to_string(servers.size()) + " (programs of their own: their memory is theirs)\n";
    out += "\nWorking in the background (Stop a background job\xE2\x80\xA6 stops one):\n";
    const std::vector<std::pair<std::string, bool>> jobs = session_.jobs_working();
    if (jobs.empty()) out += "  nothing\n";
    for (const auto& [what, stoppable] : jobs) out += "  " + what + (stoppable ? "  (can be stopped)" : "") + "\n";
    char limit[32];
    std::snprintf(limit, sizeof limit, "%g", static_cast<double>(workspace_.config().slow_ms));
    out += "\nSlow operations on the main thread (over diag.slow_ms, " + std::string(limit) + " ms), newest first:\n";
    if (slow_ops_.empty()) out += "  none\n";
    for (auto it = slow_ops_.rbegin(); it != slow_ops_.rend(); ++it) {
        char ms[32];
        std::snprintf(ms, sizeof ms, "%7.0f ms", it->ms);
        out += "  " + clock_of(it->when_ms) + "  " + ms + "  " + it->what + "\n";
    }
    out += "\nRequests to the network this run: " + std::to_string(net_log_entries().size()) + " (Show the network log)\n";
    return out;
}

void DiagFeature::state_show() { layout_.text_tab("blit's own state", state_text()); }

// ---------------------------------------------------------------- the network log

std::string DiagFeature::net_log_text() {
    std::string out =
        "What blit itself asked of the network this run, oldest first. blit sends no telemetry and has no account; the manual's \"The network\" says "
        "what each of these is and how to turn it off. (Kept across runs in " + cache_dir() + "/network.log.)\n\n";
    const std::vector<NetRequest> all = net_log_entries();
    if (all.empty()) out += "Nothing yet.\n";
    for (const NetRequest& r : all) out += clock_of(r.when_ms) + "  " + r.what + "  " + r.where + "\n";
    return out;
}

void DiagFeature::net_log_show() { layout_.text_tab("Network log", net_log_text()); }

// ---------------------------------------------------------------- the language servers

std::string DiagFeature::servers_text() {
    std::string out = "Language servers\n\n";
    const Lsp& lsp = code_.language_servers();
    const std::vector<Lsp::ServerRow> rows = lsp.server_rows();
    if (rows.empty()) out += "None running.\n";
    for (const Lsp::ServerRow& r : rows) {
        out += r.shown + "  " + r.state + "  " + std::to_string(r.docs) + (r.docs == 1 ? " file" : " files") + ", " + std::to_string(r.errors) +
               (r.errors == 1 ? " error" : " errors") + "\n";
        out += "  project: " + r.root + "\n  program: " + r.program + "\n  log: " + Lsp::log_path(r.name) + "\n";
        const std::vector<std::pair<std::string, std::string>> bad = lsp.fatal_files(r.shown);
        if (!bad.empty()) out += "  could not read " + std::to_string(bad.size()) + (bad.size() == 1 ? " file" : " files") + " whole (Show the files the language servers could not read)\n";
    }
    // (This machine's that went, by project: stopped by themselves, or would not start.)
    bool said = false;
    for (const Lsp::Down& d : lsp.downs()) {
        if (d.crashed && !d.held && d.due) continue;  // (started again)
        if (!said) out += "\nStopped, or would not start (Restart this file's language server, or the status bar's mark, tries one again):\n";
        said = true;
        out += "  " + d.shown + "  " + (!d.crashed ? "would not start" : d.by_hand ? "stopped, until you start it again" : d.held ? "stopped " + std::to_string(d.at.size()) + " times, held back" : "stopped, starting again") +
               (d.why.empty() || d.by_hand ? "" : " (" + d.why + ")") + "\n  project: " + d.root + "\n  log: " + Lsp::log_path(d.name) + "\n";
    }
    std::vector<std::string> failed = code_.lsp_failed();
    std::erase_if(failed, [](const std::string& f) { return f.find('@') == std::string::npos; });  // (another machine's, by name: this one's are above)
    if (!failed.empty()) {
        out += "\nWould not start, or stopped working (Restart the language server tries them again):\n";
        for (const std::string& f : failed) out += "  " + f + "  log: " + Lsp::log_path(f.substr(0, f.find('@'))) + "\n";
    }
    out += "\nA server's log: Show a language server's log\xE2\x80\xA6  The file's own started again: Restart this file's language server. All of them: Restart the language server.  One stopped, or started again: Stop or start a language server\xE2\x80\xA6\n";
    return out;
}

void DiagFeature::servers_show() { layout_.text_tab("Language servers", servers_text()); }

// Each server running (and each that failed): its log, opened.
void DiagFeature::servers_choose() {
    std::vector<std::string> names;
    for (const Lsp::ServerRow& r : code_.language_servers().server_rows())
        if (std::ranges::find(names, r.name) == names.end()) names.push_back(r.name);
    for (const std::string& f : code_.lsp_failed())
        if (const std::string n = f.substr(0, f.find('@')); std::ranges::find(names, n) == names.end()) names.push_back(n);
    if (names.empty()) return status_.notify("No language server has run yet");
    status_.choose("A language server's log", names, [this, names](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        const std::string path = Lsp::log_path(names[static_cast<size_t>(i)]);
        if (fs_kind(path) != 1) return status_.notify("No log of " + names[static_cast<size_t>(i)] + " yet", 1);
        docs_.open_file(path, true);
    });
}

namespace {

// The end of a log, 4 MB of it at most, from its first whole line there
// (what is said last is what is asked for); where that line starts in *log.
std::pair<bool, size_t> log_tail(const std::string& path, std::string* log) {
    constexpr u64 kTail = 4u << 20;
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return {false, 0};
    const u64 size = static_cast<u64>(st.st_size), from = size > kTail ? size - kTail : 0;
    std::string why;
    if (!fs_read_range(path, from, kTail, kTail, log, &why, {})) return {false, 0};
    if (!from) return {true, 0};
    const size_t nl = log->find('\n');
    return {true, nl == std::string::npos ? log->size() : nl + 1};
}

}  // namespace

// The files the servers could not read whole (fatal errors), and what
// their logs say went wrong (clangd's "E[...]" lines, an "error" a server
// logged), the last of them.
std::string DiagFeature::failures_text() {
    std::string out = "Files the language servers could not read\n\n";
    size_t any = 0;
    const Lsp& lsp = code_.language_servers();
    for (const Lsp::ServerRow& r : lsp.server_rows()) {
        const std::vector<std::pair<std::string, std::string>> bad = lsp.fatal_files(r.shown);
        std::vector<std::string> said;
        std::string log;
        if (const auto [read, start] = log_tail(Lsp::log_path(r.name), &log); read) {
            for (size_t at = start; at < log.size();) {
                size_t nl = log.find('\n', at);
                if (nl == std::string::npos) nl = log.size();
                const std::string_view l(log.data() + at, nl - at);
                at = nl + 1;
                if (l.starts_with("E[") || l.starts_with("[error]") || l.find("Failed to compile") != std::string_view::npos ||
                    l.find("Failed to prepare") != std::string_view::npos)
                    said.emplace_back(l.substr(0, 300));
            }
            if (said.size() > 30) said.erase(said.begin(), said.end() - 30);
        }
        if (bad.empty() && said.empty()) continue;
        out += r.shown + " (" + r.root + ")\n";
        for (const auto& [path, why] : bad) out += "  " + path + "\n      " + why.substr(0, why.find('\n')) + "\n";
        if (!said.empty()) {
            out += "  its log's errors (the last " + std::to_string(said.size()) + "):\n";
            for (const std::string& l : said) out += "    " + l + "\n";
        }
        ++any;
    }
    if (!any) out += "None: every file the servers were given was read (as far as they say).\n";
    return out;
}

void DiagFeature::failures_show() { layout_.text_tab("Files not read", failures_text()); }

}  // namespace blit
