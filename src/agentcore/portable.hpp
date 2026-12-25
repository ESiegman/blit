#pragma once
// What of the standard library Apple's own compiler lacks for a program that
// is to run on macOS 14 (libc++): the agent for Intel Macs is built with it
// (src/agent/build.sh). Elsewhere these are the standard library's.
#include <charconv>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#if defined(_LIBCPP_VERSION)
#include <cerrno>
#include <cmath>
#include <cstdlib>
#endif

namespace blit {

// All of `s` as a decimal number, as std::from_chars reads one: no space or
// '+' before it, whatever the locale; false for one out of a double's range.
inline bool whole_double(std::string_view s, double* out) {
#if defined(_LIBCPP_VERSION)
    // (libc++'s own is in the library of later systems only.)
    const size_t sign = s.starts_with('-');
    if (s.size() == sign || s[sign] == '+' || s[sign] == '-' || s.find_first_of("xXpP \t\n\v\f\r") != std::string_view::npos || s.find('\0') != std::string_view::npos) return false;
    const std::string text(s);
    char* end = nullptr;
    errno = 0;
    const double v = std::strtod(text.c_str(), &end);  // (the agent sets no locale: "C"'s)
    if (end != text.c_str() + text.size() || (errno == ERANGE && (v == 0 || std::isinf(v)))) return false;
    *out = v;
    return true;
#else
    double v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || end != s.data() + s.size()) return false;
    *out = v;
    return true;
#endif
}

// std::move_only_function, as far as a job needs it: made from anything
// called with these, moved, called, empty or not.
#if defined(__cpp_lib_move_only_function)
template <class F>
using MoveOnlyFunction = std::move_only_function<F>;
#else
template <class F>
class MoveOnlyFunction;
template <class R, class... A>
class MoveOnlyFunction<R(A...)> {
public:
    MoveOnlyFunction() = default;
    MoveOnlyFunction(std::nullptr_t) {}
    template <class F>
        requires(!std::is_same_v<std::remove_cvref_t<F>, MoveOnlyFunction> && std::is_invocable_r_v<R, std::decay_t<F>&, A...>)
    MoveOnlyFunction(F&& f) : held_(std::make_unique<Of<std::decay_t<F>>>(std::forward<F>(f))) {}
    explicit operator bool() const { return held_ != nullptr; }
    R operator()(A... a) { return held_->call(std::forward<A>(a)...); }

private:
    struct Held {
        virtual ~Held() = default;
        virtual R call(A... a) = 0;
    };
    template <class F>
    struct Of final : Held {
        template <class G>
        explicit Of(G&& g) : f(std::forward<G>(g)) {}
        R call(A... a) override { return f(std::forward<A>(a)...); }
        F f;
    };
    std::unique_ptr<Held> held_;
};
#endif

}  // namespace blit
