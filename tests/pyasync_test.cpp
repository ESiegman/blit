// A Python program's asyncio tasks (pyasync.hpp): pstree's tree read, and
// the page.
#include <cstdio>
#include <string>

#include "pyasync.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Python 3.14's documentation's example (asyncio-tools), cut short.
static const char* kTree =
    "\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80 (T) Task-1\n"
    "    \xE2\x94\x94\xE2\x94\x80\xE2\x94\x80  main example.py:12\n"
    "        \xE2\x94\x94\xE2\x94\x80\xE2\x94\x80  TaskGroup.__aexit__ Lib/asyncio/taskgroups.py:75\n"
    "            \xE2\x94\x9C\xE2\x94\x80\xE2\x94\x80 (T) Sundowning\n"
    "            \xE2\x94\x82   \xE2\x94\x94\xE2\x94\x80\xE2\x94\x80  album example.py:7\n"
    "            \xE2\x94\x94\xE2\x94\x80\xE2\x94\x80 (T) Aqua Regia\n"
    "                \xE2\x94\x94\xE2\x94\x80\xE2\x94\x80  sleep /usr/lib/python3.14/asyncio/tasks.py:702\n";

int main() {
    std::vector<PyAsyncNode> nodes;
    std::string error;
    check("read", pyasync_tree(kTree, &nodes, &error) ? "ok" : "no", "ok");
    std::string got;
    for (const PyAsyncNode& n : nodes) got += std::to_string(n.depth) + (n.task ? " T " : " f ") + n.name + (n.file.empty() ? "" : " @" + n.file + ":" + std::to_string(n.line)) + "; ";
    check("the tree", got,
          "0 T Task-1; 1 f main @example.py:12; 2 f TaskGroup.__aexit__ @Lib/asyncio/taskgroups.py:75; 3 T Sundowning; 4 f album @example.py:7; 3 T Aqua Regia; 4 f sleep @/usr/lib/python3.14/asyncio/tasks.py:702; ");
    const std::string md = pyasync_markdown(nodes, error, 4242, "/p");
    check("the page", md.substr(md.find("- **Task-1**")),
          "- **Task-1**\n  - `main` [example.py:12](/p/example.py#L12)\n    - `TaskGroup.__aexit__` [Lib/asyncio/taskgroups.py:75](/p/Lib/asyncio/taskgroups.py#L75)\n"
          "      - **Sundowning**\n        - `album` [example.py:7](/p/example.py#L7)\n      - **Aqua Regia**\n"
          "        - `sleep` [/usr/lib/python3.14/asyncio/tasks.py:702](/usr/lib/python3.14/asyncio/tasks.py#L702)\n");
    check("how many", md.substr(0, md.find(',')), "# asyncio tasks of process 4242\n\n3 tasks");
    check("a cycle", pyasync_tree("ERROR: await-graph contains cycles - cannot print a tree!\n\ncycle: Task-2 \xE2\x86\x92 Task-3 \xE2\x86\x92 Task-2\n", &nodes, &error) ? "read" : error,
          "ERROR: await-graph contains cycles - cannot print a tree!\ncycle: Task-2 \xE2\x86\x92 Task-3 \xE2\x86\x92 Task-2");
    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("pyasync: all passed\n");
    return 0;
}
