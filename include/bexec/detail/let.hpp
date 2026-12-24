/**
 * @file include/bexec/detail/let.hpp
 * @brief Internal operation state for let sender adaptors.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-15
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Implements the common state machine for let_value, let_error, and
 * let_stopped. The selected upstream completion invokes a callable that
 * returns a child sender; non-selected completions are forwarded unchanged.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_LET_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_LET_HPP_

#include <bexec/detail/manual_variant.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/env.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <exception>
#include <functional>
#include <type_traits>
#include <utility>

namespace bexec::detail {

// Metadata is queried before the receiver is known. Use the same pointer
// wrapper as the real connection, with the requested environment.
template <class Env = empty_env>
struct let_env_receiver {
  Env get_env() const noexcept;
  template <class... Args>
  void set_value(Args&&...) noexcept;
  template <class Error>
  void set_error(Error&&) noexcept;
  void set_stopped() noexcept;
};

template <class Fn, class ChildReceiver, class... Args>
concept nothrow_let_setup = requires {
  {
    bexec::connect(std::invoke(std::declval<Fn&>(), std::declval<Args>()...),
                   std::declval<ChildReceiver>())
  } noexcept;
};

template <class Tag, class Fn, class Signature, class... Env>
struct let_signature {
  using type = type_list<Signature>;
  static constexpr bool nothrow = true;
};

template <class Tag, class Fn, class... Env, class... Args>
struct let_signature<Tag, Fn, Tag(Args...), Env...> {
  using child = std::invoke_result_t<Fn&, Args...>;
  using type = completion_signatures_to_type_list_t<
      sender_completion_signatures_t<child, Env...>>;
  static constexpr bool nothrow =
      nothrow_let_setup<Fn, receiver_ref<let_env_receiver<Env...>>, Args...>;
};

template <class Tag, class Fn, class Completions, class... Env>
struct let_completion_signatures;

template <class Tag, class Fn, class... Env, class... Signatures>
struct let_completion_signatures<Tag, Fn, completion_signatures<Signatures...>,
                                 Env...> {
  template <class Signature>
  using result = let_signature<Tag, Fn, Signature, Env...>;
  using signals = unique_type_list_t<concat_type_lists_t<
      typename result<Signatures>::type...,
      maybe_type_list_t<!(result<Signatures>::nothrow && ...),
                        set_error_t(std::exception_ptr)>>>;
  using type = completion_signatures_from_type_list_t<signals>;
};

template <class Tag, class Fn, class Sender, class... Env>
using let_completion_signatures_t = typename let_completion_signatures<
    Tag, Fn, sender_completion_signatures_t<Sender, Env...>, Env...>::type;

template <class Tag, class Operation, class Receiver>
class let_receiver {
 public:
  explicit let_receiver(Operation& parent) noexcept : parent_(&parent) {}

  [[nodiscard]] receiver_env_t<Receiver> get_env() const noexcept {
    return bexec::get_env(parent_->receiver());
  }

  template <class... Args>
  void set_value(Args&&... args) noexcept {
    complete(bexec::set_value, std::forward<Args>(args)...);
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    complete(bexec::set_error, std::forward<Error>(error));
  }

  void set_stopped() noexcept { complete(bexec::set_stopped); }

 private:
  template <class Signal, class... Args>
  void complete(Signal signal, Args&&... args) noexcept {
    if constexpr (std::same_as<Tag, Signal>) {
      parent_->start_child(std::forward<Args>(args)...);
    } else {
      signal(std::move(parent_->receiver()), std::forward<Args>(args)...);
    }
  }

  Operation* parent_;
};

template <class Tag, class Sender, class Fn, class Receiver>
class let_operation {
  using upstream_receiver = let_receiver<Tag, let_operation, Receiver>;
  using upstream_operation = decltype(bexec::connect(
      std::declval<Sender>(), std::declval<upstream_receiver>()));
  using child_receiver = receiver_ref<Receiver>;
  template <class... Args>
  using child_operation = decltype(bexec::connect(
      std::declval<std::invoke_result_t<Fn&, Args...>>(),
      std::declval<child_receiver>()));
  using env = receiver_env_t<Receiver>;
  using upstream_signals = sender_completion_signatures_t<Sender, env>;
  using children = unique_type_list_t<
      gather_signatures_t<Tag, upstream_signals, child_operation, type_list>>;

 public:
  template <class FnArg>
  let_operation(Sender&& sender, FnArg&& fn, Receiver&& receiver) noexcept(
      std::is_nothrow_constructible_v<Fn, FnArg> &&
      std::is_nothrow_move_constructible_v<Receiver> &&
      noexcept(bexec::connect(std::declval<Sender>(),
                              std::declval<upstream_receiver>())))
      : fn_(std::forward<FnArg>(fn)),
        receiver_(std::move(receiver)),
        upstream_(bexec::connect(std::forward<Sender>(sender),
                                 upstream_receiver{*this})) {}

  let_operation(const let_operation&) = delete;
  let_operation& operator=(const let_operation&) = delete;
  let_operation(let_operation&&) = delete;
  let_operation& operator=(let_operation&&) = delete;

  Receiver& receiver() noexcept { return receiver_; }
  void start() noexcept { bexec::start(upstream_); }

  template <class... Args>
  void start_child(Args&&... args) noexcept {
    using child = child_operation<Args...>;
    auto connect = [&]() -> child {
      return bexec::connect(std::invoke(fn_, std::forward<Args>(args)...),
                            child_receiver{receiver_});
    };
    if constexpr (nothrow_let_setup<Fn, child_receiver, Args...>) {
      child_.template emplace_from<child>(connect);
    } else {
      // A third-party connect can depend on more than the environment.
      using signals =
          typename let_completion_signatures<Tag, Fn, upstream_signals,
                                             env>::signals;
      static_assert(
          type_list_contains_v<set_error_t(std::exception_ptr), signals>,
          "let requires a nonthrowing child connect when its "
          "signatures omit std::exception_ptr");
      try {
        child_.template emplace_from<child>(connect);
      } catch (...) {
        bexec::set_error(std::move(receiver_), std::current_exception());
        return;
      }
    }
    bexec::start(child_.template get<child>());
  }

 private:
  Fn fn_;
  Receiver receiver_;
  upstream_operation upstream_;
  manual_variant<children> child_;
};

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_LET_HPP_
