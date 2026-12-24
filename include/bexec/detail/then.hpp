/**
 * @file include/bexec/detail/then.hpp
 * @brief Internal receiver adapter for completion-transforming adaptors.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-19
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Wraps a downstream receiver, invokes the user callable on the selected
 * completion kind, forwards non-selected completions unchanged, and reports
 * exceptions thrown by the callable to the receiver as std::exception_ptr.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_THEN_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_THEN_HPP_

#include <bexec/detail/completion_adaptor.hpp>
#include <bexec/detail/config.hpp>
#include <bexec/query.hpp>
#include <bexec/receiver.hpp>
#include <concepts>
#include <exception>
#include <functional>
#include <type_traits>
#include <utility>

namespace bexec::detail {

template <class Result>
struct value_signature_result {
  using type = set_value_t(Result);
};

template <>
struct value_signature_result<void> {
  using type = set_value_t();
};

template <class Tag, class Fn, class Signature, class... Env>
struct then_signature : forwarded_signature<Tag, Signature> {};

template <class Tag, class Fn, class... Env, class... Args>
  requires std::invocable<Fn&, Args...>
struct then_signature<Tag, Fn, Tag(Args...), Env...> {
  using type = type_list<typename value_signature_result<
      std::invoke_result_t<Fn&, Args...>>::type>;
  static constexpr bool nothrow = std::is_nothrow_invocable_v<Fn&, Args...>;
};

template <class Tag, class Fn, class Sender, class... Env>
using then_signatures_t =
    typename adapted_signatures<then_signature, Tag, Fn,
                                sender_completion_signatures_t<Sender, Env...>,
                                Env...>::type;

template <class Tag, class Receiver, class Fn>
class completion_adaptor_receiver {
 public:
  template <class FnArg>
    requires std::constructible_from<Fn, FnArg>
  completion_adaptor_receiver(Receiver&& receiver, FnArg&& fn) noexcept(
      std::is_nothrow_move_constructible_v<Receiver> &&
      std::is_nothrow_constructible_v<Fn, FnArg>)
      : receiver_(std::move(receiver)), fn_(std::forward<FnArg>(fn)) {}

  [[nodiscard]] auto get_env() const
      noexcept(noexcept(bexec::get_env(receiver_))) {
    return bexec::get_env(receiver_);
  }

  template <class... Args>
  void set_value(Args&&... args) noexcept {
    if constexpr (std::same_as<Tag, set_value_t>) {
      complete_selected(std::forward<Args>(args)...);
    } else {
      bexec::set_value(std::move(receiver_), std::forward<Args>(args)...);
    }
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    if constexpr (std::same_as<Tag, set_error_t>) {
      complete_selected(std::forward<Error>(error));
    } else {
      bexec::set_error(std::move(receiver_), std::forward<Error>(error));
    }
  }

  void set_stopped() noexcept {
    if constexpr (std::same_as<Tag, set_stopped_t>) {
      complete_selected();
    } else {
      bexec::set_stopped(std::move(receiver_));
    }
  }

 private:
  template <class... Args>
  void invoke_and_set_value(Args&&... args) {
    if constexpr (std::is_void_v<std::invoke_result_t<Fn&, Args...>>) {
      std::invoke(fn_, std::forward<Args>(args)...);
      bexec::set_value(std::move(receiver_));
    } else {
      bexec::set_value(std::move(receiver_),
                       std::invoke(fn_, std::forward<Args>(args)...));
    }
  }

  template <class... Args>
  void complete_selected(Args&&... args) noexcept {
    if constexpr (std::is_nothrow_invocable_v<Fn&, Args...>) {
      invoke_and_set_value(std::forward<Args>(args)...);
    } else {
      try {
        invoke_and_set_value(std::forward<Args>(args)...);
      } catch (...) {
        bexec::set_error(std::move(receiver_), std::current_exception());
      }
    }
  }

  Receiver receiver_;
  Fn fn_;
};

template <class Receiver, class Fn>
using then_receiver = completion_adaptor_receiver<set_value_t, Receiver, Fn>;

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_THEN_HPP_
