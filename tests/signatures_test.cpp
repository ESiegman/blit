// The signatures of C and C++ files (signatures.hpp): read from text,
// declarations paired with definitions, what of a pair no longer matches,
// one side carried to the other, and the side that is missing written.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "refactorplan.hpp"
#include "signatures.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

using Texts = std::vector<std::string>;

static std::vector<SigSource> read(const Texts& texts) {
    std::vector<SigSource> out;
    for (size_t i = 0; i < texts.size(); ++i) out.push_back({i == 0 ? "a.hpp" : "a" + std::to_string(i) + ".cpp", texts[i], sig_read(texts[i])});
    return out;
}

// Each signature: + a definition, - a declaration, its scope and name, the
// types of its parameters with their names.
static std::string sigs(const std::string& text) {
    const SigFile f = sig_read(text);
    std::string out;
    for (const Signature& s : f.sigs) {
        out += (out.empty() ? "" : "; ") + std::string(s.no_other ? "." : s.defined ? "+" : "-") + (s.own ? "own " : "") + (s.scope.empty() ? "" : s.scope + "::") + s.name + "(";
        for (size_t i = 0; i < s.params.size(); ++i) {
            const SigParam& p = s.params[i];
            out += i ? ", " : "";
            for (size_t w = 0; w < p.type.size(); ++w) out += (w ? " " : "") + p.type[w];
            if (!p.called.empty()) out += " :" + p.called;
            if (!p.value.empty()) out += " =" + text.substr(p.value.a, p.value.b - p.value.a);
        }
        out += ")";
        if (!s.quals_text.empty()) out += " " + s.quals_text;
        for (const std::string& w : s.noexcept_words) out += " " + w;
        if (!s.returns_words.empty()) {
            out += " ->";
            for (const std::string& w : s.returns_words) out += " " + w;
        }
    }
    return out;
}

// Each pair's lines (declaration, definition) and what of it differs.
static std::string pairs(const Texts& texts) {
    const std::vector<SigSource> files = read(texts);
    std::string out;
    for (const SigPair& p : sig_pairs(files)) {
        auto line = [&](SigRef r) {
            const SigSource& f = files[r.file];
            const u64 at = f.file.sigs[r.sig].named.a;
            return std::to_string(r.file) + ":" + std::to_string(std::count(f.text.begin(), f.text.begin() + static_cast<std::ptrdiff_t>(at), '\n') + 1);
        };
        out += (out.empty() ? "" : "; ") + line(p.decl) + " " + line(p.def);
        if (p.diff) out += " " + sig_diff_words(p.diff, files[p.decl.file].file.sigs[p.decl.sig]);
        if (p.names) out += " (names)";
    }
    return out;
}

static std::string made(const Texts& texts, const SigEdits& e) {
    std::string out;
    for (size_t i = 0; i < texts.size(); ++i) {
        const auto it = e.files.find(i);
        if (it == e.files.end()) continue;
        out += (out.empty() ? "" : "|") + plan_made(texts[i], it->second);
    }
    for (const std::string& n : e.notes) out += " [" + n + "]";
    return out;
}

// The first pair that differs (in its names at least), one side carried to
// the other: the files changed, "|" between them. Nothing differs after.
static std::string carry(const Texts& texts, bool from_def) {
    const std::vector<SigSource> files = read(texts);
    const std::vector<SigPair> all = sig_pairs(files);
    const SigPair* p = nullptr;
    for (const SigPair& x : all)
        if (!p && x.diff) p = &x;
    for (const SigPair& x : all)
        if (!p && x.names) p = &x;
    if (!p) return "nothing differs: " + pairs(texts);
    const SigEdits e = sig_carry(files, from_def ? p->def : p->decl, from_def ? p->decl : p->def);
    const size_t which = static_cast<size_t>(p - all.data());
    Texts now = texts;
    for (const auto& [i, edits] : e.files) now[i] = plan_made(texts[i], edits);
    const std::vector<SigPair> then = sig_pairs(read(now));
    std::string left;
    if (then.size() != all.size()) left = " {" + std::to_string(then.size()) + " pairs}";
    else if (then[which].diff) left = " {still differs: " + pairs(now) + "}";
    return made(texts, e) + left;
}
static std::string to_decl(const std::string& h, const std::string& c) { return carry({h, c}, true); }
static std::string to_def(const std::string& h, const std::string& c) { return carry({h, c}, false); }

