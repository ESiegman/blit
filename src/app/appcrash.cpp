// Crash dumps in a task's or a run's output decoded (crashscan.hpp): the
// ELF they are decoded against, and the program's own panic formats. The
// ELF is the board's image of the run configuration (the task's own, if it
// is one; else the one the Run button runs, else the first with a board;
// a serial tab's, the configuration whose board's port it is: appserial.cpp),
// else the newest ELF the build made (*.elf, *.axf) under the folder. It is
// read when a dump first needs it, on the thread reading the output: here,
// or from the project's machine through the connection (the agent reading
// it there is to come); and kept, with its tables as they are read, while
// it does not change.
#include <algorithm>
#include <ctime>
#include <functional>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <mutex>
#include <stop_token>

#include "appcrash.hpp"
#include "build.hpp"
#include "crashscan.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// The ELFs read, by path, with what they were when read.
struct Cached {
    std::string path;
    i64 stamp = 0;
    u64 size = 0, used = 0;
    std::shared_ptr<const AddrSource> src;
};
std::mutex g_mu;
std::vector<Cached> g_cache;
u64 g_uses = 0;
constexpr size_t kKept = 4;  // ELFs kept at once

// The newest ELFs under a folder, as full paths, newest first: walked
// here, asked of `find` there. A build's own folders are looked in
// (PlatformIO's .pio too); other hidden ones and node_modules are not.
std::vector<std::string> newest_elfs(const std::string& root, size_t most) {
    std::vector<std::string> found;
    std::string host, there;
    if (split_remote(root, &host, &there)) {
        std::string out;
        const std::string cmd =
            "find . -maxdepth 6 \\( -path '*/.*' ! -path './.pio' ! -path './.pio/*' \\) -prune -o -type f \\( -name '*.elf' -o -name '*.axf' \\) -exec ls -t {} + 2>/dev/null | head -" +
            std::to_string(most);
        if (!fs_run(root, cmd, &out, 20'000)) return {};
        std::string_view rest = out;
        while (!rest.empty()) {
            const size_t nl = rest.find('\n');
            std::string_view l = str_trim(rest.substr(0, nl), " \r");
            rest.remove_prefix(nl == std::string_view::npos ? rest.size() : nl + 1);
            if (l.starts_with("./")) l.remove_prefix(2);
            if (!l.empty()) found.push_back(root + "/" + std::string(l));
        }
        return found;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, std::string>> all;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if ((name.starts_with('.') && name != ".pio") || name == "node_modules" || it.depth() >= 5) it.disable_recursion_pending();
            continue;
        }
        if (!name.ends_with(".elf") && !name.ends_with(".axf")) continue;
        if (!it->is_regular_file(ec)) continue;
        all.emplace_back(it->last_write_time(ec), it->path().string());
    }
    std::ranges::stable_sort(all, std::ranges::greater{}, &std::pair<fs::file_time_type, std::string>::first);
    for (size_t i = 0; i < all.size() && i < most; ++i) found.push_back(std::move(all[i].second));
    return found;
}
std::string newest_elf(const std::string& root) {
    const std::vector<std::string> one = newest_elfs(root, 1);
    return one.empty() ? std::string() : one.front();
}

}  // namespace

// An ELF's tables, read now or kept from before (while its change time
// and size are the same).
std::shared_ptr<const AddrSource> elf_source(const std::string& path, std::string* why) {
    i64 stamp = 0;
    u64 size = 0;
    const bool remote = is_remote(path);
    if (remote) {
        stamp = fs_remote_stamp(path);
        if (!stamp) return *why = path + " is not there, or the connection is down", nullptr;
    } else {
        struct stat st;
        if (::stat(path.c_str(), &st) != 0) return *why = path + " is not there", nullptr;
        stamp = static_cast<i64>(st.st_mtime);
        size = static_cast<u64>(st.st_size);
    }
    {
        std::lock_guard lock(g_mu);
        for (Cached& c : g_cache)
            if (c.path == path && c.stamp == stamp && c.size == size) {
                c.used = ++g_uses;
                return c.src;
            }
    }
    std::shared_ptr<const Elf> elf;
    if (remote) {
        std::string bytes;
        if (!fs_read_whole(path, &bytes, why, Elf::kMaxFile, std::stop_token{})) return nullptr;
        std::string w;
        elf = Elf::read(std::move(bytes), &w);
        if (!elf) *why = path + ": " + w;
    } else {
        elf = Elf::read_file(path, why);
    }
    if (!elf) return nullptr;
    auto src = std::make_shared<const AddrSource>(elf);
    std::lock_guard lock(g_mu);
    std::erase_if(g_cache, [&](const Cached& c) { return c.path == path; });
    if (g_cache.size() >= kKept) g_cache.erase(std::ranges::min_element(g_cache, {}, &Cached::used));
    g_cache.push_back({path, stamp, size, ++g_uses, src});
    return src;
}

