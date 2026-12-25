#pragma once
// The Jupyter kernels there are (their kernelspecs), and which runs a
// language: asked of the project's Python and of the one `jupyter` runs in,
// whichever has jupyter_client. The command that asks and its answer read;
// nothing is run here.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct JupyterSpec {
    std::string name;      // "ir", "julia-1.11"
    std::string title;     // "R", "Julia 1.11.2"
    std::string language;  // as it says it: "R", "julia"
    std::string python;    // the Python that knows it, whose jupyter_client starts it (words for a shell)
};
struct JupyterSpecs {
    bool client = false;  // some Python here has jupyter_client
    std::vector<JupyterSpec> all;
};

// For sh, in the folder the kernel is for; `python`: the project's.
std::string jupyter_specs_command(const std::string& python);
JupyterSpecs jupyter_specs_read(std::string_view out, const std::string& python);

// The one for a kernel as notes name it (note_kernel: "julia", "r"), null
// none: the newest, where several differ by a version in their names.
const JupyterSpec* jupyter_spec_for(const JupyterSpecs& specs, std::string_view kernel);

// Why there is none for that language: what is missing.
std::string jupyter_spec_missing(const JupyterSpecs& specs, std::string_view kernel);

}  // namespace blit
