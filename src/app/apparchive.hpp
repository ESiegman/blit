#pragma once
// "Extract the archive chosen in Files to…" (apparchive.cpp): a feature of
// its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class ArchiveFeature {
public:
    explicit ArchiveFeature(AppCore& core) : core_(core) {}
    void open_file(const std::string& path);
    void extract_to(const std::string& path);
    void extract_run(const std::string& file, const std::string& inner, std::string dir);  // (the folder chosen)
    bool busy() const { return errands_ > 0; }  // (taking out under way, for the tests)

private:
    void errand(std::function<std::function<void()>(std::stop_token)> work);
    AppCore& core_;
    u32 errands_ = 0;
};

}  // namespace blit
