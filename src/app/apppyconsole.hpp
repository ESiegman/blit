#pragma once
// "Show the Python console's variables" (apppyconsole.cpp): a feature of
// its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class PyConsoleFeature {
public:
    explicit PyConsoleFeature(AppCore& core) : core_(core) {}
    void vars();

private:
    void value(const std::string& var);
    void ask(const std::string& code, const std::string& here, std::function<void(std::string)> done);
    AppCore& core_;
};

}  // namespace blit
