#include "shape.h"

Shape::~Shape() = default;
double Shape::area() const { return id; }
double Shape::edge() const { return id * 2; }
double weigh(const Point* p) { return p->weight * p->x; }
int layout(Options o) { return o.width * o.height; }
int paint(Colour c) { return c; }
int scale(int by) { return by * 2; }
int removed_one(int x) { return x + 1; }
int g_count = 3;
int c_api(int a, int b) { return a + b; }
