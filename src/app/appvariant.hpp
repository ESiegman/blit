#pragma once
// "Wrap the lines in variants", "Switch the variant", where a build came
// from and benchmark results kept and compared (appvariant.cpp,
// appprov.cpp, appbenchres.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class VariantFeature {
public:
    explicit VariantFeature(AppCore& core) : core_(core) {}
    void bench_keep();
    void bench_task_ended(u64 term, const std::string& dir, const std::string& cmd, const std::string& name, i64 started);
    void bench_compare_pick();
    void wrap_lines();
    void switch_pick();
    void prov_ended(const std::string& dir, const std::string& cmd, const std::string& name, int status, i64 started);
    void prov_where();

private:
    std::string bench_power();
    void bench_keep_text(const std::string& from, const std::string& text, bool lines = false);
    void bench_compare_files(const std::string& base, const std::string& now);
    std::string variants_active(const std::string& path);
    AppCore& core_;
    u32 bench_compares_ = 0;
    std::string bench_variants_;
};

}  // namespace blit
