// What blit reads of the pages blit_web makes (webplots.hpp): the scripts
// one reads from beside it, and which outputs hold a plot.
#include <cstdio>
#include <string>

#include "webplots.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string scripts(std::string_view page) {
    std::string out;
    for (const std::string& s : web_page_scripts(page)) out += s + "|";
    return out;
}

int main() {
    check("a page's scripts, each once",
          scripts("<html><script charset=\"utf-8\" src=\"../lib/0a1b.js\"></script><script>x</script><script charset=\"utf-8\" src=\"../lib/ff.js\"></script>"
                  "<script charset=\"utf-8\" src=\"../lib/0a1b.js\"></script>"),
          "lib/0a1b.js|lib/ff.js|");
    check("a name that leaves the folder, or is no script of blit_web's: not read",
          scripts("<script charset=\"utf-8\" src=\"../lib/../../x.js\"></script><script charset=\"utf-8\" src=\"../lib/Evil.js\"></script><script charset=\"utf-8\" src=\"../lib/.js\"></script>"), "");
    check("a page cut short", scripts("<script charset=\"utf-8\" src=\"../lib/0a1b"), "");
    const auto in = [](std::string_view o) { return std::string(web_plots_in(o) ? "yes" : "no"); };
    check("Plotly's", in(R"([{"data":{"application/vnd.plotly.v1+json":{}}}])"), "yes");
    check("Altair's", in(R"([{"data":{"application/vnd.vegalite.v6+json":{}}}])"), "yes");
    check("Bokeh's", in(R"([{"data":{"application/vnd.bokehjs_exec.v0+json":""}}])"), "yes");
    check("a picture and text", in(R"([{"data":{"image/png":"","text/plain":"plotly"}}])"), "no");
    // (each line the module prints for blit starts with the mark it is looked for by)
    check("the module says its answer after the mark", std::string(web_plots_module()).find("\"\\x1eblit_web \"") != std::string::npos ? "yes" : "no", "yes");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("webplots: all passed\n");
    return failed ? 1 : 0;
}
