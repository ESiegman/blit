#pragma once
// The encoding a file is in: found as it is read, kept as it is written,
// chosen from the status bar (appencoding.cpp): a feature of its own,
// through AppCore.
#include "appcore.hpp"

namespace blit {

class EncodingFeature {
public:
    explicit EncodingFeature(AppCore& core) : core_(core) {}
    void detect(Doc& d);
    bool write(Doc& d, std::string* err, unsigned flags = 0);
    void pick();

private:
    AppCore& core_;
};

}  // namespace blit
