#pragma once
// The debug probes plugged in, found on a thread, and the one a board is
// debugged with chosen (appprobe.cpp): a feature of its own, through
// AppCore.
#include "appcore.hpp"

namespace blit {

struct ProbeRow;

class ProbesFeature {
public:
    explicit ProbesFeature(AppCore& core) : core_(core) {}
    bool busy() const;
    void choose(std::function<void()> after = {});  // (after: once the board is written, as Flash with none asks)
    void sync();
    void settle();       // (the tests: the listing waited for)
    std::string dump();  // (the tests: the last listing's rows)

private:
    struct ProbeUi;
    void take(const std::string& root, const ProbeRow& row);
    AppCore& core_;
    std::shared_ptr<ProbeUi> probeui_;  // (made the first time)
};

}  // namespace blit
