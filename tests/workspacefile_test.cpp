// Workspaces as blit keeps them (workspacefile.hpp): the file written and
// read back, settings kept in order, lines of a later blit's skipped, names
// checked, the folder's hash as the layouts of before were named, and the
// index of the workspace each folder was last worked in as.
#include <cstdio>
#include <string>

#include "workspacefile.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    WorkspaceFile w;
    w.folders = {"/home/me/proj", "/home/me/lib with space"};
    w.perspective = "debug";
    ConfigValue n;
    n.kind = ConfigValue::kNumber;
    n.number = 2;
    ConfigValue s;
    s.kind = ConfigValue::kText;
    s.text = "tab\there \"q\"";
    workspace_setting(&w, "editor.tab_width", &n);
    workspace_setting(&w, "build.dir", &s);
    workspace_setting(&w, "editor.tab_width", &n);  // (again: still one)
    const std::string text = workspace_format(w);
    check("written",
          text,
          "blit workspace 1\nfolder\t/home/me/proj\nfolder\t/home/me/lib with space\nperspective\tdebug\nset\tbuild.dir = \"tab\\there \\\"q\\\"\"\nset\teditor.tab_width = 2\n");
    WorkspaceFile back;
    std::string why;
    check("read back", workspace_parse(text + "future\tsomething\nnot a line\n", &back, &why) ? workspace_format(back) : why, text);
    check("the string's tab and quotes", back.settings.size() == 2 ? back.settings[0].value.text : "", "tab\there \"q\"");
    workspace_setting(&back, "build.dir", nullptr);
    check("a setting taken out", std::to_string(back.settings.size()) + back.settings[0].key, "1editor.tab_width");
    check("not a workspace file", workspace_parse("hello\n", &back, &why) ? "read" : why, "not a workspace file");
    check("empty", workspace_parse("", &back, &why) ? "read" : why, "an empty workspace file");
    check("a name", workspace_name_ok("my work") ? "ok" : "no", "ok");
    check("a slash", workspace_name_ok("a/b") ? "ok" : "no", "no");
    check("a dot first", workspace_name_ok(".folders") ? "ok" : "no", "no");
    check("too long", workspace_name_ok(std::string(61, 'x')) ? "ok" : "no", "no");
    check("empty name", workspace_name_ok("") ? "ok" : "no", "no");
    // (As the layouts of before were named: their hash, kept as it was.)
    check("the hash of nothing", folder_hash(""), "14650fb0739d0383");
    check("the hash of a folder", folder_hash("a"), "44bd8ad473cd9906");
    std::string last = workspace_last_set("", "/p", "work");
    last = workspace_last_set(last, "/q", "other");
    check("the last of a folder", workspace_last_of(last, "/p"), "work");
    last = workspace_last_set(last, "/p", "again");
    check("changed: one line for it", last, "/q\tother\n/p\tagain\n");
    last = workspace_last_set(last, "/q", "");
    check("taken out", last, "/p\tagain\n");
    check("none", workspace_last_of(last, "/zzz"), "");
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
