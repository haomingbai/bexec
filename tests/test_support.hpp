/**
 * @file tests/test_support.hpp
 * @brief Shared GoogleTest helpers and receivers.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Provides common receiver state, reusable receiver types, and stress controls
 * for the GoogleTest-based test suite.
 */

#pragma once

#ifndef BEXEC_TESTS_TEST_SUPPORT_HPP_
#define BEXEC_TESTS_TEST_SUPPORT_HPP_

#include <gtest/gtest.h>

#include <bexec/completion_signatures.hpp>
#include <bexec/just.hpp>
#include <bexec/receiver.hpp>
#include <concepts>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace bexec_tests {

int stress_iterations(int base_iterations);

enum class signal_kind { none, value, error, stopped };

struct stop_trace {
  int count = 0;
  bool in_child = false;
  bool destroyed_inside = false;
  bool nested = false;
  signal_kind result = signal_kind::none;
};
struct stop_probe {
  bexec::inplace_stop_token token;
  stop_trace* t;
  auto get_env() const noexcept { return bexec::env_with_stop_token{token}; }
  void mark(signal_kind signal) noexcept {
    ++t->count;
    t->nested = t->in_child;
    t->result = signal;
  }
  void set_value() noexcept { mark(signal_kind::value); }
  template <class E>
  void set_error(E&&) noexcept {
    mark(signal_kind::error);
  }
  void set_stopped() noexcept { mark(signal_kind::stopped); }
};

// Only the external trace may be accessed after terminal delivery.
struct until_stop {
  stop_trace* t;
  using completion_signatures =
      bexec::completion_signatures<bexec::set_stopped_t()>;
  template <class R>
  struct operation {
    stop_trace* t;
    R r;
    ~operation() { t->destroyed_inside = t->in_child; }
    struct notify {
      operation* self;
      void operator()() const noexcept {
        auto* external = self->t;
        external->in_child = true;
        bexec::set_stopped(std::move(self->r));
        external->in_child = false;
      }
    };
    using token =
        decltype(bexec::get_stop_token(bexec::get_env(std::declval<R&>())));
    std::optional<typename token::template callback_type<notify>> reg;
    void start() noexcept {
      reg.emplace(bexec::get_stop_token(bexec::get_env(r)), notify{this});
    }
  };
  template <class R>
  auto connect(R r) && noexcept {
    return operation<R>{t, std::move(r), {}};
  }
};

struct shared_state {
  signal_kind signal{signal_kind::none};
  int int_value{0};
  std::string string_value;
  std::exception_ptr exception;
};

struct any_receiver {
  std::shared_ptr<shared_state> state = std::make_shared<shared_state>();

  void set_value() noexcept { state->signal = signal_kind::value; }

  void set_value(int value) noexcept {
    state->signal = signal_kind::value;
    state->int_value = value;
  }

  void set_value(std::unique_ptr<int> value) noexcept {
    state->signal = signal_kind::value;
    state->int_value = *value;
  }

  template <class... Args>
  void set_value(Args&&...) noexcept {
    state->signal = signal_kind::value;
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    state->signal = signal_kind::error;
    if constexpr (std::same_as<std::decay_t<Error>, std::exception_ptr>) {
      state->exception = std::forward<Error>(error);
    }
  }

  void set_stopped() noexcept { state->signal = signal_kind::stopped; }
};

// A future can report a registration error even if its child has succeeded.
struct failing_token {
  bool stop_requested() const noexcept { return false; }
  template <class F>
  struct callback_type {
    callback_type(const failing_token&, F) { throw std::bad_alloc{}; }
  };
};
struct failing_env {
  failing_token query(bexec::get_stop_token_t) const noexcept { return {}; }
};
struct failing_receiver : any_receiver {
  failing_env get_env() const noexcept { return {}; }
};

// This sender changes its value type with a nonempty environment.
// A stale int alternative can silently truncate the double during storage.
struct env_value_sender {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(int)>;

  template <class Env>
  using value_type =
      std::conditional_t<std::same_as<Env, bexec::empty_env>, int, double>;

  template <class Self, class Env>
  static consteval auto get_completion_signatures() {
    return bexec::completion_signatures<bexec::set_value_t(value_type<Env>)>{};
  }

  template <class Receiver>
  auto connect(Receiver receiver) const noexcept {
    using value = value_type<decltype(bexec::get_env(receiver))>;
    return bexec::just(static_cast<value>(2.5)).connect(std::move(receiver));
  }
};

template <class Env>
struct env_receiver {
  std::shared_ptr<shared_state> state = std::make_shared<shared_state>();
  Env env;

