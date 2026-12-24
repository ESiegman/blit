// The rest of sample.cpp's program: run, it says how much memory each of its
// coroutines asks for, and linked it has the virtual tables sample.cpp's own
// object has not.
#include "sample.hpp"

void* operator new(__SIZE_TYPE__ n) { return printf("frame %d\n", static_cast<int>(n)), malloc(n); }
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, __SIZE_TYPE__) noexcept { free(p); }


void use(const void*) {}
void note(const char*) noexcept {}
int risky(int a) { return a; }
struct Lock { Lock(); ~Lock(); };
Lock::Lock() {}
Lock::~Lock() {}
ui::Shape::~Shape() {}
void ui::Saved::save() {}
void ui::Base::two() {}
ui::Circle::~Circle() {}
double ui::Circle::area() const { return r; }
void ui::Circle::save() {}
void ui::Circle::spin() {}

int main() {
    Wait first{1};
    serving(first).h.destroy();
    once(3).h.destroy();
    return locked(0) + caught(0) + quiet(-1);
}
