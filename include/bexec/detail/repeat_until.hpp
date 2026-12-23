/**
 * @file include/bexec/detail/repeat_until.hpp
 * @brief Internal repeat_until operation state machine.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Implements an epoch-counter protocol that coordinates the drain thread and
 * child-completion thread after every child start().
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_REPEAT_UNTIL_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_REPEAT_UNTIL_HPP_

#include <atomic>
#include <bexec/completion_signatures.hpp>
#include <bexec/detail/config.hpp>
#include <bexec/detail/manual_lifetime.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/query.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <cassert>
#include <cstdint>
#include <exception>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace bexec::detail {

// The public signatures and the operation's storage must describe the same
// child. In particular, registration errors can depend on the downstream token.
template <class Factory, class Predicate, class... Env>
struct repeat_until_traits {
  using sender_type = std::invoke_result_t<Factory&>;
  using child_completions = sender_completion_signatures_t<sender_type, Env...>;
  using value_signatures = set_value_signatures_from_tuple_list_t<
      sender_unique_value_tuple_list_t<sender_type, Env...>>;

  static constexpr bool errors_nothrow =
      all_errors_nothrow_store_v<child_completions>;
  static constexpr bool values_nothrow =
      all_values_nothrow_store_v<child_completions>;
  static constexpr bool predicate_nothrow =
      std::is_nothrow_invocable_v<Predicate&>;
  static constexpr bool factory_nothrow = std::is_nothrow_invocable_v<Factory&>;
  static constexpr bool need_exception_ptr = !(
      errors_nothrow && values_nothrow && predicate_nothrow && factory_nothrow);

  using errors = unique_type_list_t<concat_type_lists_t<
      sender_stored_error_types_t<sender_type, Env...>,
      maybe_type_list_t<need_exception_ptr, std::exception_ptr>>>;
  // The child can supply this channel even when the loop adds no errors.
  static constexpr bool can_report_exception =
      type_list_contains_v<std::exception_ptr, errors>;
  template <bool IncludeStopped>
  using signatures = completion_signatures_from_type_list_t<concat_type_lists_t<
      value_signatures, maybe_type_list_t<IncludeStopped, set_stopped_t()>,
      set_error_signatures_from_type_list_t<errors>>>;
  // The loop can stop between iterations without writing a child result.
  using completion_signatures = signatures<true>;
  using stored_signatures =
      signatures<sender_sends_stopped_v<sender_type, Env...>>;
};

template <class Factory, class Predicate, class Receiver>
class repeat_until_operation;

template <class Factory, class Predicate, class Receiver>
class repeat_until_child_receiver {
 public:
  using parent_type = repeat_until_operation<Factory, Predicate, Receiver>;
  // The env type depends only on Receiver, so naming it explicitly keeps
  // get_env's return type available while repeat_until_operation is still
  // incomplete (child_operation_type is computed inside its own definition).
  // A deduced auto return would force the body — and its
  // parent_->receiver() access — to be instantiated too early.
  using env_type = receiver_env_t<Receiver>;

  repeat_until_child_receiver(parent_type& parent, std::uint64_t epoch)
      : parent_(&parent), child_epoch_(epoch) {}

  [[nodiscard]] env_type get_env() const noexcept {
    return bexec::get_env(parent_->receiver());
  }

  template <class... Args>
  void set_value(Args&&... args) noexcept {
    parent_->child_value(child_epoch_, std::forward<Args>(args)...);
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    parent_->child_error(child_epoch_, std::forward<Error>(error));
  }

  void set_stopped() noexcept { parent_->child_stopped(child_epoch_); }

 private:
  parent_type* parent_;
  std::uint64_t child_epoch_;
};

template <class Factory, class Predicate, class Receiver>
class repeat_until_operation {
 public:
  using sender_type = std::invoke_result_t<Factory&>;
  using child_receiver_type =
      repeat_until_child_receiver<Factory, Predicate, Receiver>;
  using child_operation_type = decltype(bexec::connect(
      std::declval<sender_type>(), std::declval<child_receiver_type>()));
  using traits =
      repeat_until_traits<Factory, Predicate, receiver_env_t<Receiver>>;
  using stored_completion =
      completion_variant_t<typename traits::stored_signatures>;

  repeat_until_operation(
      Factory factory, Predicate predicate,
      Receiver
          receiver) noexcept(std::is_nothrow_move_constructible_v<Factory> &&
                             std::is_nothrow_move_constructible_v<Predicate> &&
                             std::is_nothrow_move_constructible_v<Receiver>)
      : factory_(std::move(factory)),
        predicate_(std::move(predicate)),
        receiver_(std::move(receiver)) {}

  repeat_until_operation(const repeat_until_operation&) = delete;
  repeat_until_operation& operator=(const repeat_until_operation&) = delete;
  repeat_until_operation(repeat_until_operation&&) = delete;
  repeat_until_operation& operator=(repeat_until_operation&&) = delete;

  Receiver& receiver() noexcept { return receiver_; }

  void start() noexcept { drain(); }

  template <class... Args>
  void child_value(std::uint64_t child_epoch, Args&&... args) noexcept {
    if constexpr (std::is_nothrow_constructible_v<decayed_tuple<Args...>,
                                                  Args...>) {
      store_value(std::forward<Args>(args)...);
    } else {
      try {
        store_value(std::forward<Args>(args)...);
      } catch (...) {
        store_exception(std::current_exception());
      }
    }
    finish_child(child_epoch);
  }

  template <class Error>
  void child_error(std::uint64_t child_epoch, Error&& error) noexcept {
    if constexpr (std::is_nothrow_constructible_v<std::decay_t<Error>, Error>) {
      store_error(std::forward<Error>(error));
    } else {
      try {
        store_error(std::forward<Error>(error));
      } catch (...) {
        store_exception(std::current_exception());
      }
    }
    finish_child(child_epoch);
  }

  void child_stopped(std::uint64_t child_epoch) noexcept {
    stored_.emplace(std::in_place_type<stopped_completion>);
    finish_child(child_epoch);
  }

 private:
  template <class... Args>
  void store_value(Args&&... args) {
    using tuple_type = decayed_tuple<Args...>;
    stored_.emplace(std::in_place_type<value_completion<tuple_type>>,
                    tuple_type{std::forward<Args>(args)...});
  }

  template <class Error>
  void store_error(Error&& error) {
    using error_type = std::decay_t<Error>;
    stored_.emplace(std::in_place_type<error_completion<error_type>>,
                    std::forward<Error>(error));
  }

  void store_exception(std::exception_ptr error) noexcept {
    stored_.emplace(std::in_place_type<error_completion<std::exception_ptr>>,
                    std::move(error));
  }

  // Each iteration has two arrivals: start() returning and the child
  // publishing stored_. The first advances the epoch and must leave without
  // touching the operation again. The second acquires the first's writes
  // and alone may consume the result or replace the child.
  bool second_arrival(std::uint64_t child_epoch) noexcept {
    const auto next = child_epoch + 1;
    return !epoch_.compare_exchange_strong(child_epoch, next,
                                           std::memory_order_acq_rel,
                                           std::memory_order_acquire);
  }

  void finish_child(std::uint64_t child_epoch) noexcept {
    if (second_arrival(child_epoch) && process_stored_completion()) {
      drain();
    }
  }

  bool process_stored_completion() noexcept {
    assert(stored_.has_value());
    bool should_continue = std::visit(
        [this](auto& completion) noexcept -> bool {
          return this->process_one(completion);
        },
        *stored_);
    if (should_continue) {
      stored_.reset();
    }
    return should_continue;
  }

  template <class Tuple>
  bool process_one(value_completion<Tuple>& completion) noexcept {
    if constexpr (std::is_nothrow_invocable_v<Predicate&>) {
      if (predicate_()) {
        complete_value(std::move(completion.values));
        return false;
      }
      return true;
    } else {
      try {
        if (predicate_()) {
          complete_value(std::move(completion.values));
          return false;
        }
        return true;
      } catch (...) {
        bexec::set_error(std::move(receiver_), std::current_exception());
        return false;
      }
    }
  }

  template <class Error>
  bool process_one(error_completion<Error>& completion) noexcept {
    bexec::set_error(std::move(receiver_), std::move(completion.error));
    return false;
  }

  bool process_one(stopped_completion&) noexcept {
    bexec::set_stopped(std::move(receiver_));
    return false;
  }

  template <class Tuple>
  void complete_value(Tuple&& tuple) noexcept {
    std::apply(
        [this](auto&&... args) noexcept {
          bexec::set_value(std::move(receiver_),
                           std::forward<decltype(args)>(args)...);
        },
        std::forward<Tuple>(tuple));
  }

  bool connect_child(std::uint64_t child_epoch) noexcept {
    auto make_operation = [this, child_epoch] {
      auto sender = factory_();
      return bexec::connect(std::move(sender),
                            child_receiver_type{*this, child_epoch});
    };
    if constexpr (traits::factory_nothrow &&
                  noexcept(
                      bexec::connect(std::declval<sender_type>(),
                                     std::declval<child_receiver_type>()))) {
      current_.emplace_from(make_operation);
    } else {
      try {
        current_.emplace_from(make_operation);
      } catch (...) {
        if constexpr (traits::can_report_exception) {
          bexec::set_error(std::move(receiver_), std::current_exception());
          return false;
        } else {
          std::terminate();
        }
      }
    }
    return true;
  }

  void drain() noexcept {
    for (;;) {
      current_.reset();
      auto token =
          bexec::query(bexec::get_env(receiver_), bexec::get_stop_token);
      if (token.stop_requested()) {
        bexec::set_stopped(std::move(receiver_));
        return;
      }

      const auto child_epoch = epoch_.load(std::memory_order_acquire);
      if (!connect_child(child_epoch)) return;
      bexec::start(*current_);

      // Inline completions leave the result for this loop, avoiding recursion.
      if (!second_arrival(child_epoch) || !process_stored_completion()) return;
    }
  }

  Factory factory_;
  Predicate predicate_;
  Receiver receiver_;
  manual_lifetime<child_operation_type> current_;
  std::optional<stored_completion> stored_;
  std::atomic<std::uint64_t> epoch_{0};
};

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_REPEAT_UNTIL_HPP_
