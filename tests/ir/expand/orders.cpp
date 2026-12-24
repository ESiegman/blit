// What C++ leaves unsaid, for tests/cxxexpand_test.cpp.
#define TWICE(x) ((x) + (x))
inline int live = 0;
struct Text {
    const char* at;
    int size;
    Text(const char* s) : at(s), size(0) { while (s[size]) ++size; ++live; }
    Text(const Text& o) : at(o.at), size(o.size) { ++live; }
    ~Text() { --live; }
    explicit operator bool() const { return size != 0; }
    friend Text operator+(const Text& a, const Text& b) { return a.size > b.size ? a : b; }
};
struct Items {
    int of[4] = {3, 1, 4, 1};
    const int* begin() const { return of; }
    const int* end() const { return of + 4; }
};
struct Shape { int sides = 0; };
struct Square : Shape { Square() { sides = 4; } };

int length(const Text& t) { return t.size; }
int sides(const Shape& s) { return s.sides; }
Items stock() { return {}; }

long total(const Items& items, short weight) {
    long sum = 0;
    for (int n : items) sum += n * weight;
    for (const int& n : stock()) {
        if (n == 1) continue;
        sum += 'a' + n;
    }
    double part[] = {0.5, 1.5};
    for (auto p : part) sum += p;
    return sum;
}

struct Order {
    int base = 10;
    int price(int each) {
        auto one = [this, each](int n) { return base + n * each; };
        auto copy = [*this] { return base; };
        return one(2) + copy();
    }
};

template <class Range>
int count(const Range& r) {
    int n = 0;
    for (const auto& x : r) n += x > 1;
    return n;
}

int main() {
    Items items;
    int calls = 0, step = 2;
    auto add = [&calls, step, big = 1 + step](int n) mutable { ++calls; return step++ + big + n; };
    auto same = [](auto v) { return v; };
    int (*negate)(int) = [](int n) { return -n; };
    const Text& longer = Text("ab") + "abcd";
    Square square;
    unsigned char low = 300 + calls;
    if (longer) add(1);
    int all = length("four") + sides(square) + add(same(3)) + negate(1) + TWICE(low) + longer.size;
    return static_cast<int>(total(items, 2)) + Order().price(3) + count(items) + all + live;
}