// The other side of the first signature of `from` that has none, in file `into`.
static std::string create(const Texts& texts, size_t from, size_t into) {
    const std::vector<SigSource> files = read(texts);
    const std::vector<SigPair> all = sig_pairs(files);
    for (size_t i = 0; i < files[from].file.sigs.size(); ++i) {
        const SigRef r{from, i};
        if (files[from].file.sigs[i].no_other || std::ranges::any_of(all, [&](const SigPair& p) { return p.decl == r || p.def == r; })) continue;
        std::string why;
        const SigEdits e = sig_create(files, all, r, into, &why);
        if (!why.empty()) return "no: " + why;
        Texts now = texts;
        for (const auto& [f, edits] : e.files) now[f] = plan_made(texts[f], edits);
        const std::string after = pairs(now);
        const size_t n = sig_pairs(read(now)).size();
        return made(texts, e) + (n == all.size() + 1 && !after.contains("and") && after == pairs(now) && std::ranges::none_of(sig_pairs(read(now)), [](const SigPair& p) { return p.diff != 0; }) ? "" : " {not a pair: " + after + "}");
    }
    return "none is missing";
}

static void test_read() {
    check("plain functions", sigs("int add(int a, int b);\nvoid run(void) { go(); }\nstatic long helper(char const *s, unsigned n) { return 0; }\n"),
          "-add(int :a, int :b) -> int; +run() -> void; +own helper(const char * :s, unsigned int :n) -> long");
    check("a class", sigs("namespace ns { class Widget final : public Base<int> {\npublic:\n  Widget(int w = 3);\n  ~Widget();\n  void draw() const noexcept;\n  int size() const { return n; }\n  Widget& operator=(const Widget&) = default;\n"
                          "  virtual void f(int) = 0;\n  explicit operator bool() const;\n  bool operator()(int x) const;\nprivate:\n  int n{1}, m = 2;\n  std::vector<int> v;\n}; }\n"),
          "-ns::Widget::Widget(int :w =3); -ns::Widget::~Widget(); -ns::Widget::draw() const noexcept -> void; .ns::Widget::size() const -> int; .ns::Widget::operator=(const Widget &) -> Widget &; "
          ".ns::Widget::f(int) -> void; -ns::Widget::operator bool() const; -ns::Widget::operator()(int :x) const -> bool");
    check("defined outside", sigs("ns::Widget::Widget(int w) : n(w), v{1, 2} {}\nns::Widget::~Widget() = default;\nvoid ns::Widget::draw() const noexcept { if (n < 3) { x(); } }\nstd::map<int, std::string> ns::Widget::all(const std::vector<std::pair<int, int>>& p) {}\n"),
          "+ns::Widget::Widget(int :w); +ns::Widget::~Widget(); +ns::Widget::draw() const noexcept -> void; +ns::Widget::all(const std::vector < std::pair < int , int > > & :p) -> std::map < int , std::string >");
    check("types written otherwise", sigs("void f(int const& a, struct Foo* b, unsigned long int c, const int d, int e[4], long long g, signed h);\n"), "-f(const int & :a, Foo * :b, unsigned long :c, int :d, int * :e, long long :g, int :h) -> void");
    check("pointers to functions, arrays, packs", sigs("void on(void (*done)(int, char), int (&all)[4], Args&&... args, ...);\n"), "-on(void ( * ) ( int , char ) :done, int ( & ) [ 4 ] :all, Args && ... :args, ...) -> void");
    check("defaults with commas in them", sigs("void f(std::map<int, int> m = {{1, 2}, {3, 4}}, int n = g(1, 2), bool b = 1 < 2, std::function<void(int, int)> h = {});\n"),
          "-f(std::map < int , int > :m ={{1, 2}, {3, 4}}, int :n =g(1, 2), bool :b =1 < 2, std::function < void ( int , int ) > :h ={}) -> void");
    check("templates' names by number", sigs("template <class T, int N>\nstruct Box { void put(T x, int (&a)[N]); template <typename U> U as(T) const; };\ntemplate <class Q, int M> void Box<Q, M>::put(Q x, int (&a)[M]) {}\ntemplate <class Q, int M> template <typename V> V Box<Q, M>::as(Q) const {}\n"),
          "-Box::put($0 :x, int ( & ) [ $1 ] :a) -> void; -Box::as($0) const -> %0; +Box::put($0 :x, int ( & ) [ $1 ] :a) -> void; +Box::as($0) const -> %0");
    check("a return type after", sigs("auto f(int a) -> decltype(a) { return a; }\nauto g() noexcept(false) -> std::vector<int>;\n"), "+f(int :a) -> decltype ( #0 ); -g() -> std::vector < int >");
    check("macros and attributes", sigs("class EXPORT Widget {\n  Q_OBJECT\n  Q_PROPERTY(int size READ size)\npublic slots:\n  API_CALL(2) void go(int n) GUARDED_BY(mu);\n  [[nodiscard]] EXPORT int size() const;\n};\nHRESULT WINAPI Open(HANDLE h);\nTEST(Suite, Name) { x(); }\n"),
          "-Widget::go(int :n) -> void; -Widget::size() const -> int; -Open(HANDLE :h) -> HRESULT");
    check("not functions", sigs("int x(3);\nFoo y(a.b, 1);\nint z = f(2);\nauto l = [](int a) { return a; };\nusing F = void(int);\ntypedef void (*G)(int);\nint a[3] = {1, 2, 3}, b{4};\nstatic_assert(sizeof(int) == 4);\nenum class E : int { a, b };\ntemplate void f<int>(int);\nvoid (*signal(int s, void (*h)(int)))(int);\nstruct { int q; } v;\nint last();\n"),
          "-last() -> int");
    check("C", sigs("extern \"C\" {\nstruct node *next(struct node *n);\n}\nextern \"C\" int one(void);\nstruct point { int x, y; };\nstruct point mid(struct point a, enum kind k) { struct point p = {0}; return p; }\nint main(int argc, char **argv) { return 0; }\n"),
          "-next(node * :n) -> node *; -one() -> int; +mid(point :a, kind :k) -> point; +own main(int :argc, char * * :argv) -> int");
    check("an #else that begins the function again", sigs("#if A\nvoid f(int a) {\n#else\nvoid f(long a) {\n#endif\n  g();\n}\n#if 0\nvoid gone();\n#endif\nvoid h();\n"), "+f(int :a) -> void; -h() -> void");
    check("comments, strings and raw strings", sigs("void f(int a /* , int b */, // more)\n  int c);\nconst char* s = R\"x(void no(); )\" )x\";\nchar q = '\"'; void g();\n"), "-f(int :a, int :c) -> void; -g() -> void");
    check("contracts and the kernel's macros", sigs("int f(int a) pre(a > 0) post(r: r != a);\nauto g(int a) -> int pre [[likely]] (a > 0) { return a; }\nstatic void h(int* q) __must_hold(q) {}\nint pre(int x);\n"), "-f(int :a) -> int; +g(int :a) -> int; +own h(int * :q) -> void; -pre(int :x) -> int");
    check("requires", sigs("template <class T> requires std::integral<T> && (sizeof(T) > 1) void f(T a);\ntemplate <class T> T g(T a) requires requires(T x) { x + 1; };\n"), "-f(%0 :a) -> void; -g(%0 :a) -> %0");
    check("a friend is the namespace's", sigs("namespace n { struct A { friend bool operator==(const A& a, const A& b); friend class B; }; }\n"), "-n::operator==(const A & :a, const A & :b) -> bool");
    check("no name, and a namespace with none", sigs("namespace { void f() {} }\ninline namespace v1 { void g(); }\n"), "+own f() -> void; -g() -> void");
    check("a file half typed", sigs("void f(int a,\nvoid g(int b) {\n}\nint h();\n"), "-h() -> int");
    check("a specialization", sigs("template <> void f<int>(int a) {}\ntemplate <> struct A<int> { void g(); };\nvoid A<int>::g() {}\n"), "+f<int>(int :a) -> void; -A<int>::g() -> void; +A<int>::g() -> void");
}

