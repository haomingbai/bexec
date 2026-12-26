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

#include <atomic>
#include <bexec/detail/child_setup.hpp>
#include <bexec/detail/completion_storage.hpp>
#include <bexec/detail/manual_lifetime.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/env.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <exception>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace bexec::detail {

template <class... Tuples>
using tuple_cat_type_t = decltype(std::tuple_cat(std::declval<Tuples>()...));

template <bool AllSingle, class... Senders>
struct when_all_value_signature_list_impl {
  using type = type_list<>;
};

template <class... Senders>
struct when_all_value_signature_list_impl<true, Senders...> {
  using type = type_list<set_value_signature_from_tuple_t<
      tuple_cat_type_t<sender_single_value_tuple_t<Senders>...>>>;
};

template <class... Senders>
struct when_all_value_signature_list
    : when_all_value_signature_list_impl<
          (sender_has_single_value_completion_v<Senders> && ...), Senders...> {
};

template <class... Senders>
using when_all_value_signature_list_t =
    typename when_all_value_signature_list<Senders...>::type;

template <bool AllSingle, class Env, class... Senders>
struct when_all_value_signature_list_for_env_impl {
  using type = type_list<>;
};

template <class Env, class... Senders>
struct when_all_value_signature_list_for_env_impl<true, Env, Senders...> {
  using type = type_list<set_value_signature_from_tuple_t<
      tuple_cat_type_t<sender_single_value_tuple_t<Senders, Env>...>>>;
};

template <class Env, class... Senders>
struct when_all_value_signature_list_for_env
    : when_all_value_signature_list_for_env_impl<
          (sender_has_single_value_completion_v<Senders, Env> && ...), Env,
          Senders...> {};

template <class Env, class... Senders>
using when_all_value_signature_list_for_env_t =
    typename when_all_value_signature_list_for_env<Env, Senders...>::type;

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

// The group stores one value tuple per child and moves the completed
// tuples into a single value. Its children see the group's stop token.
template <class Sender, class... Env>
concept when_all_child =
    valid_completion_signatures<
        sender_completion_signatures_t<Sender, Env...>> &&
    (sender_value_completion_count_v<Sender, Env...> <= 1U);

template <class Sender, class... Env>
inline constexpr bool when_all_storage_nothrow_v =
    all_values_nothrow_store_v<
        sender_completion_signatures_t<Sender, Env...>> &&
    all_errors_nothrow_store_v<
        sender_completion_signatures_t<Sender, Env...>> &&
    std::is_nothrow_move_constructible_v<when_all_value_slot_t<Sender, Env...>>;

// A query without an environment describes storage only. A child's
// connection can require queries supplied later by the real receiver.
template <class... Senders>
inline constexpr bool when_all_nothrow_v =
    (when_all_storage_nothrow_v<Senders> && ...);

// Keep the existing exception channel for built-in stoppable environments.
// Registration uses the original environment. Connection uses the child one.
template <class Env, class RawEnv, class... Senders>
inline constexpr bool when_all_nothrow_for_env_v = [] {
  using token = std::remove_cvref_t<decltype(bexec::get_stop_token(
      std::declval<const RawEnv&>()))>;
  if constexpr (is_builtin_stoppable_token_v<token> ||
                !when_all_registration_nothrow_v<token>) {
    return false;
  } else {
    return ((when_all_storage_nothrow_v<Senders, Env> &&
             !throwing_child_connect<Senders, metadata_receiver<Env>, Env>) &&
            ...);
  }
}();

template <class... Senders>
using when_all_error_list_t = unique_type_list_t<concat_type_lists_t<
    sender_stored_error_types_t<Senders>...,
    maybe_type_list_t<!when_all_nothrow_v<Senders...>, std::exception_ptr>>>;

template <class Env, class RawEnv, class... Senders>
using when_all_error_list_for_env_t = unique_type_list_t<concat_type_lists_t<
    sender_stored_error_types_t<Senders, Env>...,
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
          class Completions>
struct when_all_state {
  enum class terminal_kind { none, error, stopped };
  using on_stop_request = when_all_stop_request;

  using stop_token_type = std::remove_cvref_t<decltype(bexec::get_stop_token(
      bexec::get_env(std::declval<Receiver&>())))>;
  using on_stop_callback_type =
      typename stop_token_type::template callback_type<on_stop_request>;

  explicit when_all_state(Receiver recv, std::size_t count)
      : receiver(std::move(recv)), remaining(count) {}

