/**
 * @file include/bexec/let.hpp
 * @brief Public let sender adaptors.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-15
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Defines pipeable and direct let_value, let_error, and let_stopped adaptors.
 * A selected upstream completion invokes a callable that returns a child
 * sender; non-selected completions are forwarded unchanged.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_LET_HPP_
#define BEXEC_INCLUDE_BEXEC_LET_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/detail/completion_adaptor.hpp>
#include <bexec/detail/let.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <type_traits>
#include <utility>

namespace bexec {

template <class Tag, class Sender, class Fn>
class let_sender;

template <class Tag, class Fn>
using let_closure =
    detail::adaptor_closure<detail::adaptor_factory<let_sender, Tag>, Fn>;

/**
 * @brief Sender adaptor that replaces one completion kind with a child sender.
 */
template <class Tag, class Sender, class Fn>
class let_sender {
 public:
  using completion_signatures =
      detail::let_completion_signatures_t<Tag, Fn, Sender>;

  template <class Self, class Env>
  [[nodiscard]] static consteval auto get_completion_signatures() {
    using upstream = detail::adaptor_upstream_t<Self, Sender>;
    return detail::let_completion_signatures_t<Tag, Fn, upstream, Env>{};
  }

  template <class SenderArg, class FnArg>
    requires std::constructible_from<Sender, SenderArg> &&
                 std::constructible_from<Fn, FnArg>
  let_sender(SenderArg&& sender, FnArg&& fn)
      : sender_(std::forward<SenderArg>(sender)),
        fn_(std::forward<FnArg>(fn)) {}

  template <class Receiver>
    requires detail::let_connections<Tag, Sender, Fn, Receiver>::valid
  auto connect(Receiver receiver) && noexcept(
      noexcept(detail::let_operation<Tag, Sender, Fn, Receiver>{
          std::move(sender_), std::move(fn_), std::move(receiver)})) {
    return detail::let_operation<Tag, Sender, Fn, Receiver>{
        std::move(sender_), std::move(fn_), std::move(receiver)};
  }

  template <class Receiver>
    requires std::copy_constructible<Sender> && std::copy_constructible<Fn> &&
             detail::let_connections<Tag, const Sender&, Fn, Receiver>::valid
  auto connect(Receiver receiver) const& noexcept(
      noexcept(detail::let_operation<Tag, const Sender&, Fn, Receiver>{
          sender_, fn_, std::move(receiver)})) {
    return detail::let_operation<Tag, const Sender&, Fn, Receiver>{
        sender_, fn_, std::move(receiver)};
  }

 private:
  Sender sender_;
  Fn fn_;
};

/**
 * @brief Function object that creates or applies let_value adaptors.
 */
struct let_value_t : detail::adaptor_factory<let_sender, set_value_t> {};

/**
 * @brief Function object that creates or applies let_error adaptors.
 */
struct let_error_t : detail::adaptor_factory<let_sender, set_error_t> {};

/**
 * @brief Function object that creates or applies let_stopped adaptors.
 */
struct let_stopped_t : detail::adaptor_factory<let_sender, set_stopped_t> {};

inline constexpr let_value_t let_value{};
inline constexpr let_error_t let_error{};
inline constexpr let_stopped_t let_stopped{};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_LET_HPP_
