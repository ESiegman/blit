#include "shape.h"

Shape::~Shape() = default;
double Shape::volume() const { return 0; }
double Shape::area() const { return id; }
double Shape::edge() const { return id * 2; }
double weigh(const Point* p) { return p->weight * p->x; }
int layout(Options o) { return o.width * o.height * o.depth; }
int paint(Colour c) { return c; }
long scale(int by, int times) { return by * times; }
long g_count = 3;
int c_api(int a, long b) { return a + int(b); }
int added_one(int x) { return x + 1; }
