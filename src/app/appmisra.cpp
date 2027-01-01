// "Check the code against MISRA C (cppcheck)" (misra.hpp): cppcheck's misra
// addon run over the project (its compile_commands.json, else its folder),
// vendor folders and builds left out, as a build is: each finding in the
// Problems tab. Once it ends, a page of the findings by rule.

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <thread>

#include "acceptedmarks.hpp"
#include "appaccepted.hpp"
#include "appmisra.hpp"
#include "build.hpp"
#include "cmakeproj.hpp"
#include "fsio.hpp"
#include "misra.hpp"
#include "remote.hpp"

namespace blit {

void MisraFeature::check() {
    const std::string root = workspace_.work_root();
    if (root.empty()) return status_.notify("Open a project's folder to check it against MISRA C", 1);
    if (is_remote(root)) return status_.notify("MISRA C is checked in a project on this machine", 1);
    auto in = std::make_shared<MisraInputs>();
    in->root = root;
    // Its compile_commands.json: the active build's, else the folder's or build/'s.
    in->db_dir = cmake_compile_db_dir(root, nullptr);
    if (in->db_dir.empty())
        for (const std::string& at : {root + "/build", root})
            if (fs_kind(at + "/compile_commands.json") == 1) {
                in->db_dir = at;
                break;
            }
    std::vector<std::string> names;
    for (const FsEntry& e : fs_list(root))
        if (e.dir) names.push_back(e.name);
    in->skip = misra_vendor_dirs(names, [](const std::string& n, const void* r) { return fs_kind(*static_cast<const std::string*>(r) + "/" + n) == 2; }, &root);
    if (const char* e = std::getenv("BLIT_MISRA_RULES"); e && *e) in->rule_texts = e;
    for (const char* n : {"misra.txt", "misra_rules.txt", ".misra.txt"})
        if (in->rule_texts.empty() && fs_kind(root + "/" + n) == 1) in->rule_texts = root + "/" + n;
    for (const char* n : {"cppcheck-suppressions.txt", ".cppcheck-suppressions"})
        if (in->suppressions.empty() && fs_kind(root + "/" + n) == 1) in->suppressions = root + "/" + n;
    const std::string dir = cache_dir() + "/misra";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify("MISRA C: cannot make " + dir + ": " + err, 1);
    in->addon_json = dir + "/misra.json";
    in->out = dir + "/findings.txt";
    if ((!in->rule_texts.empty() && !fs_write(in->addon_json, misra_addon_json(in->rule_texts), &err)) || !fs_write(in->out, "", &err) || !fs_write(in->out + ".info", "", &err))
        return status_.notify("MISRA C: cannot write in " + dir + ": " + err, 1);
    in->jobs = static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1u, 16u));
    tasks_.run_command(root, misra_command(*in), "MISRA C (cppcheck)", [this, in](int status) {
        if (status == TaskRunner::kClosed) return status_.notify("MISRA C: stopped, its terminal was closed", 1);
        std::string text;
        fs_read(in->out, &text, 64u << 20);
        if (status == 127) return status_.notify("cppcheck is not installed: install it from your package manager (its misra addon comes with it)", 1);
        in->status = status;
        if (status) {
            in->failure = misra_failure(text);
            status_.notify("cppcheck failed, so the code is not checked against MISRA C" + (in->failure.empty() ? std::string(" (its terminal says why)") : ": " + in->failure), 2);
        }
        panels_.open_page("MISRA C", misra_markdown(misra_tally(text, in->root), *in));
        if (!status) unused(in->root, in->out + ".info");
    });
}

// The suppressions cppcheck said matched nothing (misra.cpp keeps what it
// says besides its findings in a file), told where they are written.
void MisraFeature::unused(const std::string& root, const std::string& info) {
    tasks_.job([this, root, info](std::stop_token stop) -> std::function<void()> {
        std::string text;
        fs_read(info, &text, 64u << 20);
        std::vector<CppcheckUnused> said = cppcheck_unused(text);
        const bool any = std::ranges::any_of(said, [](const CppcheckUnused& u) { return u.id.starts_with("misra-"); });
        bool all = true;
        std::vector<Accepted> marks;
        if (any) marks = accepted_marks_under(root, stop, &all);
        return [this, root, any, said = std::move(said), marks = std::move(marks)]() mutable {
            if (any) accepted_looks().every_mark(root, std::move(marks));
            accepted_looks().put("MISRA C", cppcheck_look(root, std::move(said), true));
            accepted_tell(panels_);
        };
    });
}

}  // namespace blit
