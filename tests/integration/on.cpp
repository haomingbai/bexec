/**
 * @file tests/integration/on.cpp
 * @brief Cross-scheduler on integration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/counting_scope.hpp>
#include <bexec/env.hpp>
#include <bexec/just.hpp>
#include <bexec/on.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/sync_wait.hpp>
#include <bexec/then.hpp>
#include <memory>
#include <thread>

#include "test_support.hpp"

namespace bexec_tests {
namespace {

struct scheduled_state_receiver {
  std::shared_ptr<shared_state> state;
  bexec::env_with_scheduler<bexec::run_loop::scheduler> env;

  void set_value(int value) noexcept {
    state->signal = signal_kind::value;
    state->int_value = value;
  }
  template <class Error>
  void set_error(Error&&) noexcept {
    state->signal = signal_kind::error;
  }
  void set_stopped() noexcept { state->signal = signal_kind::stopped; }
  auto get_env() const noexcept { return env; }
};

}  // namespace

TEST(integration, on_returns_completion_to_receiver_scheduler) {
  bexec::run_loop target;
  bexec::run_loop final;
  auto state = std::make_shared<shared_state>();
  scheduled_state_receiver receiver{
      state, {final.get_scheduler(), bexec::empty_env{}}};
  auto sender = bexec::on(
      target.get_scheduler(),
      bexec::just(20) | bexec::then([](int value) { return value * 2 + 2; }));
  auto operation = bexec::connect(std::move(sender), receiver);

  bexec::start(operation);
  target.finish();
  target.run();
  EXPECT_EQ(state->signal, signal_kind::none);
  final.finish();
  final.run();
  EXPECT_EQ(state->signal, signal_kind::value);
  EXPECT_EQ(state->int_value, 42);
}

namespace {
struct back_receiver : any_receiver {
  bexec::run_loop::scheduler back;
  auto get_env() const noexcept {
    return bexec::env_with_scheduler{back, bexec::empty_env{}};
  }
};
struct failed_schedule {
  auto schedule() const
      -> decltype(bexec::schedule(std::declval<bexec::run_loop::scheduler>())) {
    throw std::runtime_error("schedule");
  }
  friend bool operator==(failed_schedule, failed_schedule) = default;
};
}  // namespace
TEST(integration, on_returns_storage_failure) {
  bexec::run_loop target, back;
  auto state = std::make_shared<shared_state>();
  auto op =
      bexec::connect(bexec::on(target.get_scheduler(), throwing_value_sender{}),
                     back_receiver{{state}, back.get_scheduler()});
  bexec::start(op);
  target.finish();
  std::thread([&] { target.run(); }).join();
  EXPECT_EQ(state->signal, signal_kind::none);
  back.finish();
  back.run();
  ASSERT_TRUE(state->exception);
  EXPECT_THROW(std::rethrow_exception(state->exception), std::runtime_error);
}
TEST(integration, on_returns_schedule_failure) {
  bexec::run_loop back;
  auto state = std::make_shared<shared_state>();
  auto op = bexec::connect(bexec::on(failed_schedule{}, bexec::just()),
                           back_receiver{{state}, back.get_scheduler()});
  bexec::start(op);
  EXPECT_EQ(state->signal, signal_kind::none);
  back.finish();
  back.run();
  EXPECT_TRUE(state->exception);
}

namespace {
struct recovery_receiver : any_receiver {
  bexec::run_loop::scheduler back;
  auto get_env() const noexcept {
    return bexec::env_with_scheduler{back, failing_env{}};
  }
  void set_value(int) noexcept { ADD_FAILURE() << "unexpected original value"; }
  void set_value(double value) noexcept {
    EXPECT_EQ(value, 2.5);
    state->signal = signal_kind::value;
  }
};
}  // namespace

TEST(integration, scheduling_preserves_future_recovery_alternatives) {
  bexec::simple_counting_scope scope;
  auto recovered = [&] {
    return bexec::spawn_future(bexec::just(1), scope.get_token()) |
           bexec::upon_error([](std::exception_ptr) noexcept { return 2.5; });
  };

  bexec::run_loop target, back;
  auto state = std::make_shared<shared_state>();
  recovery_receiver out{{state}, back.get_scheduler()};
  using env = decltype(out.get_env());
  using started =
      decltype(bexec::starts_on(target.get_scheduler(), recovered()));
  static_assert(bexec::completion_signatures_of_t<started, env>::count_of<
                    bexec::set_value_t>() == 2);

  auto work = bexec::on(target.get_scheduler(), recovered());
  static_assert(bexec::completion_signatures_of_t<
                    decltype(work), env>::count_of<bexec::set_value_t>() == 2);
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  target.finish();
  target.run();
  EXPECT_EQ(state->signal, signal_kind::none);
  back.finish();
  back.run();
  EXPECT_EQ(state->signal, signal_kind::value);
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
}

TEST(integration, on_failed_return_schedule_reports_on_the_target_thread) {
  struct receiver : any_receiver {
    std::thread::id* delivered_on;
    auto get_env() const noexcept {
      return bexec::env_with_scheduler{failed_schedule{}, bexec::empty_env{}};
    }
    void set_error(std::exception_ptr error) noexcept {
      *delivered_on = std::this_thread::get_id();
      any_receiver::set_error(std::move(error));
    }
  };

  bexec::run_loop target;
  std::thread::id delivered_on;
  auto state = std::make_shared<shared_state>();
  auto work = bexec::on(target.get_scheduler(), bexec::just(42));
  auto op = bexec::connect(std::move(work), receiver{{state}, &delivered_on});
  bexec::start(op);
  target.finish();
  std::thread worker([&] { target.run(); });
  const auto target_id = worker.get_id();
  worker.join();

  EXPECT_EQ(delivered_on, target_id);
  ASSERT_TRUE(state->exception);
  EXPECT_THROW(std::rethrow_exception(state->exception), std::runtime_error);
}

}  // namespace bexec_tests
