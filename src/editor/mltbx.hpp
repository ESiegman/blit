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

// The products a MATLAB run said it needs and has not got, as its error
// names them ("'rigidBodyTree' requires Robotics System Toolbox.", and the
// first of "requires one of the following:"), each once, in order.
std::vector<std::string> matlab_missing_products(std::string_view out);
// A product's name as MathWorks' installer (mpm) takes it:
// "Robotics_System_Toolbox".
std::string mpm_product(std::string_view name);
// The shell that adds products to the MATLAB in `root` (its release, as
// "R2025b") with mpm: the PATH's, else fetched from MathWorks into
// ~/.cache/blit/mpm the first time.
std::string mpm_install_script(std::string_view release, std::string_view root, const std::vector<std::string>& products);

// MATLAB Coder. What codegen is first given for a function's inputs (its
// -args): a line of the file's "% codegen -args {...}" where it has one,
// else a double scalar for each input its function line names ("{0, 0}").
std::string codegen_default_args(std::string_view source);
// Whether a file codegen wrote (in its folder, not under it) goes into a
// firmware project: its C and headers, not a MEX's or its examples'.
bool codegen_copied(std::string_view name);
// What a firmware's CMakeLists.txt is given for the copied folder ("fir_coder"):
// its .c files and headers in `target`, one the file has (cmake_targets).
std::string codegen_cmake_block(std::string_view folder, std::string_view target);

}  // namespace blit
