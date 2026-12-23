// A C++ object: its symbols are shown by their names in the source.
namespace shape {
struct Square {
    int side;
    int area() const;
};
int Square::area() const { return side * side; }
}  // namespace shape
int sum(const shape::Square* s, unsigned n) {
    int t = 0;
    for (unsigned i = 0; i < n; ++i) t += s[i].area();
    return t;
}
