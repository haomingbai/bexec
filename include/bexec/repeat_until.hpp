/**
 * @file include/bexec/repeat_until.hpp
 * @brief Public repeat_until sender algorithm.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Defines the sender facade and callable object that repeat freshly-created
 * child senders until a predicate succeeds, then forwards the last child value.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_REPEAT_UNTIL_HPP_
#define BEXEC_INCLUDE_BEXEC_REPEAT_UNTIL_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/detail/repeat_until.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <functional>
#include <type_traits>
#include <utility>

namespace bexec {

/**
 * @brief Sender that repeats a sender-producing callable until a predicate
 * succeeds.
 *
 * Child sender values are stored. When the predicate succeeds, the last child
 * value is forwarded to the downstream receiver.
 */
template <class Factory, class Predicate>
class repeat_until_sender {
  using defaults = detail::repeat_until_traits<Factory, Predicate>;

 public:
  using sender_type = typename defaults::sender_type;
  using value_signatures = typename defaults::value_signatures;
  using completion_signatures = typename defaults::completion_signatures;
  static constexpr bool errors_nothrow = defaults::errors_nothrow;
  static constexpr bool values_nothrow = defaults::values_nothrow;
  static constexpr bool predicate_nothrow = defaults::predicate_nothrow;
  static constexpr bool factory_nothrow = defaults::factory_nothrow;
  static constexpr bool need_exception_ptr = defaults::need_exception_ptr;

  template <class Self, class Env>
  [[nodiscard]] static consteval auto get_completion_signatures() {
    if constexpr (sender_in<sender_type, Env>) {
      return typename detail::repeat_until_traits<Factory, Predicate,
                                                  Env>::completion_signatures{};
    }
  }

  template <class F, class P>
    requires std::constructible_from<Factory, F> &&
                 std::constructible_from<Predicate, P>
  repeat_until_sender(F&& factory, P&& predicate) noexcept(
      std::is_nothrow_constructible_v<Factory, F> &&
      std::is_nothrow_constructible_v<Predicate, P>)
      : factory_(std::forward<F>(factory)),
        predicate_(std::forward<P>(predicate)) {}

 private:
  template <class Receiver>
  static constexpr bool can_connect = std::invocable<
      connect_t, sender_type,
      detail::repeat_until_child_receiver<Factory, Predicate, Receiver>>;

 public:
  template <class Receiver>
    requires can_connect<Receiver>
  auto connect(Receiver receiver) && noexcept(
      noexcept(detail::repeat_until_operation<Factory, Predicate, Receiver>{
          std::move(factory_), std::move(predicate_), std::move(receiver)})) {
    return detail::repeat_until_operation<Factory, Predicate, Receiver>{
        std::move(factory_), std::move(predicate_), std::move(receiver)};
  }

  template <class Receiver>
    requires can_connect<Receiver> && std::copy_constructible<Factory> &&
             std::copy_constructible<Predicate>
  auto connect(Receiver receiver) const& noexcept(
      noexcept(detail::repeat_until_operation<Factory, Predicate, Receiver>{
          factory_, predicate_, std::move(receiver)})) {
    return detail::repeat_until_operation<Factory, Predicate, Receiver>{
        factory_, predicate_, std::move(receiver)};
  }

 private:
  Factory factory_;
  Predicate predicate_;
};

template <class Factory, class Predicate>
repeat_until_sender(Factory, Predicate)
    -> repeat_until_sender<Factory, Predicate>;

/**
 * @brief Function object that creates repeat_until senders.
 */
struct repeat_until_t {
  template <class Factory, class Predicate>
    requires std::constructible_from<std::decay_t<Factory>, Factory> &&
             std::constructible_from<std::decay_t<Predicate>, Predicate> &&
             std::move_constructible<std::decay_t<Factory>> &&
             std::move_constructible<std::decay_t<Predicate>> &&
             requires(std::decay_t<Factory>& make,
                      std::decay_t<Predicate>& done) {
               { std::invoke(make) } -> sender;
               static_cast<bool>(std::invoke(done));
             }
  [[nodiscard]] auto operator()(Factory&& factory, Predicate&& predicate) const
      noexcept(
          std::is_nothrow_constructible_v<std::decay_t<Factory>, Factory> &&
          std::is_nothrow_constructible_v<std::decay_t<Predicate>, Predicate>) {
    return repeat_until_sender<std::decay_t<Factory>, std::decay_t<Predicate>>{
        std::forward<Factory>(factory), std::forward<Predicate>(predicate)};
  }
};

inline constexpr repeat_until_t repeat_until{};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_REPEAT_UNTIL_HPP_
