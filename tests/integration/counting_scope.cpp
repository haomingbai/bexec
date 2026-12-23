/**
 * @file tests/integration/counting_scope.cpp
 * @brief spawn_future consumption and join integration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/counting_scope.hpp>
#include <bexec/just.hpp>
#include <bexec/sync_wait.hpp>
#include <bexec/then.hpp>
#include <optional>
#include <tuple>
#include <utility>

#include "stop_overlap.hpp"
#include "test_support.hpp"

namespace bexec_tests {

TEST(integration, counting_scope_spawn_future_consume_and_join) {
  bexec::counting_scope scope;
  auto future = bexec::spawn_future(bexec::just(42), scope.get_token());
  auto result = bexec::this_thread::sync_wait(std::move(future));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(std::get<0>(*result), 42);

  scope.close();
  auto joined = bexec::this_thread::sync_wait(scope.join());
  EXPECT_TRUE(joined.has_value());
}

TEST(integration, future_cancel_precedes_synchronous_recovery) {
  bexec::simple_counting_scope s;
  bexec::inplace_stop_source outer;
  stop_trace t;
  auto f = bexec::spawn_future(until_stop{&t} | bexec::upon_stopped([] {}),
                               s.get_token());
  auto op = bexec::connect(std::move(f), stop_probe{outer.get_token(), &t});
  bexec::start(op);
  outer.request_stop();
  EXPECT_EQ(t.result, signal_kind::stopped);
  EXPECT_EQ(t.count, 1);
  s.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(s.join()));
}

TEST(integration, future_completion_during_stop_cannot_release_the_child) {
  bexec::simple_counting_scope scope;
  stop_window window;
  auto child =
      paused_stop_child{window} | bexec::upon_stopped([]() noexcept {});
  auto future = bexec::spawn_future(std::move(child), scope.get_token());
  check_stop_overlap(std::move(future), window);
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
}

TEST(integration, future_abandon_keeps_child_alive_during_stop) {
  bexec::simple_counting_scope s;
  stop_trace t;
  {
    auto f = bexec::spawn_future(until_stop{&t}, s.get_token());
  }
  EXPECT_FALSE(t.destroyed_inside);
  s.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(s.join()));
}

TEST(integration, future_abandon_overlaps_child_completion) {
  bexec::simple_counting_scope scope;
  stop_window window;
  std::optional future{
      bexec::spawn_future(paused_stop_child{window}, scope.get_token())};

  complete_during_stop(window, [&] { future.reset(); });
  EXPECT_TRUE(window.child_destroyed.load());
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
}

TEST(integration, future_registration_failure) {
  bexec::simple_counting_scope s;
  auto f = bexec::spawn_future(bexec::just(), s.get_token());
  auto state = std::make_shared<shared_state>();
  static_assert(bexec::completion_signatures_of_t<
                    decltype(f), failing_env>::count_of<bexec::set_error_t>() ==
                1);
  auto op = bexec::connect(std::move(f), failing_receiver{{state}});
  bexec::start(op);
  s.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(s.join()));
  ASSERT_TRUE(state->exception);
  EXPECT_THROW(std::rethrow_exception(state->exception), std::bad_alloc);
}

TEST(integration, counting_scope_consumes_future_without_an_error_channel) {
  struct receiver {
    bool* completed;
    void set_value() noexcept { *completed = true; }
    void set_stopped() noexcept { ADD_FAILURE(); }
  };

  bexec::counting_scope scope;
  auto token = scope.get_token();
  // Both consumers add a second stop token to the future's environment.
  bexec::spawn(bexec::spawn_future(bexec::just(), token), token);
  bool completed = false;
  {
    auto future = bexec::spawn_future(bexec::just(), token);
    auto work = bexec::associate(std::move(future), token);
    static_assert(bexec::sender_to<decltype(work), receiver>);
    auto op = bexec::connect(std::move(work), receiver{&completed});
    bexec::start(op);
  }
  EXPECT_TRUE(completed);
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
}

}  // namespace bexec_tests
