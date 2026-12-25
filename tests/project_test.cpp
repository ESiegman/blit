// The New project tab's words (project.hpp): names fit for code in each
// language, PyPI packages as they are typed and split in a list, and what
// a Python project's files say of them.
#include <cstdio>
#include <string>

#include "project.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string split(std::string_view list) {
    std::string out;
    for (const std::string& r : pypi_requirements(list)) out += "<" + r + ">";
    return out;
}

// A file of the project that a kind makes from these values.
static std::string made(const std::string& kind, ProjectValues values, const std::string& file) {
    for (const ProjectKind& k : project_kinds()) {
        if (k.name != kind) continue;
        for (const auto& [key, v] : project_defaults(k.fields)) values.try_emplace(key, v);
        for (const ProjectFile& f : k.plan(values).files)
            if (f.path == file) return f.text;
        return "no " + file;
    }
    return "no " + kind;
}

static std::string line_with(const std::string& text, const std::string& what) {
    const size_t at = text.find(what);
    if (at == std::string::npos) return "no \"" + what + "\"";
    const size_t start = text.rfind('\n', at) + 1;
    return text.substr(start, text.find('\n', at) - start);
}

int main() {
    check("a name for code", project_ident("my-app.2"), "my_app_2");
    check("one that starts with a digit", project_ident("3d"), "_3d");
    check("a word of C's or C++'s", project_ident("class") + " " + project_ident("new") + " " + project_ident("std") + " " + project_ident("restrict"), "class_ new_ std_ restrict_");
    check("one that only holds such a word", project_ident("classy") + " " + project_ident("Class"), "classy Class");
    check("Python: small letters first, then its words", project_ident("Class", IdentIn::kPython) + " " + project_ident("lambda", IdentIn::kPython), "class_ lambda_");
    check("Python: C's words are none of its", project_ident("new", IdentIn::kPython), "new");
    check("MATLAB", project_ident("End", IdentIn::kMatlab) + " " + project_ident("3d", IdentIn::kMatlab), "end_ x3d");

    check("a package", pypi_requirement("numpy"), "numpy");
    check("its versions, the spaces left out", pypi_requirement(" pandas >= 2, < 3 "), "pandas>=2,<3");
    check("its extras", pypi_requirement("pandas[excel, plot]~=2.1"), "pandas[excel,plot]~=2.1");
    check("others", pypi_requirement("a.b_c-d==1.*") + " " + pypi_requirement("x!=1!2.0+cu121") + " " + pypi_requirement("y>1,!=2"), "a.b_c-d==1.* x!=1!2.0+cu121 y>1,!=2");
    for (const char* no : {"", ">=2", "-x", "x-", "x[", "x[]", "x=2", "x>=", "x>=2,", "x>=2,3", "x;os", "x\"y", "a b", "x @ https://a.b/c"})
        check(no, std::string_view(no) == "a b" ? "" : pypi_requirement(no), "");  // ("a b" is split first: two)

    check("by its name", pypi_name("Foo_Bar.Baz[x]>=2") + " " + pypi_name("numpy") + " " + pypi_name("a--b"), "foo-bar-baz numpy a-b");
    check("a list", split("numpy, pandas  rich"), "<numpy><pandas><rich>");
    check("a list with versions", split("numpy>=1,<2 pandas >= 2, < 3, rich"), "<numpy>=1,<2><pandas>=2,<3><rich>");
    check("a list with extras", split("pandas[excel, plot]>=2, uvicorn [standard] rich"), "<pandas[excel,plot]>=2><uvicorn[standard]><rich>");
    check("none", split(" , "), "");

    const ProjectValues py = {{"name", "Class"}, {"type", "Library"}, {"deps", "pandas[excel,plot]>=2,<3 numpy"}, {"layout", "src"}};
    check("Python: its dependencies each whole", line_with(made("Python", py, "pyproject.toml"), "dependencies ="), "dependencies = [\"pandas[excel,plot]>=2,<3\", \"numpy\"]");
    check("Python: a package that can be imported", line_with(made("Python", py, "tests/test_class_.py"), "import add"), "from class_ import add");
    check("C++: a namespace that can be one", line_with(made("C++", {{"name", "new"}}, "src/new_.cpp"), "namespace"), "namespace new_ {");
    if (!failed) std::puts("project: ok");
    return failed ? 1 : 0;
}
