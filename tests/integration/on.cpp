/**
 * @file tests/integration/on.cpp
 * @brief Cross-scheduler on integration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/env.hpp>
#include <bexec/just.hpp>
#include <bexec/on.hpp>
#include <bexec/run_loop.hpp>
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

}  // namespace bexec_tests
