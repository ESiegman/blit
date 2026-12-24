// A hardware layer read from its headers (hwlayer.hpp): each kind of
// argument there is, what is left out and why, what a project says of a
// function, the line of text a function is kept as, and a call's bytes as
// they are read by a person. (That the C made of it carries the calls is
// hostlogic_test.cpp's.)
#include <cstdio>
#include <string>
#include <vector>

#include "hwlayer.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }

// A header as a preprocessor gives it, from its line `line` on.
static HwLayer layer(const std::string& text, const std::map<std::string, HwSaid>& said = {}, int line = 1) {
    return hw_layer("# 1 \"/usr/include/stdint.h\" 1 3 4\n"
                    "typedef unsigned char __uint8_t;\ntypedef __uint8_t uint8_t;\ntypedef signed char int8_t;\ntypedef unsigned short uint16_t;\ntypedef short int16_t;\n"
                    "typedef unsigned int uint32_t;\ntypedef int int32_t;\ntypedef unsigned long uint64_t;\ntypedef unsigned long size_t;\nextern int system_call(int);\n"
                    "# " + std::to_string(line) + " \"/work/hal/hal.h\" 1\n" + text + "\n# 4 \"layer.c\" 2\nint of_the_file(int);\n",
                    {"/work/hal/hal.h"}, said);
}
static std::string all(const HwLayer& l) {
    std::string s;
    for (const HwFunction& f : l.calls) s += f.text() + "\n";
    for (const HwFunction& f : l.left_out) s += "- " + f.name + ": " + f.why + "\n";
    return s;
}

static void kinds() {
    check("numbers, and only the header's own", all(layer("void a(void);\nuint8_t b(int8_t x, uint16_t, unsigned long y);\nextern long long c(char k, _Bool on, short int s);\nfloat d(double v);")),
          "a()->void\nb(x:i8,a2:u16,y:u64)->u8\nc(k:char,on:bool,s:i16)->i64\nd(v:f64)->f32\n");
    check("bytes with their number beside them", all(layer("int i2c_write(uint8_t a, const uint8_t* data, size_t length);\nint i2c_read(uint8_t a, uint8_t *data, size_t length);\nint spi(uint8_t* tx, uint16_t n);")),
          "i2c_write(a:u8,data:in u8[],length:u64)->i32\ni2c_read(a:u8,data:out u8[],length:u64)->i32\nspi(tx:inout u8[],n:u16)->i32\n");
    check("structs, arrays in them, an enum, one written through its address",
          all(layer("typedef enum { OK, BAD = 4, WORSE } status;\nstruct r { int16_t v[3]; struct { uint8_t lo, hi; } at; status s; };\nstatus get(struct r* out);\nvoid set(const struct r *in);\nvoid by(struct r x);\nvoid one(uint32_t* ticks);")),
          "get(out:out {v:i16[3],at:{lo:u8,hi:u8},s:enum<OK=0,BAD=4,WORSE=5>}*)->enum<OK=0,BAD=4,WORSE=5>\n"
          "set(in:in {v:i16[3],at:{lo:u8,hi:u8},s:enum<OK=0,BAD=4,WORSE=5>}*)->void\n"
          "by(x:{v:i16[3],at:{lo:u8,hi:u8},s:enum<OK=0,BAD=4,WORSE=5>})->void\n"
          "one(ticks:out u32*)->void\n");
    check("text, and what only the board knows", all(layer("struct uart;\ntypedef struct { volatile uint32_t DR; } regs;\nvoid say(const char* text);\nconst char* name(void);\nstruct uart* open_uart(int n);\nvoid put(struct uart* u, char c);\nvoid port(regs* r);")),
          "say(text:text)->void\nname()->text\nopen_uart(n:i32)->handle\nput(u:handle,c:char)->void\nport(r:handle)->void\n");
    const std::string out = all(layer("typedef void (*tick)(void*);\nvoid on(tick f, void* user);\nint print(const char* f, ...);\nstruct p { char* s; };\nvoid sp(struct p* x);\nvoid raw(uint8_t* where);\nunion u { int a; float b; };\nvoid un(union u x);\nvoid at(int m[2][3]);\nstatic inline int twice(int x) { return 2 * x; }\nextern int counter;"));
    for (const char* const part : {"- on: f is a function: the board cannot call the logic\n", "- print: it takes a variable number of arguments\n", "- sp: struct p has a pointer in it (s)\n", "- raw: how many bytes where has is not told", "- un: union u is a union"})
        check(part, out.find(part) != std::string::npos, true);
    check("a function the header has whole is the logic's", out.find("twice") == std::string::npos && out.find("counter") == std::string::npos, true);
}

