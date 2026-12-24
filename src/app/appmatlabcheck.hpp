#pragma once
// blit's own checks of a MATLAB file (matlabcheck.hpp), made as it is
// opened and saved, with no MATLAB: what they find is in the Problems tab
// under "Checks" and the file's name (appmatlabcheck.cpp). What MATLAB's
// checker says too is left to it (appmatlabcode.cpp).
#include <map>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "common.hpp"
#include "layoutaccess.hpp"
#include "matlabcheck.hpp"
#include "workspace.hpp"

namespace blit {

class MatlabCheckFeature {
public:
    MatlabCheckFeature(BufferAccess& docs, BuildAccess& build, LayoutAccess& layout, Workspace& workspace) : docs_(docs), build_(build), layout_(layout), workspace_(workspace) {}
    void look(const std::string& path);  // opened or saved: checked, if it is a MATLAB file open in a tab
    void gone(const std::string& path);  // moved or deleted: what was said of it goes
    void said(const Doc& doc, MatlabSays what);  // MATLAB's checker's messages of its text as it is now

private:
    BufferAccess& docs_;
    BuildAccess& build_;
    LayoutAccess& layout_;
    Workspace& workspace_;
    struct Set {  // what was found in a file
        u64 id = 0;  // its problems' (0: none shown)
        u64 doc = 0, revision = 0;
        std::vector<MatlabCheck> found;
    };
    struct Said {  // what MATLAB's checker last said of an open file
        u64 revision = 0;
        MatlabSays what;
    };
    void show(const std::string& path, Set& set);

    std::map<std::string, Set> sets_;  // by the file's path
    std::map<u64, Said> said_;         // by document
};

}  // namespace blit
