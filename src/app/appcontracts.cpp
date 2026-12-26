// "Show the contracts and thread rules" (contracts.hpp): the project's C and
// C++ read on workers, less the folders of code that isn't its own; the page
// opened as Markdown, and the calls that break a rule put in Problems.
#include "appcontracts.hpp"

#include <algorithm>
#include <atomic>
#include <memory>
#include <thread>

#include "archmodel.hpp"
#include "contracts.hpp"
#include "fsio.hpp"
#include "misra.hpp"
#include "remote.hpp"
#include "threadstart.hpp"

namespace blit {
namespace {

constexpr const char* kReading = "Reading the project's contracts and thread rules\xE2\x80\xA6";

bool c_or_cpp(const std::string& path) {
    static constexpr std::string_view kEndings[] = {".c", ".h", ".cc", ".hh", ".cpp", ".hpp", ".cxx", ".hxx", ".c++", ".h++", ".C", ".H", ".ino", ".inl", ".ipp", ".tpp", ".cppm", ".ixx"};
    return std::ranges::any_of(kEndings, [&](std::string_view e) { return path.ends_with(e); });
}

}  // namespace

void ContractsFeature::show(bool front) {
    const std::string root = workspace_.work_root();
    if (root.empty()) return status_.notify("Open a project's folder to see its contracts and thread rules", 1);
    if (is_remote(root)) return status_.notify("Contracts and thread rules are read in a project on this machine", 1);
    std::string only;
    if (front) {
        const std::string path = docs_.front_path();
        if (path.empty() || !c_or_cpp(path)) return status_.notify("Contracts and thread rules: open a C or C++ file", 1);
        if (!path.starts_with(root + "/")) return status_.notify("Contracts and thread rules: the file is outside the project's folder", 1);
        only = path.substr(root.size() + 1);
    }
    if (busy_) return status_.notify("The contracts and thread rules are being read already", 1);
    busy_ = true;
    status_.notify(kReading);
    tasks_.job([this, root, only](std::stop_token stop) -> std::function<void()> {
        std::vector<std::string> names;
        for (const FsEntry& e : fs_list(root))
            if (e.dir) names.push_back(e.name);
        const std::vector<std::string> skip = misra_vendor_dirs(names, [](const std::string& n, const void* r) { return fs_kind(*static_cast<const std::string*>(r) + "/" + n) == 2; }, &root);
        std::vector<ArchFile> texts = arch_files(root);
        std::erase_if(texts, [&](const ArchFile& f) { return !c_or_cpp(f.path) || (f.path != only && std::ranges::any_of(skip, [&](const std::string& d) { return f.path.starts_with(d + "/"); })); });
        std::vector<std::shared_ptr<const ContractFile>> files(texts.size());
        {
            std::atomic<size_t> next = 0;
            const auto work = [&] {
                for (size_t i = next++; i < texts.size() && !stop.stop_requested(); i = next++) files[i] = contract_file(std::move(texts[i].path), std::move(texts[i].text));
            };
            std::vector<std::jthread> workers;
            for (unsigned n = std::clamp(std::thread::hardware_concurrency(), 2u, 8u) / 2; n > 1; --n) workers.push_back(jthread_start(work));
            work();
        }
        if (stop.stop_requested()) return [] {};
        const ContractReport report = contracts_read(files);
        auto page = std::make_shared<std::string>(contract_page(report, root, only));
        auto found = std::make_shared<std::vector<BuildProblem>>(contract_problems(report, root));
        const size_t rules = report.functions.size() + report.data.size(), read = files.size();
        return [this, page, found, rules, read, only] {
            busy_ = false;
            status_.unnotify(kReading);
            if (problems_) build_.forget_problems(problems_);  // (its last ones, which these replace)
            problems_ = 0;
            if (!read) return status_.notify("No C or C++ files in the project", 1);
            panels_.open_page(only.empty() ? "Contracts and thread rules" : "Contracts: " + only.substr(only.rfind('/') + 1), *page);
            if (!found->empty()) panels_.problems(&problems_, "Contracts", *found);
            const std::string among = std::to_string(rules) + (rules == 1 ? " function or variable" : " functions and variables") + " with rules";
            status_.notify(!rules ? "No function here says a precondition, an error or a thread rule" : found->empty() ? "No call was seen to break a rule: " + among : std::to_string(found->size()) + (found->size() == 1 ? " broken contract or thread rule" : " broken contracts and thread rules") + ", in Problems");
        };
    });
}

}  // namespace blit
