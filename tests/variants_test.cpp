// Variants of a script's lines (src/editor/variants.hpp): lines wrapped in
// a block of two, and one variant switched for another and back with
// nothing lost, wherever its lines and their comments start.
#include <cstdio>
#include <string>

#include "variants.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    got      \"%s\"\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string active(const std::string& text) {
    std::string out;
    for (const std::string& name : active_variants(text, "#")) out += name + " ";
    return out;
}

// The text, one block, with `name` active.
static std::string switched(const std::string& text, const std::string& name) {
    const std::vector<VariantBlock> blocks = variant_blocks(text, "#");
    std::string out;
    if (blocks.size() != 1 || !variant_switch(text, "#", blocks[0], name, &out)) return "not switched";
    return out;
}

int main() {
    // A line commented further left than the markers.
    const std::string left = "    # @variant a\n    y = 1\n    # @variant b\n# y = f(x)\n    # @end\n";
    check("a line commented at the left: its variant is out", active(left), "a ");
    check("and comes in whole", switched(left, "b"), "    # @variant a\n    # y = 1\n    # @variant b\ny = f(x)\n    # @end\n");
    check("and goes out where it starts", switched(switched(left, "b"), "a"), left);

    // The comments of the code itself.
    const std::string own = "# @variant a\n# Why:\ny = 1\n# @variant b\n# y = 2\n# @end\n";
    check("a variant's own comment goes out as one", switched(own, "b"), "# @variant a\n# # Why:\n# y = 1\n# @variant b\ny = 2\n# @end\n");
    check("and is a comment when it is back", switched(switched(own, "b"), "a"), own);
    check("the active one chosen: as it was", switched(own, "a"), own);

    // Lines that begin with a blank one.
    const std::string wrapped = variant_wrap("\n    y = 1\n        z = 2", "#", "a", "b");
    check("wrapped from a blank line: the markers as far in as the code", wrapped, "    # @variant a\n\n    y = 1\n        z = 2\n    # @variant b\n\n    # y = 1\n    #     z = 2\n    # @end\n");
    check("only the first is active", active(wrapped), "a ");
    check("the other in", active(switched(wrapped, "b")), "b ");
    check("and back", switched(switched(wrapped, "b"), "a"), wrapped);
    check("a C++ file's", variant_wrap("    f(x);", "//", "a", "b"), "    // @variant a\n    f(x);\n    // @variant b\n    // f(x);\n    // @end\n");
    check("with Windows' line ends", variant_wrap("f(x);\r\ng();\r", "//", "a", "b"), "// @variant a\r\nf(x);\r\ng();\r\n// @variant b\r\n// f(x);\r\n// g();\r\n// @end\r\n");
    check("blank lines alone", variant_wrap("\n", "#", "a", "b"), "# @variant a\n\n# @variant b\n\n# @end\n");
    check("the least indented line second", variant_wrap("    y = 1\n  z = 2", "#", "a", "b"), "  # @variant a\n    y = 1\n  z = 2\n  # @variant b\n  #   y = 1\n  # z = 2\n  # @end\n");
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
