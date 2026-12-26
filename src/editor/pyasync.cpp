#include "pyasync.hpp"

#include <cstdlib>

namespace blit {

bool pyasync_tree(std::string_view out, std::vector<PyAsyncNode>* nodes, std::string* error) {
    nodes->clear();
    error->clear();
    size_t at = 0;
    while (at < out.size()) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        if (l.starts_with("ERROR:") || l.starts_with("cycle:")) {
            *error += (error->empty() ? "" : "\n") + std::string(l);
            continue;
        }
        // The tree's drawing: "│   ", "    ", "├── ", "└── " (each 4 columns; the box characters 3 bytes each).
        int cols = 0;
        size_t i = 0;
        while (i < l.size()) {
            if (l[i] == ' ') ++i, ++cols;
            else if (l.substr(i).starts_with("\xE2\x94\x82") || l.substr(i).starts_with("\xE2\x94\x9C") || l.substr(i).starts_with("\xE2\x94\x94") || l.substr(i).starts_with("\xE2\x94\x80")) i += 3, ++cols;
            else break;
        }
        if (i >= l.size() || cols < 4) continue;
        std::string_view rest = l.substr(i);
        PyAsyncNode n;
        n.depth = cols / 4 - 1;
        if (rest.starts_with("(T) ")) {
            n.task = true;
            n.name = std::string(rest.substr(4));
        } else {
            // "main example.py:12": the function, then its file and line.
            // (The function's name has no space; the file's may.)
            const size_t sp = rest.find(' ');
            const std::string_view where = sp == std::string_view::npos ? std::string_view() : rest.substr(sp + 1);
            const size_t colon = where.rfind(':');
            if (colon != std::string_view::npos && colon + 1 < where.size()) {
                n.name = std::string(rest.substr(0, sp));
                n.file = std::string(where.substr(0, colon));
                n.line = static_cast<u32>(std::strtoul(std::string(where.substr(colon + 1)).c_str(), nullptr, 10));
            } else {
                n.name = std::string(rest);
            }
        }
        nodes->push_back(std::move(n));
    }
    return error->empty() || !nodes->empty();
}

bool pyasync_said(int code, std::string_view out, std::string_view err, std::vector<PyAsyncNode>* nodes, std::string* error, std::string* why) {
    why->clear();
    if (code == 0) return pyasync_tree(out, nodes, error), true;
    // (A cycle is said as an error, with its lines; what else is there, a
    // traceback say, is why there is no tree, and none of it is one.)
    std::vector<PyAsyncNode> none;
    pyasync_tree(std::string(out) + "\n" + std::string(err), &none, error);
    nodes->clear();
    if (error->find("cycle:") != std::string::npos) return true;
    error->clear();
    std::string_view last = err.find_first_not_of(" \r\n") == std::string_view::npos ? out : err;
    while (!last.empty() && (last.back() == '\n' || last.back() == '\r' || last.back() == ' ')) last.remove_suffix(1);
    *why = std::string(last.substr(last.find_last_of("\r\n") + 1));  // (npos + 1: all of it)
    return false;
}

std::string pyasync_markdown(const std::vector<PyAsyncNode>& nodes, const std::string& error, long pid, const std::string& root) {
    std::string md = "# asyncio tasks of process " + std::to_string(pid) + "\n\n";
    if (!error.empty()) {
        md += "**pstree found a cycle of awaits** (tasks waiting on each other: none can go on):\n\n```\n" + error + "\n```\n\n";
        if (nodes.empty()) return md;
    }
    size_t tasks = 0;
    for (const PyAsyncNode& n : nodes) tasks += n.task;
    md += std::to_string(tasks) + (tasks == 1 ? " task" : " tasks") +
          ", each with the coroutines it is suspended in (the innermost last) and, under them, the tasks it waits on.\n\n";
    for (const PyAsyncNode& n : nodes) {
        md += std::string(static_cast<size_t>(n.depth) * 2, ' ') + "- ";
        if (n.task) {
            md += "**" + n.name + "**\n";
            continue;
        }
        std::string path = n.file;
        if (!path.empty() && path[0] != '/' && !root.empty()) path = root + "/" + path;
        const bool plain = path.find_first_of(" \t()") == std::string::npos;  // (a link would end at the first of them)
        md += n.file.empty() ? "`" + n.name + "`\n" : "`" + n.name + "` [" + n.file + ":" + std::to_string(n.line) + "](" + (plain ? "" : "<") + path + "#L" + std::to_string(n.line) + (plain ? ")\n" : ">)\n");
    }
    return md;
}

}  // namespace blit