  void set_value() noexcept { state->signal = signal_kind::value; }

  template <class Error>
  void set_error(Error&&) noexcept {
    state->signal = signal_kind::error;
  }

  void set_stopped() noexcept { state->signal = signal_kind::stopped; }

  Env get_env() const noexcept { return env; }
};

template <class Variant>
struct variant_receiver {
  std::shared_ptr<shared_state> state = std::make_shared<shared_state>();
  std::shared_ptr<std::optional<Variant>> error =
      std::make_shared<std::optional<Variant>>();

  void set_value() noexcept { state->signal = signal_kind::value; }

  void set_error(Variant value) noexcept {
    state->signal = signal_kind::error;
    *error = std::move(value);
  }

  void set_stopped() noexcept { state->signal = signal_kind::stopped; }
};

// Borrowing is cheap and nonthrowing. Moving an intermediate copy is not.
struct borrowed_payload {
  borrowed_payload() = default;
  borrowed_payload(const borrowed_payload&) noexcept = default;
  borrowed_payload(borrowed_payload&&) { throw std::runtime_error("moved"); }
};

// Copying into the adaptor is safe. Its rvalue connect has no reason
// to move the sender before calling our own connect.
struct direct_connect_sender : borrowed_payload {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(int)>;
  template <class Receiver>
  struct operation {
    Receiver receiver;
    void start() noexcept { bexec::set_value(std::move(receiver), 42); }
  };
  template <class Receiver>
  auto connect(Receiver receiver) && noexcept {
    return operation<Receiver>{std::move(receiver)};
  }
};

template <class Tag>
struct borrowed_completion {
  using completion_signatures =
      bexec::completion_signatures<Tag(const borrowed_payload&)>;

  template <class Receiver>
  struct operation {
    Receiver receiver;
    void start() noexcept {
      const borrowed_payload payload;
      Tag{}(std::move(receiver), payload);
    }
  };

  template <class Receiver>
  auto connect(Receiver receiver) const noexcept {
    return operation<Receiver>{std::move(receiver)};
  }
};

/**
 * @brief Value whose move/copy construction throws.
 *
 * Default construction is fine; every move or copy throws a runtime_error.
 * Used to exercise the "value construction may throw" branch of set_x
 * implementations (the else branch of
 * `if constexpr (std::is_nothrow_constructible_v<...>)`).
 */
struct throwing_value {
  throwing_value() = default;
  throwing_value(const throwing_value&) {
    throw std::runtime_error("throwing_value copy");
  }
  throwing_value(throwing_value&&) {
    throw std::runtime_error("throwing_value move");
  }
};

/**
 * @brief Sender that completes with a throwing_value in start().
 *
 * The value is default-constructed at start time, so constructing the sender
 * itself never throws; only the receiver-side storage move throws.
 */
struct throwing_value_sender {
  struct op_base {};

  template <class Receiver>
  struct op {
    Receiver receiver;

    void start() noexcept {
      bexec::set_value(std::move(receiver), throwing_value{});
    }
  };

  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(throwing_value)>;

  template <class Receiver>
  op<Receiver> connect(Receiver&& receiver) {
    return op<Receiver>{std::forward<Receiver>(receiver)};
  }
};

/**
 * @brief Sender whose connect() always throws.
 *
 * Exercises the "connect may throw" branch of adaptors that wrap child
 * connect/start (e.g. when_all/let/on operation states). Declares the
 * std::exception_ptr error it produces through that branch.
 */
struct throwing_connect_sender {
  struct op {
    void start() noexcept {}
  };

  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(),
                                   bexec::set_error_t(std::exception_ptr)>;

  template <class Receiver>
  op connect(Receiver&&) {
    throw std::runtime_error("throwing_connect_sender connect");
  }
};

/**
 * @brief Scheduler whose schedule() sender throws on connect.
 *
 * Exercises the schedule-connect throw branch of starts_on/on.
 */
struct throwing_schedule_scheduler {
  struct op {
    void start() noexcept {}
  };

  struct sender {
    using completion_signatures =
        bexec::completion_signatures<bexec::set_value_t()>;

    template <class Receiver>
    op connect(Receiver&&) {
      throw std::runtime_error("throwing_schedule connect");
    }
  };

  [[nodiscard]] sender schedule() const { return {}; }

  friend bool operator==(throwing_schedule_scheduler,
                         throwing_schedule_scheduler) noexcept = default;
};

}  // namespace bexec_tests
#endif  // BEXEC_TESTS_TEST_SUPPORT_HPP_
