// Documentation comments from signatures (src/editor/docstub.cpp).
#include <cstdio>
#include <string>

#include "../src/editor/docstub.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
}

static std::string sig(const DocSig& s) {
    std::string out = s.name + "(";
    for (const std::string& p : s.params) out += p + ",";
    out += ")";
    for (const std::string& o : s.outputs) out += " " + o;
    return out + (s.returns ? " returns" : "") + (s.raises ? " raises" : "");
}

int main() {
    DocSig s;
    check("C", docstub_c("static int add(int a, const char *b[], void (*cb)(int), unsigned) {", &s) ? sig(s) : "no", "add(a,b,cb,) returns");
    check("C void", docstub_c("void reset(void);", &s) ? sig(s) : "no", "reset()");
    check("C++ template and qualified", docstub_c("template <typename T> std::vector<T> Box::take(std::map<int, T> m, size_t n = 4) const {", &s) ? sig(s) : "no", "take(m,n,) returns");
    check("C++ trailing return", docstub_c("auto f(int x) -> void {", &s) ? sig(s) : "no", "f(x,)");
    const auto c = [&](const char* text, const char* record = "") { return docstub_c(text, &s, record) ? sig(s) : std::string("no"); };
    check("C, a call is no function", c("printf(\"%d\", n);") + c("n = strlen(s);") + c("return f(a);") + c("else f(a);") + c("p->reset(a);") + c("std::cout << f(a);") + c("int n = f(a);") + c("if (f(a)) {") + c("while (n) f(a);") + c("reset();"), "nononononononononono");
    check("C, nor a variable, nor an assertion", c("Box b(1, \"x\");") + c("static_assert(sizeof(int) == 4);") + c("case f(a):") + c("co_return f(a);") + c("(void)f(a);"), "nonononono");
    check("C++ constructors and destructors", c("Box(int a);", "Box") + c("Box(int a);") + c("Box(int a) : a_(a) {") + c("Box::Box(int a) {") + c("Box() = default;") + c("~Box();") + c("explicit Box(int a) noexcept;"), "Box(a,)noBox(a,)Box(a,)Box()~Box()Box(a,)");
    check("C++ specifiers", c("extern \"C\" int f(int a);") + c("__attribute__((noreturn)) static void f(int a);") + c("public: [[nodiscard]] virtual std::map<int, T>& f(int a) const = 0;") + c("decltype(x) f(int a);") + c("template <class T> requires (N > 1) const T* f(T a);"),
          "f(a,) returnsf(a,)f(a,) returnsf(a,) returnsf(a,) returns");
    check("C, a macro that says what returns", c("CJSON_PUBLIC(char *) cJSON_Print(const cJSON *item);") + c("API(void) f(int a);"), "cJSON_Print(item,) returnsf(a,)");
    check("C, defaults that shift, compare and part digits", c("void f(unsigned m = 1 << 3, bool on = 2 > 0, int n = 1'024, std::map<int, int> t = std::map<int, int>(), int k = a < b, bool g = c > d, vector<vector<int>> v = {}, char q = ',') {"), "f(m,on,n,t,k,g,v,q,)");
    check("C, unnamed parameters", c("void f(std::string, unsigned int, const Foo, struct foo, enum E, const std::string&, long long, char *restrict, [[maybe_unused]] Foo, std::vector<int>);"), "f()");
    check("C, named ones", c("void f(std::string s, unsigned int n, const Foo a, struct foo b, int (&row)[4], int (*cb)(int), [[maybe_unused]] Foo c, long d[3]);"), "f(s,n,a,b,row,cb,c,d,)");
    check("C++ operators", c("bool operator()(const A& a, const A& b) const {") + c("bool operator==(const A& o) const;") + c("Box& Box::operator=(const Box& o) {") + c("explicit operator bool() const;") + c("void* operator new[](size_t n);") + c("void operator()();"),
          "operator()(a,b,) returnsoperator==(o,) returnsoperator=(o,) returnsoperator bool() returnsoperator new[](n,) returnsoperator()()");
    check("no function", docstub_c("int x = 3;", &s) ? "yes" : "no", "no");
    check("Python", docstub_python("def area(self, w: float, h=2, *args, **kw) -> float:", "", &s) ? sig(s) : "no", "area(w,h,*args,**kw,) returns");
    check("Python, a body that returns and raises", docstub_python("async def go(a):", "if a:\n    raise ValueError(a)\nreturn a + 1\n", &s) ? sig(s) : "no", "go(a,) returns raises");
    check("Python -> None", docstub_python("def f(x) -> None:", "return x\n", &s) ? sig(s) : "no", "f(x,)");
    check("MATLAB", docstub_matlab("function [y, err] = smooth(x, n)", &s) ? sig(s) : "no", "smooth(x,n,) y err returns");
    check("MATLAB, one output", docstub_matlab("function y = sq(x)", &s) ? sig(s) : "no", "sq(x,) y returns");
    docstub_c("int add(int a, int b) {", &s);
    check("Doxygen", docstub_text("c", s, ""), "/**\n * @brief ${1:Summary.}\n *\n * @param a ${2:}\n * @param b ${3:}\n * @return ${4:}\n */$0");
    docstub_python("def f(a) -> int:", "", &s);
    check("Google", docstub_text("python", s, "google"), "\"\"\"${1:Summary.}\n\nArgs:\n    a: ${2:Description.}\n\nReturns:\n    ${3:Description.}\n\"\"\"$0");
    check("NumPy", docstub_text("python", s, "numpy"), "\"\"\"${1:Summary.}\n\nParameters\n----------\na : ${2:type}\n    ${3:Description.}\n\nReturns\n-------\n${4:type}\n    ${5:Description.}\n\"\"\"$0");
    check("Sphinx", docstub_text("python", s, "sphinx"), "\"\"\"${1:Summary.}\n\n:param a: ${2:}\n:return: ${3:}\n\"\"\"$0");
    docstub_matlab("function y = sq(x)", &s);
    check("MATLAB help", docstub_text("matlab", s, ""), "%SQ ${1:One line: what it does.}\n%   y = SQ(X) ${2:More about it.}\n%\n%   Inputs:\n%     x - ${3:}\n%\n%   Outputs:\n%     y - ${4:}$0");
    // JavaScript and TypeScript.
    const auto js = [&](const char* text) { return docstub_js(text, false, &s) ? sig(s) : std::string("no"); };
    const auto ts = [&](const char* text) { return docstub_js(text, true, &s) ? sig(s) : std::string("no"); };
    check("JS", js("export async function load(url, { retries = 3 } = {}, ...rest) {\n  return fetch(url);\n}"), "load(url,[param1],...rest,) returns");
    check("JS, no return of its own", js("function each(xs, f = () => 1) {\n  xs.map((x) => { return f(x); });\n  xs.map(function (x) { throw 1; });\n  return;\n}"), "each(xs,[f],)");
    check("JS, it throws", js("function f() {\n  if (a) { throw new Error('}'); }\n}"), "f() raises");
    check("JS arrow", js("const add = (a, b) => a + b;"), "add(a,b,) returns");
    check("JS arrow, one name, a body", js("const log = x => { console.log(x) }"), "log(x,)");
    check("JS a name given a function", js("handler = async function named(e) { return 1 }"), "handler(e,) returns");
    check("JS method", js("  static async *items(from) {\n    yield from;\n  }"), "items(from,)");
    check("JS private and computed", js("#go(a) {}") + js("[Symbol.iterator]() { return this }"), "#go(a,)[Symbol.iterator]() returns");
    check("JS accessors", js("get size() { return 1 }") + js("set size(n) { return }") + js("get(k) { return 1 }"), "size() returnssize(n,)get(k,) returns");
    check("JS object's member", js("onClick: (e) => { stop(e) },"), "onClick(e,)");
    check("JS strings and comments", js("function f(a = ')', /* b, */ c) // {\n{ }"), "f([a],c,)");
    check("JS no function", js("foo(a, b);") + js("if (a) {") + js("const x = 3;") + js("return f(a)") + js("class A {") + js("const y = f(a);"), "nononononono");
    check("TS, a default that compares", ts("function f(a = 1 < 2, b: Map<string, T> = new Map<string, T>(), c = x > 3): void {"), "f(a,b,c,)");
    check("TS", ts("export function pick<T extends (a: number) => void, K>(this: Foo, obj: Map<string, T>, cb?: (x: T, y: K) => void, n = 2): Promise<T[]> {"), "pick(obj,cb,n,) returns");
    check("TS void", ts("async run(a: string): Promise<void> {") + ts("f(a: number): void;"), "run(a,)f(a,)");
    check("TS declared", ts("declare function f(a: number): { a: string };") + ts("abstract area(): number;"), "f(a,) returnsarea() returns");
    check("TS constructor", ts("constructor(private readonly db: Db, @Inject(X) public log: Log) { return }"), "constructor(db,log,)");
    check("TS arrow with a type", ts("const f: (a: number) => string = (a) => String(a);") + ts("export const g = <T,>(a: T): void => {"), "f(a,) returnsg(a,)");
    check("TS a member's type", ts("done: (a: number) => void;"), "done(a,)");
    check("TS a decorator", ts("@Get('/a(')\n@Auth()\nlist(@Query() q: Q) { return [] }"), "list(q,) returns");
    check("TS no function", ts("foo(a);") + ts("x: number;"), "nono");
    js("function f(a, b = 1, ...$c) { throw 1; return 2 }");
    check("JSDoc", docstub_text("javascript", s, ""),
          "/**\n * ${1:Summary.}\n *\n * @param {${2:*}} a ${3:}\n * @param {${4:*}} [b] ${5:}\n * @param {${6:...*}} \\$c ${7:}\n * @returns {${8:*}} ${9:}\n * @throws {${10:Error}} ${11:}\n */$0");
    ts("f(a: number): string {");
    check("TSDoc", docstub_text("typescript", s, ""), "/**\n * ${1:Summary.}\n *\n * @param a ${2:}\n * @returns ${3:}\n */$0");
    js("function f() {}");
    check("JSDoc, nothing to say", docstub_text("javascript", s, ""), "/**\n * ${1:Summary.}\n */$0");
    // Java.
    const auto java = [&](const char* text) {
        if (!docstub_java(text, &s)) return std::string("no");
        std::string out = sig(s);
        for (const std::string& t : s.types) out += " <" + t + ">";
        for (const std::string& t : s.throws) out += " throws " + t;
        return out;
    };
    check("Java", java("@Override\n@Route(path = \"/a(\", n = {1})\npublic static <K extends Comparable<K>, V> Map<K, List<V>> group(final List<? extends V> in, @Nullable int[] n, String... more)\n        throws IOException, a.b.Oops {"),
          "group(in,n,more,) returns <K> <V> throws IOException throws a.b.Oops");
    check("Java void and abstract", java("void run();") + java("protected abstract int size();"), "run()size() returns");
    check("Java constructor and record", java("public Point(int x, int y) {") + java("public record Pair<A, B>(A a, B b) {"), "Point(x,y,)Pair(a,b,) <A> <B>");
    check("Java no method", java("run(a);") + java("return f(a);") + java("int x = f(a);") + java("new Foo(a) {") + java("a.b(c);"), "nonononono");
    java("<T> T f(T a) throws E {");
    check("Javadoc", docstub_text("java", s, ""), "/**\n * ${1:Summary.}\n *\n * @param <T> ${2:}\n * @param a ${3:}\n * @return ${4:}\n * @throws E ${5:}\n */$0");
    // Rust.
    const auto rust = [&](const char* text) { return docstub_rust(text, &s) ? sig(s) + (s.unsafe ? " unsafe" : "") : std::string("no"); };
    check("Rust", rust("#[inline]\npub(crate) async fn find<'a, F: Fn(&str) -> bool>(&'a self, mut key: &'a str, f: F, (x, y): (u8, u8)) -> Option<&'a str>\nwhere F: Send {"), "find(key,f,) returns");
    check("Rust, a Result", rust("fn read(p: &Path, sep: char) -> io::Result<()> {"), "read(p,sep,) returns raises");
    check("Rust, nothing returned", rust("pub const fn f() -> ! {") + rust("fn g(self: Box<Self>, _: u8);") + rust("fn h() -> () {}"), "f()g()h()");
    check("Rust unsafe", rust("pub unsafe extern \"C\" fn poke(at: *mut u8) {"), "poke(at,) unsafe");
    check("Rust, an array back", rust("fn f() -> [u8; 4] {"), "f() returns");
    check("Rust no fn", rust("struct A { x: u8 }") + rust("let f = g(a);"), "nono");
    rust("unsafe fn f(a: u8) -> Result<u8, E> {");
    check("rustdoc", docstub_text("rust", s, ""),
          "/// ${1:Summary.}\n///\n/// # Arguments\n///\n/// * `a` - ${2:}\n///\n/// # Errors\n///\n/// ${3:When it fails.}\n///\n/// # Safety\n///\n/// ${4:What the caller must see to.}$0");
    // A Python def found in its file's text: to its colon, and to its body's end.
    const auto def = [](const char* text) {
        PyDefSpan d;
        return docstub_python_def(text, &d) ? d.def + " |" + std::to_string(d.colon) + "," + std::to_string(d.end) : std::string("no");
    };
    check("a def", def("def f(a):\n    return a\n\n\nx = f(1)\n"), "def f(a): |0,2");
    check("a comment after its colon", def("def f(a):  # why: \"so\n    return a\n"), "def f(a): |0,2");
    check("over many lines, colons and brackets in its defaults and comments", def("    async def f(a: int = {1: 2}[1],  # (one:\n          b=\":)\",\n\n          c=')') -> int:\n        pass\n    x = 1\n"),
          "async def f(a: int = {1: 2}[1],             b=\":)\",            c=')') -> int: |3,5");
    check("a backslash at a line's end", def("def f(a) \\\n        -> int:\n    pass\n"), "def f(a)          -> int: |1,3");
    check("its body on its own line", def("def f(a): return a\nx = {\n  1:\n}\n"), "no");
    check("a docstring that ends in a colon, text further left in it", def("def f():\n    \"\"\"One:\nleft:\n    \"\"\"\n    # note\n\n    return 1\n# after\ny = 2\n"), "def f(): |0,7");
    check("a def in a def", def("def f():\n    def g():\n        pass\n    return g\ndef h():\n    pass\n"), "def f(): |0,4");
    check("brackets in the body closed further left", def("def f():\n    x = [\n1,\n]\n    return x\nz = 1\n"), "def f(): |0,5");
    check("CRLF", def("def f(a,\r\n      b):\r\n    pass\r\n\r\nz = 1\r\n"), "def f(a,\r       b): |1,3");
    check("cut short, or no def", def("def f(a,\n") + def("define(a):\n  b\n") + def("def f(a)\n    b\n") + def(""), "nononono");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("docstub: all passed\n");
    return failed ? 1 : 0;
}