static void said() {
    std::map<std::string, HwSaid> s;
    s["wait"].here = true;
    s["raw"].params["where"] = "out[2 * n]";
    s["fifo"].params["data"] = "in[8]";
    s["open_dma"].params["ctx"] = "handle";
    s["odd"].params["x"] = "sideways";
    const HwLayer l = layer("void wait(int ms);\nvoid raw(int n, uint8_t* where);\nvoid fifo(uint8_t* data);\nstruct c { int a; };\nvoid open_dma(struct c* ctx);\nvoid odd(uint8_t* x);", s);
    check("what the project says of its functions", all(l),
          "raw(n:i32,where:out u8[])->void\nfifo(data:in u8[])->void\nopen_dma(ctx:handle)->void\n- odd: x is said to be \"sideways\": in, out or inout, with [how many], or handle\n");
    if (!l.calls.empty()) check("how many, in C", l.calls[0].params[1].count, "2 * n");
    const HwLayer at = layer("\nvoid a(int);\n\n  int\n  b(void);", {}, 10);
    if (at.calls.size() == 2) {
        check("where one is declared", at.calls[0].file + ":" + std::to_string(at.calls[0].line), "/work/hal/hal.h:11");
        check("and the next, over two lines", at.calls[1].line, 14);
    } else check("two functions", static_cast<long long>(at.calls.size()), 2);
    // The number both sides compare: the calls' alone, not where they are or what is left out.
    const HwLayer x = layer("int f(int a);\nvoid g(void);"), y = layer("\n\nint f(int a);\nvoid no(void (*f)(void));\nvoid g(void);"), z = layer("void g(void);\nint f(int a);"), w = layer("int f(short a);\nvoid g(void);");
    check("the same calls", x.number(), y.number());
    check("in another order", x.number() == z.number(), false);
    check("of another type", x.number() == w.number(), false);
}

static std::string bytes(std::initializer_list<int> v) {
    std::string s;
    for (const int b : v) s += static_cast<char>(b);
    return s;
}

static void values() {
    const HwLayer l = layer("typedef enum { OK, NAK = -1 } st;\nstruct r { int16_t v[2]; float t; };\nst get(uint8_t address, uint8_t* data, size_t length);\nst smp(struct r* out);\nvoid say(const char* text);\nint64_t both(int8_t a, uint32_t b);\nvoid wr(const uint16_t* w, int n);");
    for (const HwFunction& f : l.calls) {
        HwFunction again;
        check(("read again: " + f.name).c_str(), hw_function_read(f.text(), &again) ? again.text() : "not read", f.text());
    }
    if (l.calls.size() != 5) return check("five functions", static_cast<long long>(l.calls.size()), 5);
    HwFunction bad;
    for (const char* const t : {"", "f", "f(", "f(a:u8", "f(a:u8)->", "f(a:what)->void", "f(a:u8)->void more", "f(a:{x:u8)->void"}) check(t, hw_function_read(t, &bad), false);
    const std::string asked = bytes({0x48, 3, 2});
    check("what is asked", hw_asked_text(l.calls[0], asked), "address: 72, length: 2");
    check("what is given back", hw_told_text(l.calls[0], asked, bytes({0, 0x1a, 0x80})), "OK, data: [1a 80]");
    check("an enum's negative one", hw_told_text(l.calls[0], asked, bytes({1, 0, 0})), "NAK, data: [00 00]");
    check("a struct", hw_told_text(l.calls[1], bytes({2}), bytes({0, 1, 4, 0, 0, 0xc0, 0x3f})), "OK, out: {v: [-1, 2], t: 1.5}");
    check("text", hw_asked_text(l.calls[2], bytes({4, 'a', '"', '\n'})), "text: \"a\\\"\\n\"");
    check("no text", hw_asked_text(l.calls[2], bytes({0})), "text: null");
    check("numbers", hw_asked_text(l.calls[3], bytes({0xfe, 0xac, 2})), "a: -2, b: 300");
    check("several numbers", hw_asked_text(l.calls[4], bytes({3, 1, 0x80, 2, 4})), "w: [1, 256], n: 2");
    check("bytes that are not a call's", hw_asked_text(l.calls[0], bytes({0x48})).substr(0, 1), "?");
    check("too many of them", hw_told_text(l.calls[3], bytes({0xfe, 1}), bytes({0, 0})).substr(0, 1), "?");
    std::string b;
    for (const u64 v : {u64{0}, u64{127}, u64{128}, ~u64{0}}) {
        b.clear(), hw_put_u(&b, v);
        size_t at = 0;
        u64 got = 1;
        check("a number put and got", hw_get_u(b, &at, &got) && got == v && at == b.size(), true);
    }
    size_t at = 0;
    u64 v = 0;
    check("one cut short", hw_get_u("\xff", &at, &v), false);
}

static void names() {
    const size_t none = hw_header_rank("a.h");
    for (const char* const yes : {"hal/hal.h", "src/bsp_uart.h", "drivers/spi.h", "board.h"}) check(yes, hw_header_rank(yes) < none, true);
    for (const char* const no : {"app/control.h", "src/halt.h", "util/list.h"}) check(no, hw_header_rank(no) < none, false);
    check("a hal before a board", hw_header_rank("hal/hal.h") < hw_header_rank("board/board.h"), true);
}

int main() {
    kinds();
    said();
    values();
    names();
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed != 0;
}
