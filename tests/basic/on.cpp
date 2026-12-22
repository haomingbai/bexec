/**
 * @file tests/basic/on.cpp
 * @brief Basic starts_on scheduling tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/just.hpp>
#include <bexec/on.hpp>
#include <bexec/run_loop.hpp>
#include <memory>

#include "test_support.hpp"

namespace bexec_tests {

TEST(basic, starts_on_defers_source_start) {
  bexec::run_loop loop;
  auto state = std::make_shared<shared_state>();
  auto sender = bexec::starts_on(loop.get_scheduler(), bexec::just(42));
  auto operation = bexec::connect(std::move(sender), any_receiver{state});

  bexec::start(operation);
  EXPECT_EQ(state->signal, signal_kind::none);
  loop.finish();
  loop.run();
  EXPECT_EQ(state->signal, signal_kind::value);
  EXPECT_EQ(state->int_value, 42);
}

TEST(basic, starts_on_schedule_connect_throws) {
  auto state = std::make_shared<shared_state>();
  auto sender = bexec::starts_on(throwing_schedule_scheduler{}, bexec::just(1));
  auto op = bexec::connect(std::move(sender), any_receiver{state});
  bexec::start(op);
  EXPECT_EQ(state->signal, signal_kind::error);
  EXPECT_TRUE(static_cast<bool>(state->exception));
}

TEST(basic, on_failed_return_connection_reports_error) {
  struct receiver : any_receiver {
    throwing_schedule_scheduler get_scheduler() const noexcept { return {}; }
    auto get_env() const noexcept {
      return bexec::env_with_scheduler{get_scheduler(), bexec::empty_env{}};
    }
  };
  bexec::run_loop target;
  auto state = std::make_shared<shared_state>();
  auto op = bexec::connect(bexec::on(target.get_scheduler(), bexec::just()),
                           receiver{{state}});
  bexec::start(op);
  target.finish();
  target.run();
  EXPECT_TRUE(state->exception);
}

}  // namespace bexec_tests
