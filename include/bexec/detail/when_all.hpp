/**
 * @file include/bexec/detail/when_all.hpp
 * @brief Internal shared-state helpers for when_all.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-19
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_WHEN_ALL_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_WHEN_ALL_HPP_

#include <bexec/detail/config.hpp>
#include <bexec/detail/manual_lifetime.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/env.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <exception>
#include <mutex>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace bexec::detail {

template <class Sender, bool HasValue, class... Env>
struct when_all_value_slot_impl {
  using type = std::monostate;
};

template <class Sender, class... Env>
struct when_all_value_slot_impl<Sender, true, Env...> {
  using type = std::optional<sender_single_value_tuple_t<Sender, Env...>>;
};

template <class Sender, class... Env>
using when_all_value_slot_t = typename when_all_value_slot_impl<
    Sender, sender_has_single_value_completion_v<Sender, Env...>, Env...>::type;

template <class... Senders>
using when_all_values_tuple_t = std::tuple<when_all_value_slot_t<Senders>...>;

template <class Env, class... Senders>
using when_all_values_tuple_for_env_t =
    std::tuple<when_all_value_slot_t<Senders, Env>...>;

// The callback type is independent of the operation's error storage.
struct when_all_stop_request {
  void* owner;
  void (*forward)(void*) noexcept;

  void operator()() const noexcept { forward(owner); }
};

template <class Token>
inline constexpr bool when_all_registration_nothrow_v =
    std::is_nothrow_constructible_v<
        typename Token::template callback_type<when_all_stop_request>, Token,
        when_all_stop_request>;

// Noexcept extraction for when_all: child value/error storage plus the final
// value deliver (tuple_cat move) must all be nothrow before exception_ptr is
// omitted from the error set. stop-token callback construction depends on the
// receiver environment and is intentionally not analysed here.
template <class... Senders>
struct when_all_nothrow_extraction {
  static constexpr bool values_nothrow =
      (all_values_nothrow_store_v<sender_completion_signatures_t<Senders>> &&
       ...);
  static constexpr bool errors_nothrow =
      (all_errors_nothrow_store_v<sender_completion_signatures_t<Senders>> &&
       ...);
  static constexpr bool move_nothrow =
      std::is_nothrow_move_constructible_v<when_all_values_tuple_t<Senders...>>;
  static constexpr bool value =
      values_nothrow && errors_nothrow && move_nothrow;
};

template <class... Senders>
inline constexpr bool when_all_nothrow_v =
    when_all_nothrow_extraction<Senders...>::value;

// Environment-aware extraction. `Env` is the child environment (carrying an
// inplace_stop_token injected by when_all); `RawEnv` is the original receiver
// environment whose stop token drives the real stop-callback construction.
template <class Env, class RawEnv, class... Senders>
struct when_all_nothrow_for_env_extraction {
  static constexpr bool values_nothrow =
      (all_values_nothrow_store_v<
           sender_completion_signatures_t<Senders, Env>> &&
       ...);
  static constexpr bool errors_nothrow =
      (all_errors_nothrow_store_v<
           sender_completion_signatures_t<Senders, Env>> &&
       ...);
  static constexpr bool move_nothrow = std::is_nothrow_move_constructible_v<
      when_all_values_tuple_for_env_t<Env, Senders...>>;
  using stop_token_type = remove_cvref_t<decltype(bexec::get_stop_token(
      std::declval<const RawEnv&>()))>;
  // Built-in stoppable environments have always provided an exception
  // channel for child connect(). Preserve it even when registration itself
  // takes the noexcept path. Custom tokens keep their own registration rules.
  static constexpr bool value =
      values_nothrow && errors_nothrow && move_nothrow &&
      !is_builtin_stoppable_token_v<stop_token_type> &&
      when_all_registration_nothrow_v<stop_token_type>;
};

template <class Env, class RawEnv, class... Senders>
inline constexpr bool when_all_nothrow_for_env_v =
    when_all_nothrow_for_env_extraction<Env, RawEnv, Senders...>::value;

template <class... Senders>
using when_all_error_list_t = unique_type_list_t<concat_type_lists_t<
    sender_error_types_t<Senders>...,
    maybe_type_list_t<!when_all_nothrow_v<Senders...>, std::exception_ptr>>>;

template <class Env, class RawEnv, class... Senders>
using when_all_error_list_for_env_t = unique_type_list_t<concat_type_lists_t<
    sender_error_types_t<Senders, Env>...,
    maybe_type_list_t<!when_all_nothrow_for_env_v<Env, RawEnv, Senders...>,
                      std::exception_ptr>>>;

template <class... Senders>
using when_all_error_variant_t =
    variant_from_type_list_t<when_all_error_list_t<Senders...>>;

template <class Env, class RawEnv, class... Senders>
using when_all_error_variant_for_env_t = variant_from_type_list_t<
    when_all_error_list_for_env_t<Env, RawEnv, Senders...>>;

template <class... Senders>
using when_all_error_signature_list_t =
    set_error_signatures_from_type_list_t<when_all_error_list_t<Senders...>>;

template <class Env, class RawEnv, class... Senders>
using when_all_error_signature_list_for_env_t =
    set_error_signatures_from_type_list_t<
        when_all_error_list_for_env_t<Env, RawEnv, Senders...>>;

template <class... Senders>
using when_all_stopped_signature_list_t =
    std::conditional_t<(sender_sends_stopped_v<Senders> || ...),
                       type_list<set_stopped_t()>, type_list<>>;

template <class Env, class... Senders>
using when_all_stopped_signature_list_for_env_t =
    std::conditional_t<(sender_sends_stopped_v<Senders, Env> || ...),
                       type_list<set_stopped_t()>, type_list<>>;

template <class... Senders>
struct when_all_completion_signatures {
  using signatures = unique_type_list_t<
      concat_type_lists_t<when_all_value_signature_list_t<Senders...>,
                          when_all_error_signature_list_t<Senders...>,
                          when_all_stopped_signature_list_t<Senders...>>>;
  using type = completion_signatures_from_type_list_t<signatures>;
};

template <class... Senders>
using when_all_completion_signatures_t =
    typename when_all_completion_signatures<Senders...>::type;

template <class Env, class RawEnv, class... Senders>
struct when_all_completion_signatures_for_env {
  using signatures = unique_type_list_t<concat_type_lists_t<
      when_all_value_signature_list_for_env_t<Env, Senders...>,
      when_all_error_signature_list_for_env_t<Env, RawEnv, Senders...>,
      when_all_stopped_signature_list_for_env_t<Env, Senders...>>>;
  using type = completion_signatures_from_type_list_t<signatures>;
};

template <class Env, class RawEnv, class... Senders>
using when_all_completion_signatures_for_env_t =
    typename when_all_completion_signatures_for_env<Env, RawEnv,
                                                    Senders...>::type;

template <class Receiver, class ErrorVariant, class ValuesTuple,
          bool SendsValue, class SenderTuple>
struct when_all_state {
  using on_stop_request = when_all_stop_request;

  using stop_token_type = remove_cvref_t<decltype(bexec::get_stop_token(
      bexec::get_env(std::declval<Receiver&>())))>;
  using on_stop_callback_type =
      typename stop_token_type::template callback_type<on_stop_request>;

  explicit when_all_state(Receiver recv, std::size_t count)
      : receiver(std::move(recv)), remaining(count) {}

  // Count an external stop forwarder only while the group is still open.
  // If the last child wins, its callback reset waits for this invocation.
  static void forward_stop(void* owner) noexcept {
    auto& s = *static_cast<when_all_state*>(owner);
    auto n = s.remaining.load(std::memory_order_acquire);
    while (n != 0) {
      if (s.remaining.compare_exchange_weak(n, n + 1, std::memory_order_acq_rel,
                                            std::memory_order_acquire)) {
        s.stop_source.request_stop();
        s.arrive();
        return;
      }
    }
  }

  bool register_stop_callback() noexcept {
    auto token = bexec::get_stop_token(bexec::get_env(receiver));
    if constexpr (std::is_same_v<stop_token_type, bexec::never_stop_token>) {
      return true;
    } else if constexpr (when_all_registration_nothrow_v<stop_token_type>) {
      on_stop.emplace(std::move(token), on_stop_request{this, &forward_stop});
      return true;
    } else {
      try {
        on_stop.emplace(std::move(token), on_stop_request{this, &forward_stop});
        return true;
      } catch (...) {
        start_error(std::current_exception());
        return false;
      }
    }
  }

  // Called only from start() before any child has been started, so there is
  // no concurrent completion and no synchronization is required.
  void start_error(std::exception_ptr error_value) noexcept {
    terminal.store(terminal_kind::error, std::memory_order_relaxed);
    remaining.store(0, std::memory_order_relaxed);

    std::optional<Receiver> receiver_to_complete(std::move(receiver));
    bexec::set_error(std::move(*receiver_to_complete), std::move(error_value));
  }

  template <std::size_t Index, class... Args>
  void child_value(Args&&... args) noexcept {
    auto& slot = std::get<Index>(values);
    using value_type = std::remove_reference_t<decltype(slot)>::value_type;
    if constexpr (std::is_nothrow_constructible_v<value_type, Args...>) {
      slot.emplace(std::forward<Args>(args)...);
    } else {
      try {
        slot.emplace(std::forward<Args>(args)...);
      } catch (...) {
        child_error(std::current_exception());
        return;
      }
    }
    // Each value slot has a single writer: the child that owns it. The
    // finishing thread synchronizes with every child through the acquire
    // half of this fetch_sub, so no lock is needed on either side.
    arrive();
  }

  template <class Error>
  void child_error(Error&& error_value) noexcept {
    terminal_kind expected = terminal_kind::none;
    if (terminal.compare_exchange_strong(expected, terminal_kind::error,
                                         std::memory_order_acq_rel,
                                         std::memory_order_acquire)) {
      // The CAS winner is the only writer of error; the finishing thread
      // reads it after the acquire on remaining.
      if constexpr (std::is_nothrow_constructible_v<std::decay_t<Error>,
                                                    Error>) {
        store_error(std::forward<Error>(error_value));
      } else {
        try {
          store_error(std::forward<Error>(error_value));
        } catch (...) {
          error.emplace(std::in_place_type<std::exception_ptr>,
                        std::current_exception());
        }
      }
      stop_source.request_stop();
    }
    arrive();
  }

  void child_stopped() noexcept {
    terminal_kind expected = terminal_kind::none;
    if (terminal.compare_exchange_strong(expected, terminal_kind::stopped,
                                         std::memory_order_acq_rel,
                                         std::memory_order_acquire)) {
      stop_source.request_stop();
    }
    arrive();
  }

  void arrive() noexcept {
    if (remaining.fetch_sub(1, std::memory_order_acq_rel) != 1) return;

    // Only the thread whose fetch_sub brought remaining to zero gets here;
    // receiver, error, values, and on_stop are consumed exclusively by it.
    on_stop.reset();
    terminal_kind final_terminal = terminal.load(std::memory_order_acquire);
    if (final_terminal == terminal_kind::error) {
      deliver_error(std::move(receiver), std::move(*error));
    } else if (final_terminal == terminal_kind::stopped) {
      bexec::set_stopped(std::move(receiver));
    } else {
      if constexpr (SendsValue) {
        deliver_success(std::move(receiver), std::move(values));
      } else {
        bexec::set_value(std::move(receiver));
      }
    }
  }

  template <class Error>
  void store_error(Error&& error_value) {
    using error_type = std::decay_t<Error>;
    if constexpr (variant_contains_v<error_type, ErrorVariant>) {
      error.emplace(std::in_place_type<error_type>,
                    std::forward<Error>(error_value));
    } else {
      static_assert(dependent_false<Error>,
                    "when_all child sent an error type not listed in "
                    "completion signatures");
    }
  }

  // Bind the stored alternatives directly. A by-value argument could throw
  // before entering the handler on the last arriving thread.
  static void deliver_error(Receiver recv,
                            ErrorVariant&& error_value) noexcept {
    std::visit(
        [&recv](auto& error) noexcept {
          using error_type = remove_cvref_t<decltype(error)>;
          if constexpr (!std::same_as<error_type, std::monostate>) {
            bexec::set_error(std::move(recv), std::move(error));
          }
        },
        error_value);
  }

  static void deliver_success(Receiver recv, ValuesTuple&& values) noexcept {
    auto deliver = [&] {
      auto joined = tuple_cat_values(
          std::move(values),
          std::make_index_sequence<std::tuple_size_v<ValuesTuple>>{});
      std::apply(
          [&recv](auto&&... args) noexcept {
            bexec::set_value(std::move(recv),
                             std::forward<decltype(args)>(args)...);
          },
          std::move(joined));
    };
    if constexpr (std::is_nothrow_move_constructible_v<ValuesTuple>) {
      deliver();
    } else {
      try {
        deliver();
      } catch (...) {
        bexec::set_error(std::move(recv), std::current_exception());
      }
    }
  }

  template <std::size_t... Indices>
  static auto tuple_cat_values(ValuesTuple&& values,
                               std::index_sequence<Indices...>) {
    return std::tuple_cat(std::move(*std::get<Indices>(values))...);
  }

  enum class terminal_kind { none, error, stopped };

  Receiver receiver;
  // Counts children and an active external stop. Zero triggers the
  // terminal completion and is the only consumer of receiver/values/error.
  std::atomic<std::size_t> remaining;
  inplace_stop_source stop_source;
  manual_lifetime<on_stop_callback_type> on_stop;
  // Arbitration between a first error/stopped completion and the success
  // path; the CAS winner owns the error slot write.
  std::atomic<terminal_kind> terminal{terminal_kind::none};
  std::optional<ErrorVariant> error;
  ValuesTuple values;
};

template <std::size_t Index, class State>
class when_all_child_receiver {
 public:
  explicit when_all_child_receiver(State& state) : state_(&state) {}

  [[nodiscard]] auto get_env() const noexcept {
    return env_with_stop_token{state_->stop_source.get_token(),
                               bexec::get_env(state_->receiver)};
  }

  template <class... Args>
  void set_value(Args&&... args) noexcept {
    state_->template child_value<Index>(std::forward<Args>(args)...);
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    state_->child_error(std::forward<Error>(error));
  }

  void set_stopped() noexcept { state_->child_stopped(); }

 private:
  State* state_;
};

template <class Receiver, class ErrorVariant, class ValuesTuple,
          bool SendsValue, class SenderTuple, std::size_t Index>
using when_all_child_operation_t = decltype(bexec::connect(
    std::declval<std::tuple_element_t<Index, SenderTuple>>(),
    std::declval<when_all_child_receiver<
        Index, when_all_state<Receiver, ErrorVariant, ValuesTuple, SendsValue,
                              SenderTuple>>>()));

template <class Receiver, class ErrorVariant, class ValuesTuple,
          bool SendsValue, class SenderTuple, class Indices>
struct when_all_operation_tuple;

template <class Receiver, class ErrorVariant, class ValuesTuple,
          bool SendsValue, class SenderTuple, std::size_t... Indices>
struct when_all_operation_tuple<Receiver, ErrorVariant, ValuesTuple, SendsValue,
                                SenderTuple, std::index_sequence<Indices...>> {
  using type = std::tuple<manual_lifetime<
      when_all_child_operation_t<Receiver, ErrorVariant, ValuesTuple,
                                 SendsValue, SenderTuple, Indices>>...>;
};

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_WHEN_ALL_HPP_
