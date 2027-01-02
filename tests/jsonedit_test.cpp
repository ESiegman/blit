// JSON that somebody wrote, changed in one place (src/base/jsonedit.hpp): a
// member set, put in or taken out, an element added to a list or taken out,
// with every other character left as it was: comments, unknown keys, the
// order, the indentation, a comma before a closing bracket, Windows' line
// ends. Each result is read back too, so that no change leaves broken JSON.
#include <cstdio>
#include <string>
#include <vector>

#include "json.hpp"
#include "jsonedit.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

// A change made to a text, and the text after it: it has to be JSON still.
template <class F>
void change(const std::string& what, std::string text, F f, const std::string& want) {
    check(what + ": done", f(text));
    check(what, text, want);
    json::Doc d;
    check(what + ": JSON still", d.parse(json::blanked(text)));
}

size_t root(const std::string& t) { return json::root_at(t); }

void test_blanked() {
    const std::string t = "\xEF\xBB\xBF{ // a \"note\"\n  \"a\": \"// no, /* text */\", /* two\n lines */\n  \"b\": [1, 2, ],\n}\n";
    const std::string b = json::blanked(t);
    check("the places stay", b.size() == t.size());
    json::Doc d;
    check("strict JSON", d.parse(b));
    check("a string keeps its slashes", std::string(d.root()["a"].str()), "// no, /* text */");
    check("the list", d.root()["b"].size() == 2);
    size_t lines = 0;
    for (const char c : b) lines += c == '\n';
    check("the lines stay", lines == 5);
    json::Doc bad;  // (an error's place is the file's)
    check("broken JSON is broken still", !bad.parse(json::blanked("{\n  // why\n  \"a\" 1\n}\n")));
    check("nothing but a comment has no value", json::root_at("// none\n") == std::string::npos);
    check("a comment that does not end", json::blanked("{} /* on"), "{}      ");
}

void test_members() {
    auto set = [](const char* key, const char* value) { return [=](std::string& t) { return json::set_member(t, root(t), key, value); }; };
    auto drop = [](const char* key) { return [=](std::string& t) { return json::remove_member(t, root(t), key); }; };
    change("a value changed", "{\n  // the board's\n  \"a\" : 1,   // one\n  \"b\": [1,2]\n}\n", set("a", "2"), "{\n  // the board's\n  \"a\" : 2,   // one\n  \"b\": [1,2]\n}\n");
    change("put in last", "{\n\t\"a\": 1\n}\n", set("b", "2"), "{\n\t\"a\": 1,\n\t\"b\": 2\n}\n");
    change("after a comment on the last line", "{\n  \"a\": 1  // one\n}\n", set("b", "2"), "{\n  \"a\": 1,  // one\n  \"b\": 2\n}\n");
    change("after a comma there already", "{\n  \"a\": 1,\n}\n", set("b", "2"), "{\n  \"a\": 1,\n  \"b\": 2\n}\n");
    change("after a comma and a comment", "{\n  \"a\": 1, // one\n}\n", set("b", "2"), "{\n  \"a\": 1, // one\n  \"b\": 2\n}\n");
    change("on one line", "{ \"a\": 1 }", set("b", "2"), "{ \"a\": 1, \"b\": 2 }");
    change("in an empty one", "{}\n", set("b", "2"), "{\n  \"b\": 2\n}\n");
    change("in an empty one with a comment", "{\n  // nothing yet\n}\n", set("b", "2"), "{\n  // nothing yet\n  \"b\": 2\n}\n");
    change("Windows' line ends", "{\r\n  \"a\": 1 // one\r\n}\r\n", set("b", "2"), "{\r\n  \"a\": 1, // one\r\n  \"b\": 2\r\n}\r\n");
    change("a value of several lines", "{\n  \"a\": 1\n}\n", set("b", "{\n  \"c\": 1\n}"), "{\n  \"a\": 1,\n  \"b\": {\n    \"c\": 1\n  }\n}\n");
    change("the first taken out", "{\n  \"a\": 1,\n  \"b\": 2\n}\n", drop("a"), "{\n  \"b\": 2\n}\n");
    change("the last taken out", "{\n  \"a\": 1,\n  \"b\": 2\n}\n", drop("b"), "{\n  \"a\": 1\n}\n");
    change("the only one", "{ \"a\": 1 }", drop("a"), "{}");
    change("one that is not there", "{ \"a\": 1 }", drop("z"), "{ \"a\": 1 }");
    change("its neighbours' comments stay", "{\n  // one\n  \"a\": 1,\n  // two\n  \"b\": 2,\n  // three\n  \"c\": 3\n}\n", drop("b"),
           "{\n  // one\n  \"a\": 1,\n  // two\n  // three\n  \"c\": 3\n}\n");
    change("the last, with comments about", "{\n  \"a\": 1, // one\n  \"b\": 2 // two\n}\n", drop("b"), "{\n  \"a\": 1 // one // two\n}\n");
    std::string no = "[1]";
    check("a list has no members", !json::set_member(no, 0, "a", "1"));
    check("and it stays", no, "[1]");
    std::string broken = "{ \"a\": 1";
    check("one that does not end", !json::set_member(broken, 0, "b", "1"));
    check("a key with a quotation mark", json::member_at("{ \"a\\\"b\": 7 }", 0, "a\"b") == 10);
}

