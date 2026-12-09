#pragma once
// A MATLAB toolbox packaged (an .mltbx, by MATLAB's own
// matlab.addons.toolbox.packageToolbox) and what a function needs (the
// Dependency Analyzer's files and products, from
// matlab.codetools.requiredFilesAndProducts): what is asked and the pages.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The toolbox's identifier: an RFC 4122 UUID (version 4's form) made from
// its name, the same each time it is packaged, as an update needs.
std::string mltbx_uuid(std::string_view name);
// The version a Contents.m says ("% Version 1.2 (R2026b) 09-Dec-2026"),
// made a semantic version ("1.2.0"); "1.0.0" when it says none.
std::string mltbx_version(std::string_view contents_m);
// Whether a .prj is a toolbox's packaging project (the Package a Toolbox
// app's).
bool mltbx_is_toolbox_prj(std::string_view prj);

struct MlProduct {
    std::string name, version;
    bool certain = true;
};
struct MlPackaged {
    std::string path, name, version, id;
    std::vector<std::string> files;  // (full paths)
    std::vector<MlProduct> products;
    u64 bytes = 0;
};
std::string mltbx_markdown(const MlPackaged& p, const std::string& root);
// What `file` needs: the project's files (and others) and the products.
std::string mldeps_markdown(const std::string& file, const std::vector<std::string>& files, const std::vector<MlProduct>& products, const std::string& root);

}  // namespace blit
