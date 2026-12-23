#pragma once
// The same library, changed (tests/abi/make.sh).
#include <cstdint>

struct Point {
    double weight;
    int x;
    char tag;
};

struct Options {
    int width;
    int height;
    int depth;
};

enum Colour { kRed, kAmber, kGreen, kBlue };

class Shape {
public:
    virtual ~Shape();
    virtual double volume() const;
    virtual double area() const;
    virtual double edge() const;
    int id = 0;
};

double weigh(const Point* p);
int layout(Options o);
int paint(Colour c);
long scale(int by, int times);
extern long g_count;
extern "C" int c_api(int a, long b);
int added_one(int x);
