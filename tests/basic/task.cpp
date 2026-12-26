/**
 * @file tests/basic/task.cpp
 * @brief Tests coroutine task support.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Verifies task<T>, task<void>, lazy start behavior, result handling, and
 * exception propagation when enabled.
 */

#include <bexec/just.hpp>
#include <bexec/task.hpp>
#include <concepts>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include "test_support.hpp"

namespace bexec_tests {
namespace {

bexec::task<int> lazy_value() { co_return 42; }

bexec::task<void> lazy_void(bool& ran) {
  ran = true;
  co_return;
}

bexec::task<int> await_immediate_senders() {
  co_await bexec::just();
  int value = co_await bexec::just(42);
  auto lvalue_sender = bexec::just(1);
  co_return value + co_await lvalue_sender;
}

}  // namespace

TEST(basic, task_lazy_value_and_void_behavior) {
  auto value_task = lazy_value();

  EXPECT_FALSE(value_task.done());
  value_task.start();
  EXPECT_TRUE(value_task.done());
  EXPECT_EQ(value_task.result(), 42);

  bool ran = false;
  auto void_task = lazy_void(ran);
  EXPECT_FALSE(ran);
  EXPECT_FALSE(void_task.done());
  void_task.start();
  EXPECT_TRUE(void_task.done());
  void_task.result();
  EXPECT_TRUE(ran);
}

TEST(basic, task_sender_awaitable_shapes) {
  using promise_type = bexec::task<void>::promise_type;
  using value_sender = decltype(bexec::just(1));
  using void_sender = decltype(bexec::just());
  using multi_value_sender = decltype(bexec::just(1, 2));

  static_assert(
      std::same_as<decltype(bexec::as_awaitable(std::declval<value_sender>(),
                                                std::declval<promise_type&>())),
                   bexec::sender_awaitable<value_sender, promise_type>>);
  static_assert(
      std::same_as<decltype(bexec::as_awaitable(std::declval<void_sender>(),
                                                std::declval<promise_type&>())),
                   bexec::sender_awaitable<void_sender, promise_type>>);
  static_assert(std::same_as<decltype(bexec::as_awaitable(
                                 std::declval<multi_value_sender>(),
                                 std::declval<promise_type&>())),
                             multi_value_sender&&>);

  auto task = await_immediate_senders();
  task.start();
  EXPECT_TRUE(task.done());
  EXPECT_EQ(task.result(), 43);
}

TEST(basic, task_exception_propagates) {
  auto t = []() -> bexec::task<int> {
    throw std::runtime_error("task boom");
    co_return 1;
  }();
  t.start();
  bool caught = false;
  try {
    (void)t.result();
  } catch (const std::runtime_error& e) {
    caught = std::string(e.what()) == "task boom";
  }
  EXPECT_TRUE(caught);
}

TEST(basic, task_coawait_error_rethrows) {
  // sender_awaitable::await_resume rethrows an error completion.
  auto t = []() -> bexec::task<int> {
    co_await bexec::just_error(
        std::make_exception_ptr(std::runtime_error("aw boom")));
    co_return 0;
  }();
  t.start();
  bool caught = false;
  try {
    (void)t.result();
  } catch (const std::runtime_error& e) {
    caught = std::string(e.what()) == "aw boom";
  }
  EXPECT_TRUE(caught);
}

TEST(basic, task_connect_copies_an_lvalue_before_taking_the_frame) {
  struct receiver : any_receiver {
    receiver() = default;
    receiver(receiver&&) noexcept = default;
    receiver(const receiver&) { throw std::runtime_error("receiver copy"); }
  };
  receiver out;
  auto child = lazy_value();
  static_assert(!noexcept(bexec::connect(std::move(child), out)));
  EXPECT_THROW((void)bexec::connect(std::move(child), out), std::runtime_error);
  EXPECT_FALSE(child.done());
  any_receiver copyable;
  auto operation = bexec::connect(std::move(child), copyable);
  EXPECT_TRUE(child.done());
  bexec::start(operation);
  EXPECT_EQ(copyable.state->signal, signal_kind::value);
  EXPECT_EQ(copyable.state->int_value, 42);
}

TEST(basic, void_task_forwards_exceptions_to_manual_and_connected_callers) {
  auto failure = []() -> bexec::task<void> {
    throw std::runtime_error("void failure");
    co_return;
  };
  auto child = failure();
  child.start();
  ASSERT_TRUE(child.done());
  EXPECT_THROW(child.result(), std::runtime_error);

  struct receiver : any_receiver {
    void set_error(std::exception_ptr&& error) noexcept {
      state->exception = std::move(error);
    }
  };
  receiver out;
  auto operation = bexec::connect(failure(), out);
  bexec::start(operation);
  ASSERT_TRUE(out.state->exception);
  EXPECT_THROW(std::rethrow_exception(out.state->exception),
               std::runtime_error);
}

}  // namespace bexec_tests
