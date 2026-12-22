// What opened a panel or a tab, in words (openwhy.hpp).
#include <cstdio>
#include <string>

#include "openwhy.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    constexpr i64 now = 1'000'000'000;
    check("not known", open_why("This tab", {}, now), "This tab: blit did not note what opened it.");
    check("a command's key", open_why("The Debug tab", {OpenBy::kCommand, "Debug", "F5", "", "", now - 120'000}, now),
          "The Debug tab opened 2 minutes ago: you ran the command \"Debug\" with F5.");
    check("from the search", open_why("The Debug tab", {OpenBy::kCommand, "Debug", "", "from the command search", "", now}, now),
          "The Debug tab opened just now: you ran the command \"Debug\" from the command search.");
    check("later", open_why("This tab", {OpenBy::kAfter, "Blame", "", "", "", now - 1'000 * 3600}, now),
          "This tab opened 1 hour ago: the command \"Blame\" you ran before it opened it when it was ready.");
    check("a script", open_why("This tab", {OpenBy::kScript, "the plugin tools", "", "blit.panel.show", "", now - 9'000}, now),
          "This tab opened 9 seconds ago: the plugin tools opened it (blit.panel.show).");
    check("a setting", open_why("The Problems tab", {OpenBy::kBuild, "the build failed", "", "", "blit.opt.editor.toolbar = false", now}, now),
          "The Problems tab opened just now: the build failed. blit.opt.editor.toolbar = false stops that.");
    check("the debugger", open_why("The tab \"count.c\"", {OpenBy::kDebug, "the debugger stopped there", "", "", "", now}, now),
          "The tab \"count.c\" opened just now: the debugger stopped there.");
    check("the session", open_why("This tab", {OpenBy::kSession, "", "", "", "", now - 3ll * 24 * 3600 * 1000}, now),
          "This tab opened 3 days ago: the folder's session was brought back as you left it.");
    if (!failed) std::printf("openwhy: ok\n");
    return failed ? 1 : 0;
}
