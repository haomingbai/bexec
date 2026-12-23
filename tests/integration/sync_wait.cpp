/**
 * @file tests/integration/sync_wait.cpp
 * @brief Receiver-scheduler sync_wait integration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/just.hpp>
#include <bexec/sync_wait.hpp>
#include <bexec/then.hpp>
#include <bexec/when_all.hpp>
#include <optional>
#include <tuple>
#include <variant>

#include "receiver_scheduler_sender.hpp"
#include "test_support.hpp"

namespace bexec_tests {

TEST(integration, sync_wait_drives_receiver_scheduler) {
  auto asynchronous =
      bexec::this_thread::sync_wait(receiver_scheduler_sender{});
  ASSERT_TRUE(asynchronous.has_value());
  EXPECT_EQ(std::get<0>(*asynchronous), 42);

  auto composed = bexec::this_thread::sync_wait(
      bexec::when_all(bexec::just(20), receiver_scheduler_sender{}) |
      bexec::then([](int lhs, int rhs) { return lhs + rhs - 20; }));
  ASSERT_TRUE(composed.has_value());
  EXPECT_EQ(std::get<0>(*composed), 42);
}

TEST(integration, sync_wait_preserves_environment_specific_values) {
  auto direct = bexec::this_thread::sync_wait(env_value_sender{});
  static_assert(
      std::same_as<decltype(direct), std::optional<std::tuple<double>>>);
  ASSERT_TRUE(direct);
  EXPECT_EQ(std::get<0>(*direct), 2.5);

  auto wrapped = bexec::this_thread::sync_wait_with_variant(env_value_sender{});
  static_assert(std::same_as<decltype(wrapped),
                             std::optional<std::variant<std::tuple<double>>>>);
  ASSERT_TRUE(wrapped);
  EXPECT_EQ(std::get<0>(std::get<0>(*wrapped)), 2.5);
}

TEST(integration, sync_wait_with_variant_keeps_group_recovery_alternatives) {
  auto work =
      bexec::when_all(bexec::just(1)) |
      bexec::upon_error([](std::exception_ptr) noexcept { return 2.5; });
  auto result = bexec::this_thread::sync_wait_with_variant(std::move(work));
  static_assert(std::variant_size_v<typename decltype(result)::value_type> ==
                2);
  ASSERT_TRUE(result);
  EXPECT_EQ(std::get<0>(std::get<std::tuple<int>>(*result)), 1);
}

namespace {
struct borrowed_error_sender {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(int),
                                   bexec::set_error_t(int)>;

  template <class Self, class Env>
  static consteval auto get_completion_signatures() {
    if constexpr (requires(const Env& env) { bexec::get_scheduler(env); }) {
      return bexec::completion_signatures<bexec::set_value_t(int),
                                          bexec::set_error_t(const int&)>{};
    } else {
      return completion_signatures{};
    }
  }

  template <class Receiver>
  struct operation {
    Receiver receiver;
    void start() noexcept {
      const int error = 41;
      bexec::set_error(std::move(receiver), error);
    }
  };

  template <class Receiver>
  auto connect(Receiver receiver) const noexcept {
    return operation<Receiver>{std::move(receiver)};
  }
};
}  // namespace

TEST(integration, sync_wait_owns_errors_borrowed_from_the_completed_sender) {
  for (bool variant : {false, true}) {
    try {
      if (variant) {
        (void)bexec::this_thread::sync_wait_with_variant(
            borrowed_error_sender{});
      } else {
        (void)bexec::this_thread::sync_wait(borrowed_error_sender{});
      }
      FAIL() << "expected the borrowed error";
    } catch (int error) {
      EXPECT_EQ(error, 41);
    }
  }
}

}  // namespace bexec_tests
