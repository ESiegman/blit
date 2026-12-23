#include "shapes.hpp"

namespace shop {

int Base::area() const { return id; }
int Box::area() const { return static_cast<int>(width) * id; }
int Box::made = 3;

template <typename T, int N>
__attribute__((noinline)) void Ring<T, N>::push(T x) {
    items[head++ % N] = x;
}
template <typename T, int N>
__attribute__((noinline)) T Ring<T, N>::top() const {
    return items[(head - 1) % N];
}

Ring<int, 4> small;
Ring<u64, 8> large;
Word word;

}  // namespace shop

using Step = int (*)(int, const shop::Point&);
Step volatile step = scale;
const char* const names[2] = {"one", "two"};

extern "C" int run(int count) {
    static int calls;
    shop::Box box;
    box.id = count, box.width = 2, box.color = shop::Color::kGreen, box.mode = 5;
    shop::Point at{1, 2};
    int sum = box.area() + ++calls;
    for (int i = 0; i < count; ++i) {
        const int next = step(i, at);
        shop::small.push(next);
        sum += shop::larger(next, shop::small.top());
    }
    shop::large.push(static_cast<u64>(sum));
    return sum + names[count & 1][0] + static_cast<int>(shop::word.whole);
}
