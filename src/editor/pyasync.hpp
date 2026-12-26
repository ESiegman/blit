#pragma once
// A running Python program's asyncio tasks, as Python 3.14's
// `python -m asyncio pstree PID` prints them (read from the process
// without running anything in it): each task, what it awaits down to the
// coroutine it is suspended in, and the tasks waiting on it, as a page
// whose frames go to their lines.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PyAsyncNode {
    int depth = 0;           // (its place in the tree, from 0)
    bool task = false;       // a task "(T) name", else a frame
    std::string name;        // the task's name, or the frame's function
    std::string file;        // a frame's file ("" none)
    u32 line = 0;
};

// The tree's lines; false, and the error pstree printed (a cycle of
// awaits), when it printed none.
bool pyasync_tree(std::string_view out, std::vector<PyAsyncNode>* nodes, std::string* error);
// What pstree said, by how it ended: its tree, or the cycle it found
// (`error`). False, and why in a line, when it failed: no line of what it
// said then (a traceback's, with its indents) is taken for a task.
bool pyasync_said(int code, std::string_view out, std::string_view err, std::vector<PyAsyncNode>* nodes, std::string* error, std::string* why);
// The page: each task, the frames it is suspended in (linked: a relative
// path from `root`), and the tasks under it.
std::string pyasync_markdown(const std::vector<PyAsyncNode>& nodes, const std::string& error, long pid, const std::string& root);

}  // namespace blit