static void test_at() {
    const std::string text = "struct A {\n    int a(); int b();  // two\n\n    int c() {\n        return 1;\n    }\n};\n";
    const SigFile f = sig_read(text);
    auto at = [&](std::string_view word, u64 more = 0) {
        const size_t i = sig_at(f, text, text.find(word) + more);
        return i == ~size_t{0} ? std::string("none") : f.sigs[i].name;
    };
    check("in its indent", at("    int a"), "a");
    check("on it", at("b();"), "b");
    check("after it", at("two"), "b");
    check("on an empty line", at("\n\n", 1), "none");
    check("in a body", at("return"), "c");
    check("on the class's line", at("struct"), "none");
}

static void test_pairs() {
    check("a class and its functions", pairs({"namespace n {\nstruct A {\n  A(int a = 1);\n  void f(const std::string& s) const;\n  int g();\n};\nvoid h(int);\n}\n", "using namespace std;\nnamespace n {\nA::A(int a) {}\nvoid A::f(string const& s) const {}\nint A::g() { return 1; }\nvoid h(int x) {}\n}\n"}),
          "0:3 1:3; 0:4 1:4; 0:5 1:5; 0:7 1:6");
    check("using namespace", pairs({"namespace n { struct A { void f(int); }; }\n", "using namespace n;\nvoid A::f(long) {}\n"}), "0:1 1:2 parameters");
    check("what differs", pairs({"struct A {\nvoid a(int);\nint b();\nvoid c();\nvoid d() noexcept;\nconstexpr int e();\nvoid f(int x);\n};\n", "void A::a(int, int) {}\nlong A::b() {}\nvoid A::c() const {}\nvoid A::d() {}\nint A::e() {}\nvoid A::f(int x = 2) {}\n"}),
          "0:2 1:1 parameters; 0:3 1:2 return type; 0:4 1:3 const; 0:5 1:4 noexcept; 0:6 1:5 constexpr; 0:7 1:6 default argument");
    check("what may differ", pairs({"struct A {\n~A();\nvoid a(const int n, int[]);\nstatic A* b();\nvirtual void c() override;\nIter d();\nstruct Iter {};\n};\nu32 e(u32);\nusing u32 = unsigned int;\n", "A::~A() noexcept {}\nvoid A::a(int count, int* p) {}\nA* A::b() {}\nvoid A::c() {}\nA::Iter A::d() {}\nunsigned e(unsigned n) {}\n"}),
          "0:2 1:1; 0:3 1:2 (names); 0:4 1:3; 0:5 1:4; 0:6 1:5; 0:9 1:6");
    check("names in a function's type, and a type's other name", pairs({"using Kind = Lsp::Kind;\nstruct A {\nvoid f(std::function<void(bool ok, const std::string& s)> done, void (*g)(int n));\nvoid k(Kind k);\nResult r();\n};\n", "struct R { using Result = FrameResult; };\nvoid A::f(std::function<void(bool, const std::string&)> done, void (*g)(int)) {}\nvoid A::k(Lsp::Kind k) {}\nR::Result A::r() {}\n"}),
          "0:3 1:2; 0:4 1:3; 0:5 1:4");
    check("a function and a template of its name in one header", pairs({"int get(void** p);\ntemplate <class T> int get(T** p, int n) { return 0; }\n"}), "");
    check("an overload written where the other is declared", pairs({"int run(T& t);\ninline int run(const T& t) { return 0; }\n", "int run(T& t) {}\n"}), "0:1 1:1");
    check("overloads: each with its own, the one left with the one left", pairs({"void f(int);\nvoid f(char*);\nvoid f(long, long);\n", "void f(char* s) {}\nvoid f(int a) {}\nvoid f(long a, long b, int c) {}\n"}), "0:1 1:2; 0:2 1:1; 0:3 1:3 parameters");
    check("two changed, each like one", pairs({"void f(int a);\nvoid f(Foo x, Bar y);\n", "void f(int a, int b) {}\nvoid f(Foo x, Bar y, int z) {}\n"}), "0:1 1:1 parameters; 0:2 1:2 parameters");
    check("two that cannot be told apart", pairs({"void f(int);\nvoid f(long);\n", "void f(Foo) {}\n"}), "");
    check("const and not", pairs({"struct V {\nint& at(int i);\nint at(int i) const;\n};\n", "int V::at(int i) const {}\nint& V::at(int i) {}\n"}), "0:2 1:2; 0:3 1:1");
    check("defined for two platforms", pairs({"void f(int);\n", "void f(int a) {}\n", "void f(long a) {}\n"}), "0:1 1:1; 0:1 2:1 parameters");
    check("a file's own", pairs({"void f(int);\n", "static void f(long a) {}\nnamespace { void f(char) {} }\n"}), "");
    check("a static one declared above", pairs({"", "static int f(int);\nstatic int f(int a, int b) { return 0; }\n"}), "1:1 1:2 parameters");
    check("a class template", pairs({"template <class T, class U = int> struct B { void f(T, U); B<T, U>& g(); };\ntemplate <class A, class C> void B<A, C>::f(A a, A c) {}\ntemplate <class A, class C> B<A, C>& B<A, C>::g() {}\n"}), "0:1 0:2 parameters; 0:1 0:3");
    check("nested in a class", pairs({"struct A { struct B { void f(int); }; };\n", "void A::B::f() {}\n"}), "0:1 1:1 parameters");
}

