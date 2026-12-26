// A "# %%" script's cells as an outline (celloutline.hpp): Markdown cells'
// headings, the other cells under them, each at its line.
#include <cstdio>
#include <string>

#include "celloutline.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& script, const std::string& want) {
    std::string got;
    for (const CellEntry& c : cell_outline(script)) got += std::to_string(c.line) + " " + std::string(c.depth * 2, ' ') + c.name + "|";
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

int main() {
    check("a notebook",
          "import os\n\n# %% [markdown]\n# # Load\n#\n# Some words.\n#\n# ## From a file\n\n# %%\n\ndf = read(path)\nx = 1\n\n# %% [markdown]\n# Only words.\n\n# %% [markdown]\n# # Plot\n\n# %% Draw it tags=[\"a\"]\nplot(df)\n\n# %%\n",
          "0 Cell 1: import os|3 Load|7   From a file|10     Cell 3: df = read(path)|15     Cell 4: Only words.|18 Plot|21   Cell 6: Draw it|24   Cell 7 (empty)|");
    check("a comment of a code cell is no heading", "# %%\n# # Not one\nx\n", "1 Cell 1: # # Not one|");
    check("MATLAB's sections", "%% Load\nx = 1;\n%%\ny = 2;\n", "1 Cell 1: Load|3 Cell 2: y = 2;|");
    std::string line = "s = \"";
    for (int i = 0; i < 100; ++i) line += "\xC3\xA9";
    check("a long line is cut between characters", "# %%\n" + line + "\"\n", "1 Cell 1: " + line.substr(0, 5 + 74 * 2) + "\xE2\x80\xA6|");
    check("a script with no cells", "import os\nprint(1)\n", "");
    check("no text", "", "");
    if (!failed) std::printf("celloutline: all passed\n");
    return failed ? 1 : 0;
}
