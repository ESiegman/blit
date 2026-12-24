// A MATLAB file checked as it is opened and saved (appmatlabcheck.hpp):
// its text, as its tab has it, read by matlab_checks, and what that finds
// put in the Problems tab. A file on another machine is checked the same,
// once its text is here.
#include "appmatlabcheck.hpp"

#include <utility>
#include <vector>

#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "matlabcheck.hpp"
#include "strutil.hpp"

namespace blit {

void MatlabCheckFeature::look(const std::string& path) {
    if (!path.ends_with(".m")) return;
    const std::string full = full_path(path);
    const Doc* doc = nullptr;
    for (const Doc* d : docs_.open_docs())
        if ((d->ed.path == path || full_path(d->ed.path) == full) && !d->loading) doc = d;
    if (!doc) return;
    std::vector<BuildProblem> found;
    if (workspace_.config().matlab_checks && docs_.doc_language(*doc) == "matlab")
        for (MatlabCheck& c : matlab_checks(doc->ed.buf.text(0, doc->ed.buf.size()))) {
            BuildProblem b;
            b.path = full, b.line = c.line, b.col = c.col, b.severity = 2, b.message = std::move(c.message), b.code = std::move(c.id);
            found.push_back(std::move(b));
        }
    gone(full);
    if (found.empty()) return;
    u64& id = sets_[full];
    id = layout_.new_id();
    build_.build_crashes(id, "Checks " + std::string(path_base(full)), std::move(found));
}

void MatlabCheckFeature::gone(const std::string& path) {
    const auto it = sets_.find(full_path(path));
    if (it == sets_.end()) return;
    build_.forget_problems(it->second);
    sets_.erase(it);
}

}  // namespace blit
