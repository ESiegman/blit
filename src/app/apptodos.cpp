// "Show the TODOs": the project's TODO, FIXME, XXX, HACK and BUG comments
// (todos.hpp), found where the project is (git grep in a repository, else
// grep -r), in the quickfix list: Enter goes to one, ]q and [q step.
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "apptodos.hpp"
#include "config.hpp"
#include "finder.hpp"
#include "todos.hpp"
#include "remote.hpp"

namespace blit {

void TodosFeature::show() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open a folder first", 1);
    std::string host, there;
    const bool far = split_remote(*root, &host, &there);
    const std::string dir = far ? there : *root;
    const bool git = !workspace_.git_root().empty();
    status_.notify("Finding the TODOs\xE2\x80\xA6");
    tasks_.host_run(host, {"sh", "-c", todo_command(git)}, dir, [this, root = *root](int code, const std::string& out, const std::string& err) {
        // (grep ends with 1 when there is nothing: any other code but 0 is that it could not look, or not everywhere.)
        const bool failed = code != 0 && code != 1;
        const size_t end = std::min(err.find('\n'), err.size());
        const std::string why = err.empty() ? "it ended with exit code " + std::to_string(code) : err.substr(0, end), more = end + 1 < err.size() ? err : std::string();
        std::vector<TodoItem> items = todo_read(out);
        FindScope scope;
        scope.leave_out(workspace_.config().search_ignore);
        std::erase_if(items, [&](const TodoItem& t) { return t.state == "done" || !scope.lets_in(t.path); });  // (done: moved there on the project board)
        if (items.empty() && failed) return status_.notify("The TODOs could not be looked for: " + why, 2, more);
        if (items.empty()) return status_.notify("No TODO, FIXME, XXX, HACK or BUG comments in " + root);
        std::vector<ResultHit> hits;
        size_t counts[5] = {};
        for (const TodoItem& t : items) {
            ResultHit h;
            h.path = root + "/" + t.path;
            h.line = t.line - 1;
            h.col = t.col;
            h.len = static_cast<u32>(t.kind.size());
            h.label = t.kind + (t.who.empty() ? std::string() : " (" + t.who + ")") + (t.text.empty() ? std::string() : ": " + t.text) + (t.state.empty() ? std::string() : " [" + t.state + "]");
            h.severity = t.kind == "FIXME" || t.kind == "BUG" ? 2 : 0;
            hits.push_back(std::move(h));
            static constexpr const char* kKinds[] = {"TODO", "FIXME", "XXX", "HACK", "BUG"};
            for (size_t k = 0; k < 5; ++k) counts[k] += t.kind == kKinds[k];
        }
        std::string title = "TODOs: " + std::to_string(items.size());
        static constexpr const char* kKinds[] = {"TODO", "FIXME", "XXX", "HACK", "BUG"};
        std::string by;
        for (size_t k = 0; k < 5; ++k)
            if (counts[k]) by += (by.empty() ? "" : ", ") + std::to_string(counts[k]) + " " + kKinds[k];
        panels_.quickfix(title + " (" + by + ")", std::move(hits));
        if (failed) status_.notify("Not every file could be looked through for TODOs: " + why, 1, more);
    });
}

}  // namespace blit
