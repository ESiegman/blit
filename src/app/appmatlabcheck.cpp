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
#include "strutil.hpp"

namespace blit {

void MatlabCheckFeature::look(const std::string& path) {
    if (!path.ends_with(".m")) return;
    const std::string full = full_path(path);
    const Doc* doc = nullptr;
    for (const Doc* d : docs_.open_docs())
        if ((d->ed.path == path || full_path(d->ed.path) == full) && !d->loading) doc = d;
    if (!doc) return;
    gone(full);
    if (!workspace_.config().matlab_checks || docs_.doc_language(*doc) != "matlab") return;
    std::vector<MatlabCheck> found = matlab_checks(doc->ed.buf.text(0, doc->ed.buf.size()));
    if (found.empty()) return;
    Set& set = sets_[full];
    set.doc = doc->id, set.revision = doc->ed.revision(), set.found = std::move(found);
    show(full, set);
}

// What was found put in the Problems tab, in place of what was there of the
// file, but for what MATLAB's checker said of the same text.
void MatlabCheckFeature::show(const std::string& path, Set& set) {
    const auto it = said_.find(set.doc);
    std::vector<BuildProblem> rows;
    for (MatlabCheck& c : matlab_unsaid(set.found, it != said_.end() && it->second.revision == set.revision ? it->second.what : MatlabSays{})) {
        BuildProblem b;
        b.path = path, b.line = c.line, b.col = c.col, b.severity = 2, b.message = std::move(c.message), b.code = std::move(c.id);
        rows.push_back(std::move(b));
    }
    if (set.id) build_.forget_problems(std::exchange(set.id, 0));
    if (rows.empty()) return;
    set.id = layout_.new_id();
    build_.build_crashes(set.id, "Checks " + std::string(path_base(path)), std::move(rows));
}

void MatlabCheckFeature::said(const Doc& doc, MatlabSays what) {
    std::erase_if(said_, [&](const auto& s) { return !docs_.find_doc(s.first); });
    Said& s = said_[doc.id];
    if (s.revision == doc.ed.revision() && s.what == what) return;
    s.revision = doc.ed.revision(), s.what = std::move(what);
    for (auto& [path, set] : sets_)
        if (set.doc == doc.id && set.revision == s.revision) show(path, set);
}

void MatlabCheckFeature::gone(const std::string& path) {
    const auto it = sets_.find(full_path(path));
    if (it == sets_.end()) return;
    if (it->second.id) build_.forget_problems(it->second.id);
    sets_.erase(it);
}

}  // namespace blit
