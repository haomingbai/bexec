/**
 * @file tests/integration/repeat_until.cpp
 * @brief Scheduled repeat_until integration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/counting_scope.hpp>
#include <bexec/just.hpp>
#include <bexec/repeat_until.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/sync_wait.hpp>
#include <bexec/then.hpp>
#include <memory>
#include <stdexcept>
#include <variant>

#include "test_support.hpp"

namespace bexec_tests {

TEST(integration, repeat_until_scheduled_retry_pipeline) {
  bexec::run_loop loop;
  int attempts = 0;
  auto sender = bexec::repeat_until(
      [&] {
        return bexec::schedule(loop.get_scheduler()) |
               bexec::then([&] { return ++attempts; });
      },
      [&] { return attempts == 4; });

  auto state = std::make_shared<shared_state>();
  auto operation = bexec::connect(std::move(sender), any_receiver{state});
  bexec::start(operation);
  loop.finish();
  loop.run();

  EXPECT_EQ(state->signal, signal_kind::value);
  EXPECT_EQ(state->int_value, 4);
  EXPECT_EQ(attempts, 4);
}

TEST(integration, repeat_until_forwards_future_registration_failure) {
  bexec::simple_counting_scope scope;
  auto future = bexec::spawn_future(bexec::just(1), scope.get_token());
  auto work = bexec::repeat_until([&]() noexcept { return std::move(future); },
                                  []() noexcept {
                                    ADD_FAILURE()
                                        << "predicate ran after error";
                                    return true;
                                  });
  static_assert(
      std::same_as<bexec::error_types_of_t<decltype(work), failing_env>,
                   std::variant<std::exception_ptr>>);

  auto state = std::make_shared<shared_state>();
  auto op = bexec::connect(std::move(work), failing_receiver{{state}});
  bexec::start(op);
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
  ASSERT_TRUE(state->exception);
  EXPECT_THROW(std::rethrow_exception(state->exception), std::bad_alloc);
}

namespace {
struct failed_scheduled_connect {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(int),
                                   bexec::set_error_t(throwing_value)>;

  template <class Self, class Env>
  static consteval auto get_completion_signatures() {
    if constexpr (requires(const Env& env) { bexec::get_scheduler(env); }) {
      return bexec::completion_signatures<
          bexec::set_value_t(int), bexec::set_error_t(std::exception_ptr)>{};
    } else {
      return completion_signatures{};
    }
  }

  template <class Receiver>
  auto connect(Receiver r) const {
    if constexpr (requires { bexec::get_scheduler(bexec::get_env(r)); }) {
      throw std::runtime_error("connect");
    }
    return bexec::connect(bexec::just(1), std::move(r));
  }
};
}  // namespace

TEST(integration, repeat_until_uses_the_existing_child_exception_channel) {
  auto work =
      bexec::repeat_until([]() noexcept { return failed_scheduled_connect{}; },
                          []() noexcept { return true; });
  EXPECT_THROW((void)bexec::this_thread::sync_wait(std::move(work)),
               std::runtime_error);
}

}  // namespace bexec_tests
