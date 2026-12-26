/**
 * @file include/bexec/detail/spawn.hpp
 * @brief Heap-backed operations for spawn.
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_SPAWN_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_SPAWN_HPP_

#include <atomic>
#include <bexec/completion_signatures.hpp>
#include <bexec/detail/associate.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/env.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/query.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <memory>
#include <type_traits>
#include <utility>

namespace bexec::detail {

template <class Signature>
struct spawn_completion_signature_ok : std::false_type {};

template <>
struct spawn_completion_signature_ok<set_value_t()> : std::true_type {};

template <>
struct spawn_completion_signature_ok<set_stopped_t()> : std::true_type {};

template <class Completions>
struct spawn_completion_signatures_ok;

template <class... Signatures>
struct spawn_completion_signatures_ok<completion_signatures<Signatures...>>
    : std::bool_constant<(spawn_completion_signature_ok<Signatures>::value &&
                          ...)> {};

template <class Sender, class Env = empty_env>
inline constexpr bool spawnable_sender_v =
    sender<Sender> &&
    spawn_completion_signatures_ok<bexec::completion_signatures_of_t<
        Sender, std::remove_cvref_t<Env>>>::value;

template <class Operation, class Env>
class spawn_receiver {
 public:
  // The env type is just spawn_operation's Env template parameter; naming it
  // explicitly keeps get_env's return type available while spawn_operation
  // is still incomplete (child_operation_type is computed inside its own
  // definition). A deduced auto return would force the body — and its
  // operation_->env() access — to be instantiated too early.
  using env_type = Env;

  explicit spawn_receiver(Operation& operation) noexcept
      : operation_(&operation) {}

  [[nodiscard]] env_type get_env() const
      noexcept(std::is_nothrow_copy_constructible_v<Env>) {
    return operation_->env();
  }

  void set_value() noexcept { operation_->complete(); }
  void set_stopped() noexcept { operation_->complete(); }

 private:
  Operation* operation_;
};

/**
 * @brief Heap-owned state specified by execution::spawn.
 *
 * The wrapped child is connected before try_associate() is evaluated. If
 * association succeeds, start() starts the already-connected operation;
 * otherwise it destroys the state without starting the child. A one-bit
 * rendezvous lets the child-completion path and the start-return path decide
 * without a mutex which one releases the heap state.
 */
template <class Sender, class Token, class Env, class ByteAllocator>
class spawn_operation {
 public:
  using operation_type = spawn_operation;
  using receiver_type = spawn_receiver<operation_type, Env>;
  using child_operation_type = decltype(bexec::connect(
      std::declval<Sender>(), std::declval<receiver_type>()));
  using byte_allocator_type = ByteAllocator;
  using allocator_type = typename std::allocator_traits<
      byte_allocator_type>::template rebind_alloc<operation_type>;
  using allocator_traits = std::allocator_traits<allocator_type>;
  using association_type =
      std::remove_cvref_t<decltype(std::declval<Token&>().try_associate())>;

  spawn_operation(Sender sender, Token token, Env env, allocator_type allocator)
      : env_(std::move(env)),
        allocator_(std::move(allocator)),
        operation_(bexec::connect(std::move(sender), receiver_type{*this})),
        association_(token.try_associate()) {}

  spawn_operation(const spawn_operation&) = delete;
  spawn_operation& operator=(const spawn_operation&) = delete;
  spawn_operation(spawn_operation&&) = delete;
  spawn_operation& operator=(spawn_operation&&) = delete;

  void start() noexcept {
    if (!association_) {
      finish();
      return;
    }

    bexec::start(operation_);
    if (release_arrived_.test_and_set(std::memory_order_acq_rel)) {
      finish();
    }
  }

  [[nodiscard]] Env env() const
      noexcept(std::is_nothrow_copy_constructible_v<Env>) {
    return env_;
  }

  void complete() noexcept {
    if (release_arrived_.test_and_set(std::memory_order_acq_rel)) {
      finish();
    }
  }

 private:
  void finish() noexcept {
    association_type association = std::move(association_);
    allocator_type allocator = allocator_;
    spawn_operation* self = this;
    allocator_traits::destroy(allocator, self);
    allocator_traits::deallocate(allocator, self, 1);
  }

  Env env_;
  allocator_type allocator_;
  child_operation_type operation_;
  association_type association_;
  // A successful spawn has exactly two arrivals: child start returns and the
  // child sends its sole terminal completion. The second arrival owns finish().
  std::atomic_flag release_arrived_ = ATOMIC_FLAG_INIT;
};

template <class Sender, class Token, class Env>
void spawn(Sender&& sender, Token token, Env&& env) {
  using token_type = std::remove_cvref_t<Token>;
  using env_type = std::remove_cvref_t<Env>;
  env_type env_object{std::forward<Env>(env)};
  auto wrapped_sender = wrap_scope_sender(token, std::forward<Sender>(sender));
  using wrapped_sender_type = std::remove_cvref_t<decltype(wrapped_sender)>;
  using byte_allocator = decltype(bexec::get_allocator(env_object));
  using operation_type = spawn_operation<wrapped_sender_type, token_type,
                                         env_type, byte_allocator>;
  using allocator_type = typename operation_type::allocator_type;
  using allocator_traits = std::allocator_traits<allocator_type>;

  byte_allocator byte_alloc = bexec::get_allocator(env_object);
  allocator_type allocator{byte_alloc};
  operation_type* operation = allocator_traits::allocate(allocator, 1);

  if constexpr (noexcept(allocator_traits::construct(
                    allocator, operation, std::move(wrapped_sender),
                    std::move(token), std::move(env_object), allocator))) {
    allocator_traits::construct(allocator, operation, std::move(wrapped_sender),
                                std::move(token), std::move(env_object),
                                allocator);
  } else {
    try {
      allocator_traits::construct(allocator, operation,
                                  std::move(wrapped_sender), std::move(token),
                                  std::move(env_object), allocator);
    } catch (...) {
      allocator_traits::deallocate(allocator, operation, 1);
      throw;
    }
  }

  bexec::start(*operation);
}

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_SPAWN_HPP_
