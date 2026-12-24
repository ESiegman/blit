#pragma once
// blit's own checks of a MATLAB file (matlabcheck.hpp), made as it is
// opened and saved, with no MATLAB: what they find is in the Problems tab
// under "Checks" and the file's name (appmatlabcheck.cpp).
#include <map>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "common.hpp"
#include "layoutaccess.hpp"
#include "workspace.hpp"

namespace blit {

class MatlabCheckFeature {
public:
    MatlabCheckFeature(BufferAccess& docs, BuildAccess& build, LayoutAccess& layout, Workspace& workspace) : docs_(docs), build_(build), layout_(layout), workspace_(workspace) {}
    void look(const std::string& path);  // opened or saved: checked, if it is a MATLAB file open in a tab
    void gone(const std::string& path);  // moved or deleted: what was said of it goes

private:
    BufferAccess& docs_;
    BuildAccess& build_;
    LayoutAccess& layout_;
    Workspace& workspace_;
    std::map<std::string, u64> sets_;  // each file's problems, by its path
};

}  // namespace blit
