// What tests/debuginfo_test.cpp asks of (see make.sh): each kind of type.
#pragma once

using u8 = unsigned char;
using u32 = unsigned int;
using u64 = unsigned long long;

namespace shop {

enum class Color : u8 { kRed, kGreen = 5, kBlue };

struct Base {
    int id;
    virtual int area() const;
};

// A hole after `color`, bit fields, and room at the end.
struct Box : Base {
    Color color;
    u64 width;
    u32 ready : 1, mode : 3;
    static int made;
    int area() const override;
};

template <typename T, int N>
struct Ring {
    T items[N];
    u32 head = 0;
    void push(T x);
    T top() const;
};

union Word {
    u32 whole;
    u8 bytes[4];
};

typedef struct {
    short x, y;
} Point;

template <typename T>
__attribute__((noinline)) T larger(T a, T b) {
    return a > b ? a : b;
}

}  // namespace shop

int scale(int by, const shop::Point& at);