  // A child that requests stop already owns a count until it calls arrive().
  // An external callback needs its own: request_stop() can finish every child
  // inline, and the receiver may destroy this state as soon as we deliver.
  static void forward_stop(void* owner) noexcept {
    auto& state = *static_cast<when_all_state*>(owner);
    if (!state.try_add_forwarder()) return;
    state.stop_source.request_stop();
    state.arrive();
  }

  bool try_add_forwarder() noexcept {
    // Never revive zero. If the last child won, its on_stop.reset() waits
    // for this callback to return before delivering the result.
    auto count = remaining.load(std::memory_order_acquire);
    while (count != 0) {
      if (remaining.compare_exchange_weak(count, count + 1,
                                          std::memory_order_acq_rel,
                                          std::memory_order_acquire)) {
        return true;
      }
    }
    return false;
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
        // No children have started. Report directly without joining the group.
        Receiver out(std::move(receiver));
        bexec::set_error(std::move(out), std::current_exception());
        return false;
      }
    }
  }

  template <std::size_t Index, class... Args>
  void child_value(Args&&... args) noexcept {
    // Each child is the sole writer of its own slot.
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
    arrive();
  }

  bool claim_terminal(terminal_kind kind) noexcept {
    terminal_kind expected = terminal_kind::none;
    return terminal.compare_exchange_strong(
        expected, kind, std::memory_order_acq_rel, std::memory_order_acquire);
  }

  template <class Error>
  void child_error(Error&& error_value) noexcept {
    if (claim_terminal(terminal_kind::error)) {
      // Only the first failing child writes the shared error slot.
      emplace_completion<std::decay_t<Error>>(error,
                                              std::forward<Error>(error_value));
      stop_source.request_stop();
    }
    arrive();
  }

  void child_stopped() noexcept {
    if (claim_terminal(terminal_kind::stopped)) stop_source.request_stop();
    arrive();
  }

  void arrive() noexcept {
    // Children publish their slots through this chain of atomic updates.
    // The transition to zero acquires all prior writes, including the first
    // error, and grants exclusive delivery.
    if (remaining.fetch_sub(1, std::memory_order_acq_rel) != 1) return;

    // Close the callback race before consuming the slots. The terminal call
    // may destroy the operation, so no path may access the state afterward.
    on_stop.reset();
    // Only instantiate channels declared for this receiver environment.
    // A nonempty error set can contain std::monostate as a real payload.
    const auto result = terminal.load(std::memory_order_acquire);
    if constexpr (Completions::template count_of<set_error_t>() != 0) {
      if (result == terminal_kind::error) {
        deliver_error(std::move(receiver), std::move(*error));
        return;
      }
    }
    if constexpr (Completions::template count_of<set_stopped_t>() != 0) {
      if (result == terminal_kind::stopped) {
        bexec::set_stopped(std::move(receiver));
        return;
      }
    }
    if constexpr (Completions::template count_of<set_value_t>() != 0) {
      deliver_success(std::move(receiver), std::move(values));
    }
  }

  // Bind the stored alternatives directly. A by-value argument could throw
  // before entering the handler on the last arriving thread.
  static void deliver_error(Receiver recv,
                            ErrorVariant&& error_value) noexcept {
    std::visit(
        [&recv](auto& error) noexcept {
          bexec::set_error(std::move(recv), std::move(error));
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

  Receiver receiver;
  // Outstanding children plus any external stop still being forwarded.
  std::atomic<std::size_t> remaining;
  inplace_stop_source stop_source;
  manual_lifetime<on_stop_callback_type> on_stop;
  // The first error or stopped signal wins. Success requires all values.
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

template <class Receiver, class... Senders>
struct when_all_connections {
  using env = receiver_env_t<Receiver>;
  using child_env = env_with_stop_token<env>;
  using errors = when_all_error_variant_for_env_t<child_env, env, Senders...>;
  using values = when_all_values_tuple_for_env_t<child_env, Senders...>;
  using completions =
      when_all_completion_signatures_for_env_t<child_env, env, Senders...>;
  using state = when_all_state<Receiver, errors, values, completions>;

  // Check exactly the indexed receivers used at start. Substitution fails
  // here if a child has metadata but no matching connect overload.
  template <operation_state Operation>
  using slot = manual_lifetime<Operation>;

  template <std::size_t... I>
  static auto operations(std::index_sequence<I...>)
      -> std::tuple<slot<std::invoke_result_t<
          connect_t, Senders, when_all_child_receiver<I, state>>>...>;
};

template <class Receiver, class... Senders>
using when_all_operations_t =
    decltype(when_all_connections<Receiver, Senders...>::operations(
        std::index_sequence_for<Senders...>{}));

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_WHEN_ALL_HPP_
