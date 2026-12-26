/**
 * @file include/bexec/detail/completion_adaptor.hpp
 * @brief Common signature mapping and call syntax for then and let.
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_COMPLETION_ADAPTOR_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_COMPLETION_ADAPTOR_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <exception>
#include <type_traits>
#include <utility>

namespace bexec::detail {

// A selected signature whose transform is ill-formed cannot be forwarded.
template <class Tag, class Signature>
struct forwarded_signature {};

template <class Tag, class Signature>
  requires(!completion_signature_matches_v<Tag, Signature>)
struct forwarded_signature<Tag, Signature> {
  using type = type_list<Signature>;
  static constexpr bool nothrow = true;
};

// Return invalid metadata for an incompatible environment. Omitting the
// query would let the nested default signatures win instead.
template <template <class...> class Transform, class Tag, class Fn,
          class Completions, class... Env>
struct adapted_signatures {
  using type = void;
};

template <template <class...> class Transform, class Tag, class Fn,
          class... Env, class... Signatures>
  requires(requires {
    typename Transform<Tag, Fn, Signatures, Env...>::type;
  } && ...)
struct adapted_signatures<Transform, Tag, Fn,
                          completion_signatures<Signatures...>, Env...> {
  template <class Signature>
  using result = Transform<Tag, Fn, Signature, Env...>;
  using signals = unique_type_list_t<concat_type_lists_t<
      typename result<Signatures>::type...,
      maybe_type_list_t<!(result<Signatures>::nothrow && ...),
                        set_error_t(std::exception_ptr)>>>;
  using type = completion_signatures_from_type_list_t<signals>;
};

template <class Factory, class Fn>
class adaptor_closure {
 public:
  template <class Arg>
    requires std::constructible_from<Fn, Arg>
  explicit adaptor_closure(Arg&& fn) noexcept(
      std::is_nothrow_constructible_v<Fn, Arg>)
      : fn_(std::forward<Arg>(fn)) {}

  template <class Sender>
    requires std::invocable<Factory, Sender, const Fn&>
  [[nodiscard]] auto operator()(Sender&& sender) const& {
    return Factory{}(std::forward<Sender>(sender), fn_);
  }

  template <class Sender>
    requires std::invocable<Factory, Sender, Fn>
  [[nodiscard]] auto operator()(Sender&& sender) && {
    return Factory{}(std::forward<Sender>(sender), std::move(fn_));
  }

 private:
  Fn fn_;
};

template <class Fn>
concept storable_callable = std::constructible_from<std::decay_t<Fn>, Fn> &&
                            std::move_constructible<std::decay_t<Fn>>;

template <template <class, class, class> class Adaptor, class Tag>
struct adaptor_factory {
  template <storable_callable Fn>
  [[nodiscard]] auto operator()(Fn&& fn) const {
    return adaptor_closure<adaptor_factory, std::decay_t<Fn>>{
        std::forward<Fn>(fn)};
  }

  template <sender Sender, storable_callable Fn>
    requires std::constructible_from<std::remove_cvref_t<Sender>, Sender> &&
             valid_completion_signatures<
                 typename Adaptor<Tag, std::remove_cvref_t<Sender>,
                                  std::decay_t<Fn>>::completion_signatures>
  [[nodiscard]] auto operator()(Sender&& sender, Fn&& fn) const {
    return Adaptor<Tag, std::remove_cvref_t<Sender>, std::decay_t<Fn>>{
        std::forward<Sender>(sender), std::forward<Fn>(fn)};
  }
};

}  // namespace bexec::detail

namespace bexec {

template <class Sender, class Factory, class Fn>
  requires std::invocable<const detail::adaptor_closure<Factory, Fn>&, Sender>
[[nodiscard]] auto operator|(
    Sender&& sender, const detail::adaptor_closure<Factory, Fn>& closure) {
  return closure(std::forward<Sender>(sender));
}

template <class Sender, class Factory, class Fn>
  requires std::invocable<detail::adaptor_closure<Factory, Fn>, Sender>
[[nodiscard]] auto operator|(Sender&& sender,
                             detail::adaptor_closure<Factory, Fn>&& closure) {
  return std::move(closure)(std::forward<Sender>(sender));
}

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_COMPLETION_ADAPTOR_HPP_