static void test_to_decl() {
    check("a parameter added", to_decl("struct A {\n  void f(int a);\n};\n", "void A::f(int a, bool b) { use(b); }\n"), "struct A {\n  void f(int a, bool b);\n};\n");
    check("taken away", to_decl("void f(int a, bool b, char c);\n", "void f(int a, char c) {}\n"), "void f(int a, char c);\n");
    check("the last taken away", to_decl("void f(int a, bool b);\n", "void f(int a) {}\n"), "void f(int a);\n");
    check("all", to_decl("void f(int a, bool b);\n", "void f() {}\n"), "void f();\n");
    check("the first ones", to_decl("void f(void);\n", "void f(int a, int b) {}\n"), "void f(int a, int b);\n");
    check("its type changed, comments and names left", to_decl("void f(int a,  // how many\n       int /*b*/,\n       char* c);\n", "void f(long a, int b, const char* c) {}\n"), "void f(long a,  // how many\n       int /*b*/,\n       const char* c);\n");
    check("one to a line", to_decl("void f(int a,\n       int b);\n", "void f(int a, int b, int c) {}\n"), "void f(int a,\n       int b,\n       int c);\n");
    check("in the middle", to_decl("void f(int a, int b);\n", "void f(int a, char x, int b) {}\n"), "void f(int a, char x, int b);\n");
    check("at the front", to_decl("void f(int a);\n", "void f(char x, int a) {}\n"), "void f(char x, int a);\n");
    check("changed places", to_decl("void f(int a, char b = 'x');\n", "void f(char b, int a) {}\n"), "void f(char b = 'x', int a);\n [a needs a default: one before it has one]");
    check("defaults stay", to_decl("void f(int a = 1, int b=2);\n", "void f(long a, int b) {}\n"), "void f(long a = 1, int b=2);\n");
    check("a default moves to the declaration", to_decl("void f(int a, int b = 2);\n", "void f(int a, int b, int c = 3) {}\n"), "void f(int a, int b = 2, int c = 3);\n|void f(int a, int b, int c) {}\n");
    check("none after one that has", to_decl("void f(int a = 1);\n", "void f(int a, int b) {}\n"), "void f(int a = 1, int b);\n [b needs a default: one before it has one]");
    check("const and noexcept", to_decl("struct A {\n  virtual int f() = 0;\n  int g() override;\n};\n", "int A::g() const noexcept { return 1; }\n"), "struct A {\n  virtual int f() = 0;\n  int g() const noexcept override;\n};\n");
    check("no longer const", to_decl("struct A {\n  int g() const noexcept;\n};\n", "int A::g() { return 1; }\n"), "struct A {\n  int g();\n};\n");
    check("& and a noexcept that names a parameter", to_decl("struct A { void f(int n); };\n", "void A::f(int n) & noexcept(noexcept(g(n))) {}\n"), "struct A { void f(int n) & noexcept(noexcept(g(n))); };\n");
    check("the return type, no longer qualified", to_decl("struct A {\n  struct Iter {};\n  int begin();\n};\n", "A::Iter A::begin() {}\n"), "struct A {\n  struct Iter {};\n  Iter begin();\n};\n");
    check("specifiers and attributes stay", to_decl("struct A {\n  [[nodiscard]] static inline int f();\n};\n", "long A::f() {}\n"), "struct A {\n  [[nodiscard]] static inline long f();\n};\n");
    check("std:: that the source left out", to_decl("struct A { void f(int); };\n", "using namespace std;\nusing ext::Thing;\nvoid A::f(const vector<string>& v, Thing t) {}\n"), "struct A { void f(const std::vector<std::string>& v, ext::Thing t); };\n");
    check("a template's parameters, by the declaration's names", to_decl("template <class T> struct B {\n  void f(T a);\n};\n", "template <class U> void B<U>::f(U a, U* b) {}\n"), "template <class T> struct B {\n  void f(T a, T* b);\n};\n");
    check("a template header", to_decl("struct A {\n  template <class T, int N = 4> void f(T);\n};\n", "template <class T, int N, class V = int> void A::f(T, V v) {}\n"),
          "struct A {\n  template <class T, int N = 4, class V = int> void f(T, V v);\n};\n|template <class T, int N, class V> void A::f(T, V v) {}\n");
    check("made a template", to_decl("struct A {\n  void f(int a);\n};\n", "template <class T> void A::f(T a) {}\n"), "struct A {\n  template <class T>\n  void f(T a);\n};\n");
    check("no longer one", to_decl("struct A {\n  template <class T> void f(T a);\n};\n", "void A::f(int a) {}\n"), "struct A {\n  void f(int a);\n};\n");
    check("requires, constexpr", to_decl("template <class T> void f(T a);\n", "template <class T> requires C<T> constexpr void f(T a) {}\n"), "template <class T> requires C<T> constexpr void f(T a);\n");
    check("renamed", to_decl("void f(int a, int);\n", "void f(int count, int b) { use(count); }\n"), "void f(int count, int);\n");
    check("a pointer to a function", to_decl("void on(int a);\n", "void on(int a, void (*done)(int, char)) {}\n"), "void on(int a, void (*done)(int, char));\n");
    check("a return type after", to_decl("auto f(int a) -> int;\n", "auto f(int a) -> long { return a; }\n"), "auto f(int a) -> long;\n");
    check("one that needs the parameters", to_decl("int f(int a);\n", "auto f(int a) -> decltype(g(a)) { return g(a); }\n"), "auto f(int a) -> decltype(g(a));\n");
    check("a constructor, its list of members", to_decl("struct A {\n  explicit A(int a = 0);\n};\n", "A::A(long a, int b) : a_(a), b_{b} {}\n"), "struct A {\n  explicit A(long a = 0, int b);\n};\n [b needs a default: one before it has one]");
    check("in C", to_decl("#ifndef H\n#define H\nstruct s;\nint put(struct s *s, char c);\n#endif\n", "int put(struct s *s, const char *c, size_t n) { return 0; }\n"), "#ifndef H\n#define H\nstruct s;\nint put(struct s *s, const char *c, size_t n);\n#endif\n");
}

