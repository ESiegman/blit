// Getters and setters for a C++ class (src/editor/accessors.cpp): which
// fields lack them, what each is called and takes, and where they go.
#include <cstdio>
#include <string>

#include "accessors.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// The text with every getter and setter it lacks; | in it is the cursor (else in the first class).
static std::string all(std::string text, const char* newline = "\n") {
    size_t at = text.find('|');
    if (at != std::string::npos) text.erase(at, 1);
    else at = text.find('{') + 1;
    AccessorClass c;
    if (!accessors_read(text, at, "    ", &c)) return "no class";
    std::vector<AccessorPick> picks;
    for (size_t i = 0; i < c.fields.size(); ++i) picks.push_back({i, true, true});
    const PlanEdit e = accessors_write(c, picks, newline);
    if (e.text.empty()) return "nothing, " + std::to_string(c.had) + " had";
    return text.replace(e.start, e.end - e.start, e.text);
}

// What is offered for the fields of a class with these members.
static std::string of(const std::string& members) {
    const std::string text = "class A {\n" + members + "\n};\n";
    AccessorClass c;
    if (!accessors_read(text, 10, "    ", &c)) return "no class";
    std::string out;
    for (const Accessor& x : c.fields) out += (out.empty() ? "" : " | ") + x.get + (x.get.empty() || x.set.empty() ? "" : " ") + x.set;
    return out.empty() ? "none" : out;
}

static void types() {
    check("a number", of("int n_;"), "int n() const { return n_; } void set_n(int n) { n_ = n; }");
    check("a class by reference", of("std::string name_ = \"x\";"), "const std::string& name() const { return name_; } void set_name(const std::string& name) { name_ = name; }");
    check("a template's arguments", of("std::map<std::string, std::vector<int>> by_name_{};"),
          "const std::map<std::string, std::vector<int>>& by_name() const { return by_name_; } void set_by_name(const std::map<std::string, std::vector<int>>& by_name) { by_name_ = by_name; }");
    check("a function in one", of("std::function<void(int, int)> done_;"), "const std::function<void(int, int)>& done() const { return done_; } void set_done(const std::function<void(int, int)>& done) { done_ = done; }");
    check("pointers", of("const char* s_ = nullptr;\nNode *next_;"), "const char* s() const { return s_; } void set_s(const char* s) { s_ = s; } | Node *next() const { return next_; } void set_next(Node *next) { next_ = next; }");
    check("two in one line", of("int *a_, b_ = 2;"), "int *a() const { return a_; } void set_a(int *a) { a_ = a; } | int b() const { return b_; } void set_b(int b) { b_ = b; }");
    check("const: no setter", of("const int n_ = 1;\nconst std::string s_;\nchar* const p_;\nNode& r_;"),
          "int n() const { return n_; } | const std::string& s() const { return s_; } | char* p() const { return p_; } | Node& r() const { return r_; }");
    check("static, mutable, bits", of("static inline int n_ = 0;\nstatic constexpr double k_ = 2.0;\nmutable u32 seen_;\nunsigned flag_ : 1;\nint : 3;"),
          "static int n() { return n_; } static void set_n(int n) { n_ = n; } | static double k() { return k_; } | u32 seen() const { return seen_; } void set_seen(u32 seen) { seen_ = seen; } | unsigned flag() const { return flag_; } void set_flag(unsigned flag) { flag_ = flag; }");
    check("moved", of("std::unique_ptr<Node> node_;"), "const std::unique_ptr<Node>& node() const { return node_; } void set_node(std::unique_ptr<Node> node) { node_ = std::move(node); }");
    check("none for these", of("int a_[4];\nstd::mutex mu_;\nstd::atomic<int> n_;\nvoid (*done_)(int);\nstatic constexpr auto k_ = 1;\nusing T = int;\nstruct In { int x; };\nstruct Later;\nfriend class B;\nenum E { kA, kB };"), "none");
    check("an enum of the file's, by value", of("enum class Mode : int { kA, kB };\nMode mode_ = Mode::kA;\nOther other_;"),
          "Mode mode() const { return mode_; } void set_mode(Mode mode) { mode_ = mode; } | const Other& other() const { return other_; } void set_other(const Other& other) { other_ = other; }");
    check("attributes, macros, comments", of("Q_OBJECT\nQ_PROPERTY(int n READ n)\n[[no_unique_address]] int a_;  // int no;\nalignas(16) float b_;"),
          "int a() const { return a_; } void set_a(int a) { a_ = a; } | float b() const { return b_; } void set_b(float b) { b_ = b; }");
}

