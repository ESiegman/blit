// Constraints that fail, for tests/conceptfail_test.cpp: shapes, drawn by templates that ask for certain things of them.
template <class T, class U>
inline constexpr bool same = false;
template <class T>
inline constexpr bool same<T, T> = true;

template <class T, class U>
concept Same = same<T, U> && same<U, T>;

template <class T>
concept Number = Same<T, int> || Same<T, float> || Same<T, double>;

template <class T>
concept HasArea = requires(const T& t) {
    { t.area() } -> Number;
    typename T::unit;
    t.scale(2);
};

template <class T>
concept Small = sizeof(T) <= 16;

template <class T>
concept Shape = Small<T> && HasArea<T>;

struct Text {
    const char* area() const;
    using unit = int;
};
struct Big {
    char bytes[64];
    void swap(Big&);
};

template <class T>
    requires Shape<T>
void draw(const T&) {}

template <Shape T>
struct Canvas {
    T shape;
};

template <class T>
concept Quiet = requires(T a) {
    { a.swap(a) } noexcept;
    requires sizeof(T) >= 4 && (sizeof(T) < 8 || Same<T, int>);
};

template <class T, class... Rest>
concept AllSame = (Same<T, Rest> && ...);

template <class T>
struct Box {
    void twice() requires Quiet<T> {}
    void add(Number auto n) { n = 0; }
};
struct Calm {
    double at[2];
    void swap(Calm&) noexcept;
};
static_assert(Quiet<Big>);
static_assert(Quiet<Calm>);

template <class... T>
    requires AllSame<int, T...> && (!Small<Big>)
void all(T...) {}

int main() {
    draw(Text{});
    draw(Big{});
    Canvas<int> c;
    Box<Text>().twice();
    Box<Text>().add("three");
    all(1, 2L);
    int plain = "no constraint";
    return 0;
}
