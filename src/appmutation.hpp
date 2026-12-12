#pragma once
// "Run mutation testing (mutmut, mull)" and "Show a mutation report"
// (appmutation.cpp, over mutation.hpp): a feature of its own, through
// AppCore.
#include <string>

#include "appcore.hpp"

namespace blit {

struct MutationReport;

class MutationFeature {
public:
    explicit MutationFeature(AppCore& core) : core_(core) {}
    void run();          // mutmut or mull, the survivors as problems
    void report_open();  // a mutation-testing-elements report's
    bool busy() const { return busy_ > 0; }  // (the results being collected)

private:
    void show_report(const MutationReport& r, const std::string& root, const std::string& name);
    AppCore& core_;
    u64 problems_ = 0;  // (its set in the Problems list)
    u32 busy_ = 0;
};

}  // namespace blit
