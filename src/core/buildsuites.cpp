// Compilers' test suites in an output, a line at a time (BuildScan's, beside
// buildtests.cpp's frameworks): lit's results ("FAIL: LLVM ::
// CodeGen/RISCV/add.ll (12 of 300)") and its count at the end, and
// DejaGnu's ("FAIL: gcc.dg/pr1.c (test for excess errors)", under
// "\t\t=== gcc tests ==="), where a file has a result for each thing
// tested in it: the file has failed once one of them has. Each result's
// name is the file's, its program what the Tests tab lists it by.
#include <cstdlib>

#include "buildscan.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

u32 number_at_end(std::string_view s) {
    size_t e = s.size();
    while (e > 0 && s[e - 1] >= '0' && s[e - 1] <= '9') --e;
    return static_cast<u32>(std::strtoul(std::string(s.substr(e)).c_str(), nullptr, 10));
}

// 1 passed, 2 failed, 3 skipped, 0 none of a result's words.
u8 lit_word(std::string_view w) {
    if (w == "PASS" || w == "XFAIL" || w == "FLAKYPASS") return 1;
    if (w == "FAIL" || w == "XPASS" || w == "TIMEOUT" || w == "UNRESOLVED") return 2;
    if (w == "UNSUPPORTED" || w == "SKIPPED" || w == "EXCLUDED") return 3;
    return 0;
}
u8 dejagnu_word(std::string_view w) {
    if (w == "PASS" || w == "XFAIL" || w == "KFAIL") return 1;
    if (w == "FAIL" || w == "XPASS" || w == "KPASS" || w == "UNRESOLVED") return 2;
    if (w == "UNSUPPORTED" || w == "UNTESTED") return 3;
    return 0;
}

}  // namespace

bool BuildScan::suite_line(std::string_view text) {
    // The counts lit ends with: "  Passed           : 12 (80.00%)".
    if (text.starts_with("Total Discovered Tests: ")) return lit_counts_ = true;
    if (lit_counts_) {
        const size_t colon = text.find(':');
        if (text.starts_with("  ") && colon != std::string_view::npos) {
            const std::string_view what = str_trim(text.substr(0, colon));
            std::string_view n = str_trim(text.substr(colon + 1));
            const u32 count = number_at_end(n.substr(0, n.find(' ')));
            if (what == "Passed" || what == "Expectedly Failed" || what == "Passed With Retry") tests_counted(count, 0, 0);
            else if (what == "Failed" || what == "Unexpectedly Passed" || what == "Timed Out" || what == "Unresolved") tests_counted(0, count, 0);
            else if (what == "Unsupported" || what == "Skipped" || what == "Excluded") tests_counted(0, 0, count);
            return true;
        }
        lit_counts_ = false;
    }
    if (text.starts_with("  === ") && text.ends_with(" ===")) {  // (its tabs, a space each here)
        if (text.ends_with(" tests ===")) dejagnu_tool_ = std::string(text.substr(6, text.size() - 16)), dejagnu_file_.clear();
        return true;
    }
    if (text.starts_with("# of ") && !dejagnu_tool_.empty()) {
        const u32 n = number_at_end(text);
        if (text.starts_with("# of expected passes") || text.starts_with("# of expected failures")) tests_counted(n, 0, 0);
        else if (text.starts_with("# of unexpected") || text.starts_with("# of unresolved")) tests_counted(0, n, 0);
        else if (text.starts_with("# of unsupported") || text.starts_with("# of untested")) tests_counted(0, 0, n);
        return true;
    }
    const size_t colon = text.find(": ");
    if (colon == std::string_view::npos || colon < 4 || colon > 11) return false;
    const std::string_view word = text.substr(0, colon);
    std::string_view rest = text.substr(colon + 2);
    TestResult r;
    if (const size_t in = rest.find(" :: "), of = rest.rfind(" ("); in != std::string_view::npos && of != std::string_view::npos && of > in && rest.ends_with(')') && rest.find(" of ", of) != std::string_view::npos) {
        r.result = lit_word(word);
        r.framework = "lit";
        rest = rest.substr(0, of);
        r.name = std::string(rest);
        r.program = r.name;
    } else if (!dejagnu_tool_.empty()) {
        r.result = dejagnu_word(word);
        r.framework = "DejaGnu";
        rest = str_trim_left(rest, " ");
        r.name = std::string(rest.substr(0, rest.find_first_of(" \t")));
        if (r.name.find('/') == std::string::npos || r.name.starts_with('/')) return false;  // (a file's of the suite, by its path there)
        if (r.name != dejagnu_file_) dejagnu_file_ = r.name, dejagnu_failed_ = false;
        else if (dejagnu_failed_) return r.result != 0;
        dejagnu_failed_ = r.result == 2;
        r.program = dejagnu_tool_ + " " + r.name;
        if (r.result == 2) r.message = std::string(str_trim(rest.substr(r.name.size()))).substr(0, 600);
    }
    if (!r.result) return false;
    if (results_.size() < 10000) results_.push_back(std::move(r));
    return true;
}

}  // namespace blit
