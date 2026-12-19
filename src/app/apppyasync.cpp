// "Show a Python program's asyncio tasks…" (pyasync.hpp): the Python
// processes running here, the one picked read by its own Python's
// `-m asyncio pstree` (3.14 and later), the tree on a page.


#include <memory>

#include "apppyasync.hpp"
#include "build.hpp"
#include "pyasync.hpp"

namespace blit {

void PyAsyncFeature::show() {
    const std::string root = workspace_.open_folder() ? *workspace_.open_folder() : std::string();
    tasks_.host_run({}, {"sh", "-c", "ps -eo pid=,args= | grep -i '[p]ython'"}, root, [this, root](int, const std::string& out, const std::string&) {
        auto pids = std::make_shared<std::vector<long>>();
        std::vector<std::string> items;
        size_t at = 0;
        while (at < out.size()) {
            size_t nl = out.find('\n', at);
            if (nl == std::string::npos) nl = out.size();
            std::string l = out.substr(at, nl - at);
            at = nl + 1;
            const size_t s = l.find_first_not_of(' ');
            if (s == std::string::npos) continue;
            l = l.substr(s);
            const long pid = std::strtol(l.c_str(), nullptr, 10);
            if (pid <= 0 || l.find("-m asyncio") != std::string::npos) continue;
            pids->push_back(pid);
            items.push_back(l.size() > 160 ? l.substr(0, 160) + "\xE2\x80\xA6" : l);
        }
        if (items.empty()) return status_.notify("No Python program is running here", 1);
        status_.choose("Show the asyncio tasks of", std::move(items), [this, pids, root](int i) {
            if (i < 0 || static_cast<size_t>(i) >= pids->size()) return;
            const long pid = (*pids)[static_cast<size_t>(i)];
            const std::string p = std::to_string(pid);
            const std::string cmd = "exe=$(readlink /proc/" + p + "/exe 2>/dev/null || ps -o comm= -p " + p + "); [ -n \"$exe\" ] || exe=python3; "
                                    "\"$exe\" -c 'import sys; sys.exit(sys.version_info < (3, 14))' 2>/dev/null || { echo \"its Python is older than 3.14, which first has python -m asyncio pstree\" >&2; exit 3; }; "
                                    "\"$exe\" -m asyncio pstree " + p;
            tasks_.host_run({}, {"sh", "-c", cmd}, root, [this, pid, root](int code, const std::string& said, const std::string& err) {
                std::vector<PyAsyncNode> nodes;
                std::string error;
                pyasync_tree(said + err, &nodes, &error);
                if (nodes.empty() && error.empty()) {
                    std::string why = err.empty() ? said : err;
                    while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
                    if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
                    if (code == 0) return status_.notify("Process " + std::to_string(pid) + " has no asyncio tasks", 0);
                    return status_.notify("Its asyncio tasks could not be read" + (why.empty() ? std::string() : ": " + why), 1);
                }
                panels_.open_page("asyncio tasks", pyasync_markdown(nodes, error, pid, root));
            });
        });
    });
}

}  // namespace blit
