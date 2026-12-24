// The addresses of scripts' documents (src/editor/scriptdoc.hpp): read,
// written the one way, their titles, and what is none.
#include <cstdio>
#include <string>

#include "scriptdoc.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& want) {
    ScriptAddress a;
    std::string why;
    const std::string got = script_address_read(what, &a, &why) ? a.name + "|" + a.rest + "|" + a.title() + "|" + a.text() : "no: " + why;
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("lua://todo/work/list.md", "todo|work/list.md|list.md|lua://todo/work/list.md");
    check("lua://todo", "todo||todo|lua://todo/");
    check("lua://todo/", "todo||todo|lua://todo/");
    check("lua://todo/work/", "todo|work/|work|lua://todo/work/");
    check("lua://a-b_c.2/x y?state=open#4", "a-b_c.2|x y?state=open#4|x y?state=open#4|lua://a-b_c.2/x y?state=open#4");
    check("lua://todo//abs/path", "todo|/abs/path|path|lua://todo//abs/path");
    check("lua://caf\xC3\xA9/x", "no: lua://caf\xC3\xA9/x: lua:// is followed by a provider's name: letters, digits, - _ and .");
    check("lua://todo/caf\xC3\xA9", "todo|caf\xC3\xA9|caf\xC3\xA9|lua://todo/caf\xC3\xA9");
    check("lua://", "no: lua://: lua:// is followed by a provider's name: letters, digits, - _ and .");
    check("lua:///x", "no: lua:///x: lua:// is followed by a provider's name: letters, digits, - _ and .");
    check("lua:/todo", "no: lua:/todo: an address starts with lua://");
    check("LUA://todo/x", "no: LUA://todo/x: an address starts with lua://");
    check("lua://todo/a\nb", "no: lua://todo/a\nb: an address is one line of text");
    ScriptAddress a;
    std::string why;
    if (script_address_read("lua://t/" + std::string(5000, 'x'), &a, &why) || !why.ends_with("too long for an address")) std::printf("FAIL: a long one\n"), ++failed;
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("scriptdoc: all passed\n");
    return failed ? 1 : 0;
}
