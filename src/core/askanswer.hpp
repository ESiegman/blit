#pragma once
// What a question blit asks does with its answer: told what was typed, it
// says why that will not do, or nothing once it has done what was asked.
// Refused, the question's line stays open with what was typed in it and the
// reason under it (App::find_give, src/app/appfind.cpp). A function that
// returns nothing refuses no answer.
#include <functional>
#include <string>
#include <type_traits>
#include <utility>

namespace blit {

template <class F>
inline constexpr bool kMayBeEmpty = false;
template <class R, class... A>
inline constexpr bool kMayBeEmpty<std::function<R(A...)>> = true;

// (Before: what a tab's host is told besides what was typed, the tab.)
template <class... Before>
class AskTakeOf {
public:
    AskTakeOf() = default;
    AskTakeOf(std::nullptr_t) {}  // NOLINT(google-explicit-constructor)
    template <class F>
        requires(!std::is_same_v<std::remove_cvref_t<F>, AskTakeOf> && std::is_invocable_v<std::remove_cvref_t<F>&, Before..., const std::string&>)
    AskTakeOf(F&& f) {  // NOLINT(google-explicit-constructor): a lambda is what one is made of
        using Fn = std::remove_cvref_t<F>;
        using Said = std::invoke_result_t<Fn&, Before..., const std::string&>;
        if constexpr (kMayBeEmpty<Fn>) {
            if (!f) return;  // (an empty std::function: no answer either)
        }
        if constexpr (std::is_void_v<Said>) {
            give_ = [fn = Fn(std::forward<F>(f))](Before... before, const std::string& typed) mutable {
                fn(std::forward<Before>(before)..., typed);
                return std::string();
            };
        } else {
            static_assert(std::is_same_v<Said, std::string>, "an answer says why it will not do, or returns nothing");
            give_ = std::forward<F>(f);
        }
    }
    // Why what was typed will not do ("": it did).
    [[nodiscard]] std::string operator()(Before... before, const std::string& typed) const { return give_(std::forward<Before>(before)..., typed); }
    explicit operator bool() const { return static_cast<bool>(give_); }

private:
    std::function<std::string(Before..., const std::string&)> give_;
};

using AskTake = AskTakeOf<>;

// Why an answer that needs a job to be checked will not do, said once it is
// known: the same question again, with what was typed and the reason under
// it. With another box open by then, or text typed elsewhere, a message.
using AskRefuse = std::function<void(const std::string& why)>;

}  // namespace blit