CrashOptions CrashFeature::options(const BuildTask* task, const std::string& cmd) {
    // The run configuration whose board and patterns these are.
    const BuildTask* c = task && task->config ? task : build_.board_config();
    if (!c) c = build_.run_config();
    CrashOptions o = options_of(c);
    o.quiet = CrashScan::decodes_itself(cmd);
    return o;
}

CrashOptions CrashFeature::options_of(const BuildTask* c) {
    CrashOptions o;
    o.root = workspace_.build_root();
    std::string elf;
    if (c) {
        o.patterns = c->crash;
        if (!c->board.elf.empty()) elf = c->board.elf.starts_with('/') || c->board.elf.starts_with("ssh://") ? c->board.elf : o.root + "/" + c->board.elf;
    }
    if (elf.empty() && o.root.empty()) return o;
    o.elf = [elf, root = o.root](std::string* why) -> std::shared_ptr<const AddrSource> {
        std::string path = elf;
        if (path.empty()) {
            path = newest_elf(root);
            if (path.empty()) return *why = "no ELF (*.elf, *.axf) under " + root + ", and no board elf in .blit/run.json", nullptr;
        }
        return elf_source(path, why);
    };
    return o;
}

std::function<std::vector<std::string>()> CrashFeature::elfs() {
    const std::string root = workspace_.build_root();
    std::vector<std::string> first;
    const BuildTask* const board = build_.board_config();  // (first: it may read the configurations again, and the other would be one of the old ones)
    for (const BuildTask* c : {build_.run_config(), board})
        if (c && !c->board.elf.empty()) {
            const std::string elf = c->board.elf.starts_with('/') || is_remote(c->board.elf) ? c->board.elf : root + "/" + c->board.elf;
            if (std::ranges::find(first, elf) == first.end()) first.push_back(elf);
        }
    return [root, first = std::move(first)] {
        std::vector<std::string> all = first;
        if (!root.empty())
            for (std::string& e : newest_elfs(root, 12))
                if (std::ranges::find(all, e) == all.end()) all.push_back(std::move(e));
        return all;
    };
}

void CrashFeature::core_came(std::string text) {
    std::string root = workspace_.build_root();
    if (root.empty()) root = workspace_.default_workdir();
    const std::string dir = project_state(root, "dumps");
    tasks_.job([this, dir, text = std::move(text)](std::stop_token) -> std::function<void()> {
        char when[32] = "";
        const std::time_t t = std::time(nullptr);
        std::tm tm{};
        if (::localtime_r(&t, &tm)) std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
        std::string err, file = dir + "/" + when + ".log";
        for (int i = 2; fs_kind(file) != 0 && i < 100; ++i) file = dir + "/" + when + "-" + std::to_string(i) + ".log";
        if (!fs_mkdirs(dir, &err) || !fs_write(file, text, &err)) return [this, err] { status_.notify("The board's core dump could not be kept: " + err, 1); };
        std::vector<std::string> old;
        for (const FsEntry& e : fs_list(dir))
            if (!e.dir && e.name.ends_with(".log")) old.push_back(e.name);
        std::ranges::sort(old, std::ranges::greater{});
        for (size_t i = 20; i < old.size(); ++i) ::unlink((dir + "/" + old[i]).c_str());
        return [this, file] { status_.notify_act("The board crashed and wrote a core dump, kept", 1, "Debug the core", [this, file] { debug_.debug_core({}, file); }); };
    });
}

}  // namespace blit
