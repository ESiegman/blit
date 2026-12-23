#pragma once
// A small library, as its first version was (tests/abi/make.sh).
#include <cstdint>

struct Point {
    int x;
    char tag;
    double weight;
};

struct Options {
    int width;
    int height;
};

enum Colour { kRed, kGreen, kBlue };

class Shape {
public:
    virtual ~Shape();
    virtual double area() const;
    virtual double edge() const;
    int id = 0;
};

double weigh(const Point* p);
int layout(Options o);
int paint(Colour c);
int scale(int by);
int removed_one(int x);
extern int g_count;
extern "C" int c_api(int a, int b);
