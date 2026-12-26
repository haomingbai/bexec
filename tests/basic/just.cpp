/**
 * @file tests/basic/just.cpp
 * @brief Tests synchronous just-family senders.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Exercises just, just_error, just_stopped, move-only value delivery,
 * copyable lvalue connection, and terminal receiver signals.
 */

#include <bexec/just.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <memory>
#include <stdexcept>
#include <string>

#include "test_support.hpp"

namespace bexec_tests {

static_assert(
    std::is_nothrow_constructible_v<
        bexec::just_stopped_sender::operation<any_receiver>, any_receiver>);

namespace {
struct guarded_move {
  bool* fail;
  explicit guarded_move(bool& flag) noexcept : fail(&flag) {}
  guarded_move(const guarded_move&) noexcept = default;
  guarded_move(guarded_move&& other) : fail(other.fail) {
    if (*fail) throw std::runtime_error("unexpected move");
  }
};
}  // namespace

// Class template deduction copies a sender. Factories must still wrap it.
using value_sender = bexec::just_sender<int>;
using error_sender = bexec::just_error_sender<int>;
static_assert(std::same_as<decltype(bexec::just_sender(1)), value_sender>);
static_assert(
    std::same_as<decltype(bexec::just_error_sender(1)), error_sender>);
static_assert(std::same_as<decltype(bexec::just(bexec::just(1))),
                           bexec::just_sender<value_sender>>);
static_assert(std::same_as<decltype(bexec::just_error(bexec::just_error(1))),
                           bexec::just_error_sender<error_sender>>);

TEST(basic, just_factories_construct_directly_from_lvalues) {
  const borrowed_payload source;
  EXPECT_NO_THROW((void)bexec::just(source));
  EXPECT_NO_THROW((void)bexec::just_error(source));
}

TEST(basic, just_const_connect_only_copies) {
  bool fail = false;
  const auto sender = bexec::just(guarded_move{fail});
  fail = true;
  any_receiver out;
  auto op = bexec::connect(sender, out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::value);
}

TEST(basic, just_error_const_connect_only_copies) {
  bool fail = false;
  const auto sender = bexec::just_error(guarded_move{fail});
  fail = true;
  any_receiver out;
  auto op = bexec::connect(sender, out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::error);
}

TEST(basic, just_completion_paths) {
  {
    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(bexec::just(std::make_unique<int>(42)),
                                    any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 42);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(bexec::just_error(std::string{"failed"}),
                                    any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::error);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(bexec::just_stopped(), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::stopped);
  }
}

}  // namespace bexec_tests
