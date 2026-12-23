/**
 * @file tests/integration/when_all.cpp
 * @brief Scheduled when_all pipeline integration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/counting_scope.hpp>
#include <bexec/just.hpp>
#include <bexec/on.hpp>
#include <bexec/repeat_until.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/sync_wait.hpp>
#include <bexec/then.hpp>
#include <bexec/when_all.hpp>
#include <memory>
#include <thread>
#include <tuple>

#include "stop_overlap.hpp"
#include "test_support.hpp"

namespace bexec_tests {

TEST(integration, when_all_scheduled_pipeline) {
  bexec::run_loop loop;
  auto first = bexec::starts_on(
      loop.get_scheduler(),
      bexec::just(20) | bexec::then([](int value) { return value + 1; }));
  auto second = bexec::starts_on(
      loop.get_scheduler(),
      bexec::just(7) | bexec::then([](int value) { return value * 3; }));
  auto sender = bexec::when_all(std::move(first), std::move(second)) |
                bexec::then([](int lhs, int rhs) { return lhs + rhs; });

  auto state = std::make_shared<shared_state>();
  auto operation = bexec::connect(std::move(sender), any_receiver{state});
  bexec::start(operation);
  loop.finish();
  loop.run();

  EXPECT_EQ(state->signal, signal_kind::value);
  EXPECT_EQ(state->int_value, 42);
}

namespace {
struct thread_bound {
  std::thread::id origin = std::this_thread::get_id();
  thread_bound() = default;
  thread_bound(thread_bound&& other) : origin(other.origin) {
    if (origin != std::this_thread::get_id())
      throw std::runtime_error("cross-thread move");
  }
};

struct emit_error {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_error_t(thread_bound)>;
  template <class R>
  struct operation {
    R receiver;
    void start() noexcept {
      bexec::set_error(std::move(receiver), thread_bound{});
    }
  };
  template <class R>
  auto connect(R r) && noexcept {
    return operation<R>{std::move(r)};
  }
};

template <class Sender>
auto finish_on_main(Sender sender, bexec::run_loop& worker) {
  bexec::run_loop last;
  auto state = std::make_shared<shared_state>();
  auto op = bexec::connect(
      bexec::when_all(std::move(sender), bexec::schedule(last.get_scheduler())),
      any_receiver{state});
  bexec::start(op);
  worker.finish();
  last.finish();
  std::thread([&] { worker.run(); }).join();
  EXPECT_EQ(state->signal, signal_kind::none);
  last.run();
  return state;
}
}  // namespace

TEST(integration, when_all_cross_thread_value) {
  bexec::run_loop worker;
  auto s = bexec::schedule(worker.get_scheduler()) |
           bexec::then([] { return thread_bound{}; });
  auto state = finish_on_main(std::move(s), worker);
  ASSERT_EQ(state->signal, signal_kind::error);
  ASSERT_TRUE(state->exception);
  EXPECT_THROW(std::rethrow_exception(state->exception), std::runtime_error);
}

TEST(integration, when_all_cross_thread_error) {
  bexec::run_loop worker;
  auto state = finish_on_main(
      bexec::starts_on(worker.get_scheduler(), emit_error{}), worker);
  EXPECT_EQ(state->signal, signal_kind::error);
  EXPECT_FALSE(state->exception);
}

TEST(integration, when_all_waits_for_internal_stop) {
  bexec::inplace_stop_source outer;
  stop_trace trace;
  auto op = bexec::connect(bexec::when_all(until_stop{&trace}),
                           stop_probe{outer.get_token(), &trace});
  bexec::start(op);
  outer.request_stop();
  EXPECT_EQ(trace.count, 1);
  EXPECT_EQ(trace.result, signal_kind::stopped);
  EXPECT_FALSE(trace.nested);
}

TEST(integration, when_all_last_child_finishes_during_stop_forwarding) {
  stop_window window;
  check_stop_overlap(bexec::when_all(paused_stop_child{window}), window);
}

TEST(integration, when_all_receiver_can_destroy_operation_on_inline_stop) {
  stop_trace trace;
  stop_window window;
  check_destroy_on_stop(bexec::when_all(until_stop{&trace}), window,
                        [](auto& outer) { outer.request_stop(); });
  EXPECT_FALSE(trace.destroyed_inside);
}

TEST(integration, when_all_connects_nested_work_with_builtin_stop_tokens) {
  bexec::counting_scope scope;
  auto token = scope.get_token();
  auto work = bexec::when_all(
      bexec::when_all(bexec::just(1)),
      bexec::repeat_until([]() noexcept { return bexec::just(2); },
                          []() noexcept { return true; }),
      bexec::spawn_future(bexec::just(3), token));
  auto result = bexec::this_thread::sync_wait(std::move(work));
  ASSERT_TRUE(result);
  EXPECT_EQ(*result, std::make_tuple(1, 2, 3));

  // associate adds the scope's stop token to sync_wait's own token.
  auto nested = bexec::when_all(bexec::when_all(bexec::just(42)));
  auto scoped =
      bexec::this_thread::sync_wait(bexec::associate(std::move(nested), token));
  ASSERT_TRUE(scoped);
  EXPECT_EQ(*scoped, std::make_tuple(42));
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
}

}  // namespace bexec_tests