static void test_to_def() {
    check("a parameter added, its default left", to_def("struct A {\n  void f(int a, bool b = true);\n};\n", "void A::f(int a) {}\n"), "void A::f(int a, bool b) {}\n");
    check("const, virtual and override left", to_def("struct A {\n  virtual void f() const noexcept override;\n};\n", "void A::f()\n{\n}\n"), "void A::f() const noexcept\n{\n}\n");
    check("a nested type qualified before the name, not after it", to_def("namespace n {\nstruct A {\n  struct Iter {};\n  Iter f(Iter from);\n};\n}\n", "namespace n {\nvoid A::f() {}\n}\n"), "namespace n {\nA::Iter A::f(Iter from) {}\n}\n");
    check("outside of its namespace", to_def("namespace n {\nstruct R {};\nR f(R a);\n}\n", "int n::f(int a) {}\n"), "n::R n::f(R a) {}\n");
    check("typename in a class template", to_def("template <class T> struct B {\n  struct Iter {};\n  Iter f();\n};\ntemplate <class U> int B<U>::f() {}\n", ""), "template <class T> struct B {\n  struct Iter {};\n  Iter f();\n};\ntemplate <class U> typename B<U>::Iter B<U>::f() {}\n");
    check("renamed in the body too", to_def("struct A {\n  A(int count, int b);\n  int n;\n};\n", "A::A(int n, int b) : n(n) { x.n = n; this->n = n + b; }\n"), "A::A(int count, int b) : n(count) { x.n = count; this->n = count + b; }\n");
    check("not when the body has that name", to_def("void f(int count);\n", "void f(int n) { int count = n; }\n"), " [the body uses count already: n keeps its name in it]");
    check("no name there: the definition's stays", to_def("void f(long, int);\n", "void f(int a, int b) {}\n"), "void f(long a, int b) {}\n");
    check("a default the definition had", to_def("void f(int a = 1);\n", "void f(int a = 1) {}\n"), "void f(int a) {}\n");
    check("the template's names there", to_def("template <class T> struct B {\n  T f(T a, T b);\n};\n", "template <class U> void B<U>::f(U a) {}\n"), "template <class U> U B<U>::f(U a, U b) {}\n");
}

