/**
 * @file tests/basic/into_variant.cpp
 * @brief Basic into_variant completion tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/into_variant.hpp>
#include <bexec/just.hpp>
#include <bexec/sync_wait.hpp>
#include <string>
#include <tuple>
#include <variant>

#include "choice_sender.hpp"
#include "test_support.hpp"

namespace bexec_tests {

// Type-level extraction: nothrow value storage into the variant omits
// set_error(std::exception_ptr).
using nothrow_into_variant = decltype(bexec::into_variant(bexec::just(1)));
static_assert(
    bexec::completion_signatures_of_t<nothrow_into_variant>::template count_of<
        bexec::set_error_t>() == 0,
    "nothrow into_variant must not declare set_error(exception_ptr)");

TEST(basic, into_variant_value_error_and_stopped_paths) {
  auto integer = bexec::this_thread::sync_wait_with_variant(
      choice_sender{choice_sender::outcome::integer});
  ASSERT_TRUE(integer.has_value());
  EXPECT_TRUE(std::holds_alternative<std::tuple<int>>(*integer));
  EXPECT_EQ(std::get<0>(std::get<std::tuple<int>>(*integer)), 42);

  auto string = bexec::this_thread::sync_wait_with_variant(
      choice_sender{choice_sender::outcome::string});
  ASSERT_TRUE(string.has_value());
  EXPECT_TRUE(std::holds_alternative<std::tuple<std::string>>(*string));
  EXPECT_EQ(std::get<0>(std::get<std::tuple<std::string>>(*string)), "variant");

  bool caught = false;
  try {
    (void)bexec::this_thread::sync_wait_with_variant(
        choice_sender{choice_sender::outcome::error});
  } catch (int value) {
    caught = value == 7;
  }
  EXPECT_TRUE(caught);

  auto stopped = bexec::this_thread::sync_wait_with_variant(
      choice_sender{choice_sender::outcome::stopped});
  EXPECT_FALSE(stopped.has_value());
}

// Receiver for into_variant tests. It accepts any value type (the throwing
// value-construction path never delivers the value, but the call site inside
// into_variant_receiver::set_value must still be well-formed) and records
// std::exception_ptr errors.
struct into_variant_test_receiver {
  std::shared_ptr<shared_state> state = std::make_shared<shared_state>();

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

TEST(basic, into_variant_connects_the_stored_sender_in_place) {
  const direct_connect_sender source;
  auto work = bexec::into_variant(source);
  into_variant_test_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::value);
}

TEST(basic, into_variant_needs_only_the_borrowed_copy) {
  auto work = bexec::into_variant(borrowed_completion<bexec::set_value_t>{});
  EXPECT_EQ(bexec::completion_signatures_of_t<
                decltype(work)>::template count_of<bexec::set_error_t>(),
            0);
  into_variant_test_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::value);
}

TEST(basic, into_variant_throwing_value) {
  // into_variant_receiver::set_value else-branch (try/catch): constructing the
  // value variant from a throwing_value move throws; the exception is caught
  // and reported to the receiver as an std::exception_ptr error.
  auto state = std::make_shared<shared_state>();
  auto sender = bexec::into_variant(throwing_value_sender{});
  auto op =
      bexec::connect(std::move(sender), into_variant_test_receiver{state});
  bexec::start(op);
  EXPECT_EQ(state->signal, signal_kind::error);
  EXPECT_TRUE(static_cast<bool>(state->exception));
}

TEST(basic, into_variant_const_connect_uses_receiver_environment) {
  const auto work = bexec::into_variant(env_value_sender{});
  using expected = std::variant<std::tuple<double>>;
  static_assert(
      std::same_as<bexec::value_types_of_t<decltype(work), failing_env>,
                   std::variant<std::tuple<expected>>>);
  struct receiver : failing_receiver {
    void set_value(expected value) noexcept {
      EXPECT_EQ(std::get<0>(std::get<0>(value)), 2.5);
      state->signal = signal_kind::value;
    }
  };
  receiver out;
  auto op = bexec::connect(work, out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::value);
}

}  // namespace bexec_tests
