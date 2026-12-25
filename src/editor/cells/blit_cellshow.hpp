// What a C++ cell is compiled with beside its own code (nativekernel.hpp):
// how an exception nothing caught is said, and, where BLIT_CELL_SHOW is
// set, how a value is.
#include <cstdio>
#include <cstdlib>
#include <cxxabi.h>
#include <exception>
#include <string>
#include <typeinfo>
#ifdef BLIT_CELL_SHOW
#include <sstream>
#include <type_traits>
#include <utility>
#endif

extern "C" void blit_cell_error(const char* text);

namespace blit_cells {

inline std::string name_of(const std::type_info& t) {
    int status = 0;
    char* const s = abi::__cxa_demangle(t.name(), nullptr, nullptr, &status);
    std::string out = s ? s : t.name();
    std::free(s);
    // (Without the namespaces the cells are in.)
    for (size_t at = 0; (at = out.find("blit_c", at)) != std::string::npos;) {
        size_t to = at + 6;
        while (to < out.size() && out[to] >= '0' && out[to] <= '9') ++to;
        if (to > at + 6 && out.compare(to, 2, "::") == 0) out.erase(at, to + 2 - at);
        else at = to;
    }
    return out;
}

[[noreturn]] inline void uncaught() {
    std::string said = "terminated";
    if (const std::exception_ptr e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& x) {
            said = name_of(typeid(x)) + ": " + x.what();
        } catch (const char* x) {
            said = std::string("thrown: ") + x;
        } catch (const std::string& x) {
            said = "thrown: " + x;
        } catch (...) {
            const std::type_info* const t = abi::__cxa_current_exception_type();
            said = "thrown: a value of type " + (t ? name_of(*t) : std::string("unknown"));
        }
    }
    blit_cell_error(said.c_str());
    std::_Exit(1);
}
// A cell's own main(), run as a program's is.
inline int program(int (*f)()) { return f(); }
inline int program(int (*f)(int, char**)) {
    char name[] = "cell";
    char* words[] = {name, nullptr};
    return f(1, words);
}
[[maybe_unused]] static const std::terminate_handler was = std::set_terminate(uncaught);

#ifdef BLIT_CELL_SHOW
template <class T, class = void>
struct printed : std::false_type {};
template <class T>
struct printed<T, std::void_t<decltype(std::declval<std::ostream&>() << std::declval<const T&>())>> : std::true_type {};
template <class T, class = void>
struct called : std::false_type {};  // (a lambda, whose << would be a function pointer's)
template <class T>
struct called<T, std::void_t<decltype(&T::operator())>> : std::true_type {};
template <class T, class = void>
struct listed : std::false_type {};
template <class T>
struct listed<T, std::void_t<decltype(std::declval<const T&>().begin() != std::declval<const T&>().end()), decltype(*std::declval<const T&>().begin())>> : std::true_type {};
template <class T, class = void>
struct pointing : std::false_type {};  // (a unique_ptr, an optional)
template <class T>
struct pointing<T, std::void_t<decltype(static_cast<bool>(std::declval<const T&>())), decltype(*std::declval<const T&>())>> : std::true_type {};

template <class T>
void say(std::ostream& o, const T& v, bool inside);

template <class A, class B>
void say_pair(std::ostream& o, const std::pair<A, B>& v) {
    o << "(";
    say(o, v.first, true);
    o << ", ";
    say(o, v.second, true);
    o << ")";
}
template <class T>
struct paired : std::false_type {};
template <class A, class B>
struct paired<std::pair<A, B>> : std::true_type {};

template <class It, class End>
void say_all(std::ostream& o, It at, const End& end) {
    o << "{";
    for (int n = 0; at != end; ++at, ++n) {
        if (n) o << ", ";
        if (n == 100) {
            o << "\xE2\x80\xA6";
            break;
        }
        say(o, *at, true);
    }
    o << "}";
}

template <class T>
void say(std::ostream& o, const T& v, bool inside) {
    using D = std::decay_t<T>;
    if constexpr (std::is_same_v<D, bool>) {
        o << (v ? "true" : "false");
    } else if constexpr (std::is_same_v<D, std::nullptr_t>) {
        o << "nullptr";
    } else if constexpr (std::is_same_v<D, char>) {
        o << "'" << v << "'";
    } else if constexpr (std::is_same_v<D, signed char> || std::is_same_v<D, unsigned char>) {
        o << static_cast<int>(v);
    } else if constexpr (std::is_same_v<D, char*> || std::is_same_v<D, const char*>) {
        if (!v) o << "nullptr";
        else if (inside) o << '"' << v << '"';
        else o << v;
    } else if constexpr (std::is_array_v<T>) {
        say_all(o, v, v + std::extent_v<T>);
    } else if constexpr (std::is_convertible_v<const T&, std::string>) {
        if (inside) o << '"' << static_cast<std::string>(v) << '"';
        else o << static_cast<std::string>(v);
    } else if constexpr (printed<T>::value && !called<T>::value) {
        o << v;
    } else if constexpr (std::is_enum_v<T>) {
        o << static_cast<long long>(v);
    } else if constexpr (paired<T>::value) {
        say_pair(o, v);
    } else if constexpr (listed<T>::value) {
        say_all(o, v.begin(), v.end());
    } else if constexpr (pointing<T>::value && !called<T>::value) {
        if (!static_cast<bool>(v)) o << "nothing";
        else say(o, *v, true);
    } else if constexpr (called<T>::value) {
        o << "<function>";
    } else {
        o << "<" << name_of(typeid(T)) << ">";
    }
}

// (EXPR) after a comma: shown, unless it gives nothing.
struct Shower {};
template <class T>
void operator,(Shower, T&& v) {
    std::ostringstream o;
    o << std::boolalpha;
    say(o, v, false);
    std::fflush(stdout);
    std::printf("%s\n", o.str().c_str());
}

template <class T>
void variable(const char* name, const T& v) {
    std::ostringstream o, shape;
    say(o, v, true);
    if constexpr (std::is_array_v<T>) shape << std::extent_v<T>;
    else if constexpr (listed<T>::value) {
        size_t n = 0;
        for (auto at = v.begin(); at != v.end() && n < 10000000; ++at) ++n;
        shape << n;
    }
    std::string value = o.str();
    for (char& c : value)
        if (c == '\x1f' || c == '\x1d') c = ' ';
    std::printf("%s\x1f%s\x1f%s\x1f%s\x1d", name, name_of(typeid(T)).c_str(), shape.str().c_str(), value.c_str());
}
#endif

}  // namespace blit_cells
