#pragma once
// The few things blit uses from the newest C++ library and compiler (GCC
// 16's), with stand-ins for an older one, so that clang-based tools (clangd,
// clang-tidy, include-what-you-use) can read the code on a stock system
// whose libstdc++ or clang is older. blit itself is built with GCC 16, where
// these are the library's own.
//
// - function_ref: std::function_ref (C++26), or a small one of the same
//   shape (a callable borrowed, not copied: it must outlive the call).
// - BLIT_HAS_EMBED: whether the compiler has #embed (C++26, clang 19). The
//   files blit embeds are also written as lists of bytes into the build's
//   embed/ folder (CMakeLists.txt, cmake/embed.cmake), and each #embed is
//   paired with an #include of that list for a compiler without it.
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

#if defined(__has_embed)
#define BLIT_HAS_EMBED 1
#else
#define BLIT_HAS_EMBED 0
#endif

namespace blit {

#if defined(__cpp_lib_function_ref)
template <class Sig>
using function_ref = std::function_ref<Sig>;
#else
template <class Sig>
class function_ref;

template <class R, class... Args>
class function_ref<R(Args...)> {
public:
    template <class F>
        requires(!std::is_same_v<std::remove_cvref_t<F>, function_ref> && std::is_invocable_r_v<R, F&, Args...>)
    function_ref(F&& f) noexcept
        : obj_(const_cast<void*>(static_cast<const void*>(std::addressof(f)))),
          call_([](void* o, Args... a) -> R { return std::invoke(*static_cast<std::remove_reference_t<F>*>(o), std::forward<Args>(a)...); }) {}
    R operator()(Args... a) const { return call_(obj_, std::forward<Args>(a)...); }

private:
    void* obj_;
    R (*call_)(void*, Args...);
};
#endif

}  // namespace blit