static void names() {
    check("one with no mark: get, and another word for the value", of("int size;"), "int get_size() const { return size; } void set_size(int value) { size = value; }");
    check("called value", of("int value;"), "int get_value() const { return value; } void set_value(int new_value) { value = new_value; }");
    check("m_ and mName", of("int m_itemCount;\nint mTotal;"), "int itemCount() const { return m_itemCount; } void setItemCount(int itemCount) { m_itemCount = itemCount; } | int total() const { return mTotal; } void setTotal(int total) { mTotal = total; }");
    check("a word of C++'s", of("int class_;"), "int get_class() const { return class_; } void set_class(int value) { class_ = value; }");
    check("a name that is its type's", of("color color_;"), "const color& get_color() const { return color_; } void set_color(const color& color) { color_ = color; }");
    check("as the class names its own", of("void drawAll();\nint item_count_;"), "int itemCount() const { return item_count_; } void setItemCount(int item_count) { item_count_ = item_count; }");
    check("its getters begin with get", of("int getX() const { return x_; }\nvoid setX(int x);\nint x_, y_;"), "int getY() const { return y_; } void setY(int y) { y_ = y; }");
    check("capitals", of("void Draw();\nColor color_;"), "const Color& GetColor() const { return color_; } void SetColor(const Color& color) { color_ = color; }");
    check("there already, wherever it is written", of("A() : n_(1), ok_{true} {}\nint n() const;\nvoid set_n(int n) { n_ = n; }\nbool is_ok() const { return ok_; }\nprivate:\nint n_;\nbool ok_;"), "void set_ok(bool ok) { ok_ = ok; }");
    check("operators, defaulted, a body with a list", of("bool operator<(const A& o) const { return n_ < o.n_; }\nA(const A&) = default;\nvoid operator()() {}\nint n_;"), "int n() const { return n_; } void set_n(int n) { n_ = n; }");
}

static void places() {
    check("after the last public function", all("class A {\npublic:\n    A();\n    void f();  // does f\n\nprivate:\n    int n_;\n};\n"),
          "class A {\npublic:\n    A();\n    void f();  // does f\n    int n() const { return n_; }\n    void set_n(int n) { n_ = n; }\n\nprivate:\n    int n_;\n};\n");
    check("after one of several lines: apart", all("class A {\n public:\n  void f() {\n    g();\n  }\n private:\n  bool on_;\n};\n"),
          "class A {\n public:\n  void f() {\n    g();\n  }\n\n  bool on() const { return on_; }\n  void set_on(bool on) { on_ = on; }\n private:\n  bool on_;\n};\n");
    check("a class with nothing public", all("class A {\n    int n_;\n};\n"), "class A {\npublic:\n    int n() const { return n_; }\n    void set_n(int n) { n_ = n; }\n\nprivate:\n    int n_;\n};\n");
    check("private said already", all("class A {\nprivate:\n    int n_;\n};\n"), "class A {\npublic:\n    int n() const { return n_; }\n    void set_n(int n) { n_ = n; }\n\nprivate:\n    int n_;\n};\n");
    check("a struct: after its fields", all("struct A {\n\tint n_ = 0;\n};\n"), "struct A {\n\tint n_ = 0;\n\n\tint n() const { return n_; }\n\tvoid set_n(int n) { n_ = n; }\n};\n");
    check("on one line", all("struct A { int n_; };\n"), "struct A { int n_;\n\n    int n() const { return n_; }\n    void set_n(int n) { n_ = n; }\n};\n");
    check("not inside an #if", all("struct A {\n    void f();\n#if X\n    void g();\n#endif\n    int n_;\n};\n"),
          "struct A {\n    void f();\n    int n() const { return n_; }\n    void set_n(int n) { n_ = n; }\n#if X\n    void g();\n#endif\n    int n_;\n};\n");
    check("CRLF", all("struct A {\r\n    void f();\r\n    int n_;\r\n};\r\n", "\r\n"), "struct A {\r\n    void f();\r\n    int n() const { return n_; }\r\n    void set_n(int n) { n_ = n; }\r\n    int n_;\r\n};\r\n");
    check("the innermost class", all("struct A {\n    int a_;\n    struct B {\n        int b_;|\n    };\n};\n"),
          "struct A {\n    int a_;\n    struct B {\n        int b_;\n\n        int b() const { return b_; }\n        void set_b(int b) { b_ = b; }\n    };\n};\n");
    check("on its first line", all("template <class T>\ncla|ss A : public B<class C> {\npublic:\n    T t_;\n};\n"),
          "template <class T>\nclass A : public B<class C> {\npublic:\n    T t_;\n\n    const T& t() const { return t_; }\n    void set_t(const T& t) { t_ = t; }\n};\n");
    check("in none", all("int f() { return 1; }\n|\nstruct A {\n    int n_;\n};\n"), "no class");
    check("nothing lacks", all("struct A {\n    int n() const;\n    void set_n(int n);\n    int n_;\n};\n"), "nothing, 1 had");
}

static void at() {
    const std::string text = "class A {\n    int a_;\n    std::string b_;  // here\n};\n";
    AccessorClass c;
    accessors_read(text, 10, "    ", &c);
    const auto field = [&](const char* where) {
        const size_t i = accessors_at(c, text, text.find(where));
        return i < c.fields.size() ? c.fields[i].field : "none";
    };
    check("the field at the cursor", field("b_"), "b_");
    check("on its line", field("here"), "b_");
    check("on no field's", field("class"), "none");
}

int main() {
    types();
    names();
    places();
    at();
    if (!failed) std::printf("accessors: all passed\n");
    return failed ? 1 : 0;
}
