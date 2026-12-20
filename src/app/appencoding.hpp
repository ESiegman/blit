#pragma once
// The encoding a file is in: found as it is read, kept as it is written,
// chosen from the status bar (appencoding.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "status.hpp"

namespace blit {

class EncodingFeature {
public:
    EncodingFeature(BufferAccess& docs, Status& status) : docs_(docs), status_(status) {}
    void detect(Doc& d);
    bool write(Doc& d, std::string* err, unsigned flags = 0);
    void pick();

private:
    BufferAccess& docs_;
    Status& status_;
};

}  // namespace blit