void test_elements() {
    auto at = [](const std::string& t) { return json::member_at(t, root(t), "l"); };
    auto add = [&](const char* value) { return [=](std::string& t) { return json::add_element(t, at(t), value); }; };
    auto drop = [&](const char* name) { return [=](std::string& t) { const size_t l = at(t); return json::remove_element(t, l, json::element_at(t, l, "name", name)); }; };
    change("added", "{ \"l\": [\n    { \"name\": \"a\" }\n  ] }", add("{ \"name\": \"b\" }"), "{ \"l\": [\n    { \"name\": \"a\" },\n    { \"name\": \"b\" }\n  ] }");
    change("added to none", "{\n  \"l\": []\n}\n", add("{ \"name\": \"b\" }"), "{\n  \"l\": [\n    { \"name\": \"b\" }\n  ]\n}\n");
    change("taken out", "{ \"l\": [ { \"name\": \"a\" }, { \"x\": 1, \"name\": \"b\" }, 3 ] }", drop("b"), "{ \"l\": [ { \"name\": \"a\" }, 3 ] }");
    check("none of that name", json::element_at("[{\"name\": \"a\"}, \"b\", {\"name\": 1}]", 0, "name", "b") == std::string::npos);
    check("a comment is no element", json::element_at("[ // {\"name\": \"b\"}\n {\"name\": \"a\"}]", 0, "name", "b") == std::string::npos);
}

void test_change() {
    // (What blit read, what it wants now, and the text with what it does not know.)
    json::Doc was, now;
    check("was", was.parse(R"({"name": "rtl", "top": "tb", "waves": false, "link": {"port": "a", "baud": 9600}, "files": ["a.sv"]})"));
    check("now", now.parse(R"({"name": "rtl", "top": "tb2", "link": {"port": "b", "baud": 9600}, "files": ["a.sv"], "options": ["-g", "x y"]})"));
    change("only what differs", "{\n  \"name\": \"rtl\", // ours\n  \"note\": \"kept\",\n  \"top\": \"tb\",\n  \"waves\": false,\n  \"link\": { \"port\": \"a\", \"baud\": 9600, \"mine\": 1 },\n  \"files\": [ \"a.sv\" ]\n}\n",
           [&](std::string& t) { return json::change_object(t, 0, was.root(), now.root()); },
           "{\n  \"name\": \"rtl\", // ours\n  \"note\": \"kept\",\n  \"top\": \"tb2\",\n  \"link\": { \"port\": \"b\", \"baud\": 9600, \"mine\": 1 },\n  \"files\": [ \"a.sv\" ],\n  \"options\": [\"-g\", \"x y\"]\n}\n");
    const std::string same = "{ \"name\" :\"rtl\",}";
    change("nothing differs", same, [&](std::string& t) { return json::change_object(t, 0, was.root(), was.root()); }, same);
    check("on one line", json::one_line(now.root()["link"]), R"({ "port": "b", "baud": 9600 })");
}

}  // namespace

int main() {
    test_blanked();
    test_members();
    test_elements();
    test_change();
    if (failed) std::fprintf(stderr, "%d failed\n", failed);
    else std::puts("jsonedit: ok");
    return failed ? 1 : 0;
}
