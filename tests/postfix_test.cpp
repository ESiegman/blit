// Postfix completion (src/editor/postfix.cpp): how far back the expression
// before the dot goes, what is offered there, and what each template makes
// of a call chain and of an expression in brackets.
#include "postfix.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

#include "snippet.hpp"

using namespace blit;

namespace {

int fails = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++fails;
    std::printf("FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}

// The text once `name` is taken, as the editor puts it in (four blanks a
// level); "none" where it is not offered.
std::string took(std::string_view lang, const std::string& text, std::string_view name, std::span<const PostfixTemplate> own = {}) {
    const auto offers = postfix_offers(text, lang, own);
    const auto it = std::ranges::find(offers, name, &PostfixOffer::name);
    if (it == offers.end()) return "none";
    const size_t nl = it->from == 0 ? std::string::npos : text.rfind('\n', it->from - 1);
    const size_t line = nl == std::string::npos ? 0 : nl + 1;
    const std::string lead = text.substr(line, std::min<size_t>(text.find_first_not_of(" \t", line), it->from) - line);
    Snippet s = parse_snippet(it->body);
    indent_snippet(s, lead, "    ");
    return text.substr(0, it->from) + s.text;
}

std::string names(std::string_view lang, const std::string& text) {
    std::string out;
    for (const PostfixOffer& o : postfix_offers(text, lang)) out += (out.empty() ? "" : " ") + o.name;
    return out;
}

struct Case {
    const char* name;
    const char* chain;     // of the language's call chain
    const char* brackets;  // of (a || b), or how the language writes it
};

// Every template of a language, on both; and none left out of the list here.
void every(const char* lang, const std::string& chain, const std::string& brackets, std::initializer_list<Case> cases) {
    std::string all;
    for (const Case& c : cases) {
        check(std::string(lang) + ": a chain ." + c.name, took(lang, chain + ".", c.name), c.chain);
        check(std::string(lang) + ": brackets ." + c.name, took(lang, brackets + ".", c.name), c.brackets);
        all += (all.empty() ? "" : " ") + std::string(c.name);
    }
    check(std::string(lang) + ": the templates there are", names(lang, chain + "."), all);
}

void templates() {
    every("cpp", "a.b(1)->c[2]", "(a || b)",
          {{"if", "if (a.b(1)->c[2]) {\n    \n}", "if (a || b) {\n    \n}"},
           {"ifn", "if (!a.b(1)->c[2]) {\n    \n}", "if (!(a || b)) {\n    \n}"},
           {"for", "for (const auto& x : a.b(1)->c[2]) {\n    \n}", "for (const auto& x : a || b) {\n    \n}"},
           {"fori", "for (size_t i = 0; i < a.b(1)->c[2]; ++i) {\n    \n}", "for (size_t i = 0; i < (a || b); ++i) {\n    \n}"},
           {"while", "while (a.b(1)->c[2]) {\n    \n}", "while (a || b) {\n    \n}"},
           {"switch", "switch (a.b(1)->c[2]) {\n    case value:\n        \n        break;\n}", "switch (a || b) {\n    case value:\n        \n        break;\n}"},
           {"ret", "return a.b(1)->c[2];", "return a || b;"},
           {"var", "auto x = a.b(1)->c[2];", "auto x = a || b;"},
           {"throw", "throw a.b(1)->c[2];", "throw a || b;"},
           {"assert", "assert(a.b(1)->c[2]);", "assert(a || b);"},
           {"print", "std::println(\"{}\", a.b(1)->c[2]);", "std::println(\"{}\", a || b);"},
           {"not", "!a.b(1)->c[2]", "!(a || b)"},
           {"deref", "*a.b(1)->c[2]", "*(a || b)"},
           {"ref", "&a.b(1)->c[2]", "&(a || b)"},
           {"move", "std::move(a.b(1)->c[2])", "std::move(a || b)"},
           {"cast", "static_cast<T>(a.b(1)->c[2])", "static_cast<T>(a || b)"},
           {"par", "(a.b(1)->c[2])", "(a || b)"}});
    every("rust", "a.b(1)?.c[2]", "(a || b)",
          {{"deref", "*a.b(1)?.c[2]", "*(a || b)"},
           {"if", "if a.b(1)?.c[2] {\n    \n}", "if a || b {\n    \n}"},
           {"ifn", "if !a.b(1)?.c[2] {\n    \n}", "if !(a || b) {\n    \n}"},
           {"match", "match a.b(1)?.c[2] {\n    _ => ,\n}", "match a || b {\n    _ => ,\n}"},
           {"for", "for x in a.b(1)?.c[2] {\n    \n}", "for x in a || b {\n    \n}"},
           {"while", "while a.b(1)?.c[2] {\n    \n}", "while a || b {\n    \n}"},
           {"ret", "return a.b(1)?.c[2];", "return a || b;"},
           {"let", "let x = a.b(1)?.c[2];", "let x = a || b;"},
           {"letm", "let mut x = a.b(1)?.c[2];", "let mut x = a || b;"},
           {"not", "!a.b(1)?.c[2]", "!(a || b)"},
           {"ref", "&a.b(1)?.c[2]", "&(a || b)"},
           {"refm", "&mut a.b(1)?.c[2]", "&mut (a || b)"},
           {"some", "Some(a.b(1)?.c[2])", "Some(a || b)"},
           {"ok", "Ok(a.b(1)?.c[2])", "Ok(a || b)"},
           {"err", "Err(a.b(1)?.c[2])", "Err(a || b)"},
           {"box", "Box::new(a.b(1)?.c[2])", "Box::new(a || b)"},
           {"dbg", "dbg!(a.b(1)?.c[2])", "dbg!(a || b)"},
           {"par", "(a.b(1)?.c[2])", "(a || b)"}});
    every("typescript", "a?.b(1).c![2]", "(a || b)",
          {{"if", "if (a?.b(1).c![2]) {\n    \n}", "if (a || b) {\n    \n}"},
           {"ifn", "if (!a?.b(1).c![2]) {\n    \n}", "if (!(a || b)) {\n    \n}"},
           {"for", "for (const x of a?.b(1).c![2]) {\n    \n}", "for (const x of a || b) {\n    \n}"},
           {"fori", "for (let i = 0; i < a?.b(1).c![2]; ++i) {\n    \n}", "for (let i = 0; i < (a || b); ++i) {\n    \n}"},
           {"while", "while (a?.b(1).c![2]) {\n    \n}", "while (a || b) {\n    \n}"},
           {"switch", "switch (a?.b(1).c![2]) {\n    case value:\n        \n        break;\n}", "switch (a || b) {\n    case value:\n        \n        break;\n}"},
           {"ret", "return a?.b(1).c![2];", "return a || b;"},
           {"const", "const x = a?.b(1).c![2];", "const x = a || b;"},
           {"let", "let x = a?.b(1).c![2];", "let x = a || b;"},
           {"throw", "throw a?.b(1).c![2];", "throw a || b;"},
           {"log", "console.log(a?.b(1).c![2]);", "console.log(a || b);"},
           {"not", "!a?.b(1).c![2]", "!(a || b)"},
           {"await", "await a?.b(1).c![2]", "await (a || b)"},
           {"cast", "(a?.b(1).c![2] as T)", "((a || b) as T)"},
           {"par", "(a?.b(1).c![2])", "(a || b)"}});
    every("python", "a.b(1).c[2]", "(a or b)",
          {{"if", "if a.b(1).c[2]:\n    ", "if a or b:\n    "},
           {"ifn", "if not a.b(1).c[2]:\n    ", "if not (a or b):\n    "},
           {"for", "for x in a.b(1).c[2]:\n    ", "for x in a or b:\n    "},
           {"fori", "for i, x in enumerate(a.b(1).c[2]):\n    ", "for i, x in enumerate(a or b):\n    "},
           {"while", "while a.b(1).c[2]:\n    ", "while a or b:\n    "},
           {"with", "with a.b(1).c[2] as f:\n    ", "with a or b as f:\n    "},
           {"match", "match a.b(1).c[2]:\n    case _:\n        ", "match a or b:\n    case _:\n        "},
           {"ret", "return a.b(1).c[2]", "return a or b"},
           {"var", "x = a.b(1).c[2]", "x = a or b"},
           {"raise", "raise a.b(1).c[2]", "raise a or b"},
           {"assert", "assert a.b(1).c[2]", "assert a or b"},
           {"print", "print(a.b(1).c[2])", "print(a or b)"},
           {"not", "not a.b(1).c[2]", "not (a or b)"},
           {"len", "len(a.b(1).c[2])", "len(a or b)"},
           {"await", "await a.b(1).c[2]", "await (a or b)"},
           {"par", "(a.b(1).c[2])", "(a or b)"}});
    check("C's have none of C++'s", names("c", "a."), "if ifn fori while switch ret assert not deref ref par");
    check("JavaScript's have no types", took("javascript", "a.", "cast"), "none");
}

void reach() {
    // What a value is.
    check("a call of a template", took("cpp", "x = std::max<int>(a, b).", "not"), "x = !std::max<int>(a, b)");
    check("a type built in place", took("cpp", "f(P{1, 2}.", "move"), "f(std::move(P{1, 2})");
    check("::name", took("cpp", "::now().", "ret"), "return ::now();");
    check("Rust's f::<T>()", took("rust", "a.collect::<Vec<u8>>().", "ret"), "return a.collect::<Vec<u8>>();");
    check("Rust's macros", took("rust", "vec![1, 2].", "for"), "for x in vec![1, 2] {\n    \n}");
    check("a tuple's member", took("rust", "p.0.", "ret"), "return p.0;");
    check("a string", took("python", "x = \"a.b\".", "len"), "x = len(\"a.b\")");
    check("await goes with its call", took("typescript", "await f().", "log"), "console.log(await f());");
    check("and is an operand in brackets", took("typescript", "x = await f().", "not"), "x = !(await f())");
    check("new too", took("typescript", "new Map(a).", "const"), "const x = new Map(a);");
    check("a call in the middle of an expression: it alone", took("cpp", "ok = a && b.c().", "not"), "ok = a && !b.c()");
    check("over lines", took("cpp", "    a\n        .b()\n        .c()\n        .", "ret"), "    return a\n        .b()\n        .c();");
    // The whole expression.
    check("a comparison", took("cpp", "a.b() == c->d.", "if"), "if (a.b() == c->d) {\n    \n}");
    check("one with a sign before", took("cpp", "f();\n*p.", "ret"), "f();\nreturn *p;");
    check("a sum as an operand", took("cpp", "a + b.", "fori"), "for (size_t i = 0; i < (a + b); ++i) {\n    \n}");
    check("a ?:", took("cpp", "a ? b : c.", "ret"), "return a ? b : c;");
    check("Python's words", took("python", "a not in b.c and d.", "if"), "if a not in b.c and d:\n    ");
    check("Python's a if b else c", took("python", "a if b else c.", "ret"), "return a if b else c");
    check("a range", took("rust", "0..=n.", "for"), "for x in 0..=n {\n    \n}");
    check("a range in brackets", took("rust", "(0..n).", "for"), "for x in 0..n {\n    \n}");
    check("Rust's if is a value", took("rust", "let x = a == b.", "if"), "let x = if a == b {\n    \n}");
    check("and in a closure, of its body", took("rust", "f(|x| x.", "match"), "f(|x| match x {\n    _ => ,\n}");
    // Brackets that say something are kept.
    check("Python's lines held together", took("python", "(a\n + b).", "ret"), "return (a\n + b)");
    check("a tuple", took("python", "(a, b).", "ret"), "return (a, b)");
    check("a call's commas are its own", took("cpp", "(f(a, b)).", "ret"), "return f(a, b);");
    check("two pairs side by side", took("cpp", "(a) + (b).", "ret"), "return (a) + (b);");
    check("a struct in Rust", took("rust", "(P { x: 1 }).", "if"), "if (P { x: 1 }) {\n    \n}");
}

void places() {
    // Where a statement can start.
    for (const char* before : {"", "{\n    ", "f();\n", "if (x) ", "else ", "if (x) {\n}\n", "#include <a>\n", "case 1: ", "// a. comment\n", "MACRO(x)\n"})
        check(std::string("a statement after ") + before, took("cpp", std::string(before) + "a.", "ret"), std::string(before) + "return a;");
    for (const char* before : {"x = ", "f(", "return ", "auto ", "x += ", "a[", "f(b, ", "for (;;", "if ("})
        check(std::string("none after ") + before, took("cpp", std::string(before) + "a.", "ret"), "none");
    for (const char* before : {"", "x = 1\n", "if x: ", "else: ", "def f():\n    ", "f(a,\n  b)\n"})
        check(std::string("Python: a statement after ") + before, took("python", std::string(before) + "a.", "ret"), std::string(before) + "return a");
    for (const char* before : {"x = ", "if ", "for y in ", "f(", "{\n", "lambda: ", "return "})
        check(std::string("Python: none after ") + before, took("python", std::string(before) + "a.", "ret"), "none");
    for (const char* before : {"const y = 1\n", "f()\n", "x => {\n  "})
        check(std::string("TypeScript: a statement after ") + before, took("typescript", std::string(before) + "a.", "ret"), std::string(before) + "return a;");
    check("an arrow's body is none", took("typescript", "x => a.", "ret"), "none");
    check("a value is offered there", took("typescript", "x => a.", "not"), "x => !a");
    // Where there is nothing to take.
    for (const char* text : {".", "1.", "x = 3.", "// a.", "\"a.", "/* a.", "#define X a.", "a..", "a + .", "a /* b */.", "return.", "x;."})
        check(std::string("nothing for ") + text, names("cpp", text), "");
    check("Python: a dot on the next line", names("python", "a\n."), "");
    check("a language with none", names("lua", "a."), "");
}

void texts() {
    check("what a snippet would read as its own", took("typescript", "`${a}\\n$1`.", "log"), "console.log(`${a}\\n$1`);");
    check("a string over lines at the margin", took("typescript", "`a\n  b`.", "log"), "console.log(`a\n  b`);");
    check("one indented: its lines as they were", took("typescript", "    f(`a\n      b`).", "log"), "    console.log(f(`a\n      b`));");
    check("one that would move: not offered", took("typescript", "    f(`a\nb`).", "log"), "none");
    check("a tab in a string: not offered", took("cpp", "f(\"a\tb\").", "ret"), "none");
}

void own() {
    const PostfixTemplate mine[] = {
        {.name = "log", .langs = " cpp ", .body = "log(${EXPR}, \"\\$EXPR\", $1)", .desc = "mine", .takes = PostfixTemplate::kStatement},
        {.name = "ret", .langs = " cpp ", .body = "co_return $EXPR;", .desc = "mine", .takes = PostfixTemplate::kStatement},
        {.name = "neg", .langs = "", .body = "-$OPERAND + $EXPRESS", .desc = "mine"},
    };
    check("one's own", took("cpp", "a + b.", "log", mine), "log(a + b, \"$EXPR\", )");
    check("in place of blit's of that name", took("cpp", "a.", "ret", mine), "co_return a;");
    check("only for its languages", took("rust", "a.", "ret", mine), "return a;");
    check("for a language blit has none for", took("lua", "x = f(1).", "neg", mine), "x = -f(1) + ");
    check("a value alone there", names("lua", "f(1)."), "");
}

void members() {
    const std::string text = "a.len\nb.length\nc.";
    for (const PostfixOffer& o : postfix_offers(text, "python"))
        if (o.name == "len" || o.name == "print") check("a member of that name: " + o.name, o.member ? "yes" : "no", o.name == "len" ? "yes" : "no");
    const auto same = [](const char* label, u8 kind) { return std::string(postfix_same("ret", " return ", label, kind) ? "same" : "other"); };
    check("the server's of the same name", same("ret", 15), "same");
    check("of another it goes by", same("return", 15), "same");
    check("a method of that name", same("ret()", 2), "other");
    check("another snippet", same("retry", 15), "other");
}

}  // namespace

int main() {
    templates();
    reach();
    places();
    texts();
    own();
    members();
    std::printf(fails ? "%d failed\n" : "postfix: ok\n", fails);
    return fails ? 1 : 0;
}
