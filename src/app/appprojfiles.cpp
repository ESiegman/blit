// "Open a project settings file…": the list of the files blit reads from
// the project's .blit folder (projectfiles.hpp says which, and whether each
// can be read). They are read on a worker as the list is asked for, so it
// says what is so now.
#include "appprojfiles.hpp"

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "fsio.hpp"
#include "inputaccess.hpp"
#include "remote.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "trust.hpp"
#include "workspace.hpp"

namespace blit {

namespace {

const char* const kReading = "Reading the project's .blit folder\xE2\x80\xA6";

}  // namespace

void ProjectFilesFeature::pick() {
    const std::string* open = workspace_.open_folder();
    if (!open) return status_.notify("Open the project's folder first", 1);
    const std::string root = *open;
    if (is_remote(root)) status_.notify(kReading);
    tasks_.job([this, root](std::stop_token stop) -> std::function<void()> {
        std::vector<ProjectFileRow> rows;
        std::string why;
        const bool looked = project_files(root, stop, &rows, &why);
        return [this, root, rows = std::move(rows), looked, why]() mutable {
            status_.unnotify(kReading);
            if (!looked) return why.empty() ? void() : status_.notify("Cannot look at the project's settings files: " + why, 1);
            size_t wide = 0;
            for (const ProjectFileRow& r : rows) wide = std::max(wide, r.path.size());
            std::vector<std::string> items, notes, reasons;
            for (const ProjectFileRow& r : rows) {
                items.push_back(r.path + std::string(wide - r.path.size() + 2, ' ') + r.what);
                notes.emplace_back(r.state == FileIs::kRead ? "present" : r.state == FileIs::kAbsent ? "absent" : "broken");
                reasons.push_back(r.state == FileIs::kBroken ? r.why : r.state == FileIs::kAbsent ? "Enter makes it from a template" : "");
            }
            status_.choose("The project's settings files", std::move(items), [this, root, rows = std::move(rows)](int i) {
                if (i >= 0 && static_cast<size_t>(i) < rows.size()) open_row(root, rows[static_cast<size_t>(i)]);
            });
            status_.find_notes(std::move(notes));
            status_.find_reasons(std::move(reasons));
        };
    });
}

void ProjectFilesFeature::open_row(const std::string& root, const ProjectFileRow& row) {
    if (row.state == FileIs::kAbsent) return make(root, row);
    const std::string path = root + "/" + row.path;
    if (row.state == FileIs::kRead) return void(docs_.open_file(path));
    if (fs_kind(path) != 1) return status_.notify(row.path + ": " + row.why, 1);
    if (row.line) docs_.open_at(path, row.line - 1, 0);
    else docs_.open_file(path);
    status_.notify(row.path + ": " + row.why, 1);
}

// One that is not there: made by the command that knows the project, else
// from its template. What somebody else has made meanwhile is only opened.
void ProjectFilesFeature::make(const std::string& root, const ProjectFileRow& row) {
    const std::string path = root + "/" + row.path;
    if (row.kind->command && !is_remote(root) && input_.command_by_title(row.kind->command)) return;
    tasks_.job([this, root, row, path](std::stop_token) -> std::function<void()> {
        std::string why;
        const bool there = fs_kind(path, &why) != 0;
        const bool made = !there && why.empty() && fs_mkdirs(root + "/.blit", &why) && fs_write(path, row.kind->first(), &why);
        return [this, root, row, path, there, made, why] {
            if (!there && !made) return status_.notify("Could not make " + row.path + ": " + why, 1);
            // (A script made here is the user's own: it does not wait to be looked at.)
            if (made && !is_remote(root))
                if (const FolderScripts now = folder_scripts(root); now.contains(row.path)) folder_scripts_approve(root, {{row.path, now.at(row.path)}});
            docs_.open_file(path);
            if (made) status_.notify("Made " + row.path + " from a template, to fill in");
        };
    });
}

}  // namespace blit