static void test_create() {
    check("a definition, after its neighbour's", create({"namespace n {\nstruct A {\n  A();\n  static int f(const std::string& s, int n = 3) const noexcept;\n  void g();\n};\n}\n", "#include \"a.hpp\"\n\nnamespace n {\n\nA::A()\n{\n}\n\nvoid A::g()\n{\n}\n\n}\n"}, 0, 1),
          "#include \"a.hpp\"\n\nnamespace n {\n\nA::A()\n{\n}\n\nint A::f(const std::string& s, int n) const noexcept\n{\n}\n\nvoid A::g()\n{\n}\n\n}\n");
    check("the first: before the next one's, its comment with it", create({"void f(int a);\nvoid g();\n", "#include \"a.hpp\"\n\n// Goes.\nvoid g() {}\n"}, 0, 1), "#include \"a.hpp\"\n\nvoid f(int a) {\n}\n\n// Goes.\nvoid g() {}\n");
    check("alone in its namespace", create({"namespace n {\nstruct A {\n  struct Iter {};\n  Iter f();\n};\n}\n", "#include \"a.hpp\"\n\nnamespace n {\n\n}  // namespace n\n"}, 0, 1), "#include \"a.hpp\"\n\nnamespace n {\n\nA::Iter A::f() {\n}\n\n}  // namespace n\n");
    check("its namespace opened", create({"namespace n {\nvoid f();\n}\n", "#include \"a.hpp\"\n"}, 0, 1), "#include \"a.hpp\"\n\nnamespace n {\n\nvoid f() {\n}\n\n}  // namespace n\n");
    check("using namespace", create({"namespace n {\nstruct A { struct I {}; I f(I a); };\n}\n", "#include \"a.hpp\"\nusing namespace n;\n"}, 0, 1), "#include \"a.hpp\"\nusing namespace n;\n\nA::I A::f(I a) {\n}\n");
    check("a class template's, in the header", create({"#ifndef H\n#define H\ntemplate <class T, int N = 2>\nstruct B {\n  struct I {};\n  I f(T a);\n};\n#endif\n"}, 0, 0),
          "#ifndef H\n#define H\ntemplate <class T, int N = 2>\nstruct B {\n  struct I {};\n  I f(T a);\n};\n\ntemplate <class T, int N>\ntypename B<T, N>::I B<T, N>::f(T a) {\n}\n\n#endif\n");
    check("a declaration, after its neighbour's", create({"struct A {\npublic:\n  void f();  // first\nprivate:\n  int n;\n};\n", "void A::f() {}\nint A::g(int a = 2) const { return a; }\n"}, 1, 0),
          "struct A {\npublic:\n  void f();  // first\n  int g(int a = 2) const;\nprivate:\n  int n;\n};\n|void A::f() {}\nint A::g(int a) const { return a; }\n");
    check("into a class that has none", create({"struct A {\n    int n;\n};\n", "A::A(int n) : n(n) {}\n"}, 1, 0), "struct A {\n    int n;\n    A(int n);\n};\n");
    check("a free function's, before the guard's end", create({"#ifndef H\n#define H\n\nint f();\n\n#endif\n", "int f() {}\n\nlong g(char *s) {}\n"}, 1, 0), "#ifndef H\n#define H\n\nint f();\nlong g(char *s);\n\n#endif\n");
    check("no such class", create({"struct B {};\n", "void A::f() {}\n"}, 1, 0), "no: A is not declared in the files it includes");
}

// The endings the header and source switch, clangd's checks and these
// signatures all go by.
static void test_endings() {
    std::string both;
    for (const std::string_view e : c_header_endings()) {
        check("a header: " + std::string(e), sig_header("a" + std::string(e)) && sig_file("a" + std::string(e)) ? "yes" : "no", "yes");
        if (std::ranges::contains(c_source_endings(), e)) both += e;
    }
    for (const std::string_view e : c_source_endings()) check("a source: " + std::string(e), sig_file("a" + std::string(e)) && !sig_header("a" + std::string(e)) ? "yes" : "no", "yes");
    check("none is both", both, "");
    check("a template's body is a header's", sig_header("vec.tpp") && sig_header("vec.tcc") && sig_header("vec.ipp") ? "yes" : "no", "yes");
}

int main() {
    test_endings();
    test_at();
    test_read();
    test_pairs();
    test_to_decl();
    test_to_def();
    test_create();
    if (!failed) std::printf("signatures: all passed\n");
    return failed ? 1 : 0;
}
