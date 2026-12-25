/**
 * @file include/bexec/then.hpp
 * @brief Public completion-transforming sender adaptors.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-19
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Defines the pipeable and direct then, upon_error, and upon_stopped adaptors.
 * A selected completion invokes a callable and sends its result as a value;
 * non-selected completions are forwarded unchanged.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_THEN_HPP_
#define BEXEC_INCLUDE_BEXEC_THEN_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/detail/completion_adaptor.hpp>
#include <bexec/detail/then.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <type_traits>
#include <utility>

namespace bexec {

template <class Tag, class Sender, class Fn>
class completion_adaptor_sender;

template <class Tag, class Fn>
using completion_adaptor_closure = detail::adaptor_closure<
    detail::adaptor_factory<completion_adaptor_sender, Tag>, Fn>;

/**
 * @brief Sender adaptor that transforms one completion kind through a callable.
 */
template <class Tag, class Sender, class Fn>
class completion_adaptor_sender {
  template <class Receiver>
  using wrapped_receiver =
      detail::completion_adaptor_receiver<Tag, Receiver, Fn>;

 public:
  using completion_signatures = detail::then_signatures_t<Tag, Fn, Sender>;

  template <class Self, class Env>
  [[nodiscard]] static consteval auto get_completion_signatures() {
    using upstream = detail::adaptor_upstream_t<Self, Sender>;
    return detail::then_signatures_t<Tag, Fn, upstream, Env>{};
  }

  template <class SenderArg, class FnArg>
    requires std::constructible_from<Sender, SenderArg> &&
                 std::constructible_from<Fn, FnArg>
  completion_adaptor_sender(SenderArg&& sender, FnArg&& fn)
      : sender_(std::forward<SenderArg>(sender)),
        fn_(std::forward<FnArg>(fn)) {}

  template <class Receiver>
    requires std::invocable<connect_t, Sender, wrapped_receiver<Receiver>>
  auto connect(Receiver receiver) && noexcept(noexcept(bexec::connect(
      std::move(sender_),
      wrapped_receiver<Receiver>{std::move(receiver), std::move(fn_)}))) {
    return bexec::connect(
        std::move(sender_),
        wrapped_receiver<Receiver>{std::move(receiver), std::move(fn_)});
  }

  template <class Receiver>
    requires std::copy_constructible<Sender> && std::copy_constructible<Fn> &&
             std::invocable<connect_t, const Sender&,
                            wrapped_receiver<Receiver>>
  auto connect(Receiver receiver) const& noexcept(noexcept(bexec::connect(
      sender_, wrapped_receiver<Receiver>{std::move(receiver), fn_}))) {
    return bexec::connect(sender_,
                          wrapped_receiver<Receiver>{std::move(receiver), fn_});
  }

 private:
  Sender sender_;
  Fn fn_;
};

template <class Sender, class Fn>
using then_sender = completion_adaptor_sender<set_value_t, Sender, Fn>;

/**
 * @brief Function object that creates or applies then adaptors.
 */
struct then_t
    : detail::adaptor_factory<completion_adaptor_sender, set_value_t> {};

/**
 * @brief Function object that creates or applies upon_error adaptors.
 */
struct upon_error_t
    : detail::adaptor_factory<completion_adaptor_sender, set_error_t> {};

/**
 * @brief Function object that creates or applies upon_stopped adaptors.
 */
struct upon_stopped_t
    : detail::adaptor_factory<completion_adaptor_sender, set_stopped_t> {};

inline constexpr then_t then{};
inline constexpr upon_error_t upon_error{};
inline constexpr upon_stopped_t upon_stopped{};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_THEN_HPP_
