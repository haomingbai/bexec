/**
 * @file tests/integration/sync_wait.cpp
 * @brief Receiver-scheduler sync_wait integration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/into_variant.hpp>
#include <bexec/just.hpp>
#include <bexec/let.hpp>
#include <bexec/on.hpp>
#include <bexec/repeat_until.hpp>
#include <bexec/sync_wait.hpp>
#include <bexec/then.hpp>
#include <bexec/when_all.hpp>
#include <exception>
#include <optional>
#include <tuple>
#include <variant>

#include "receiver_scheduler_sender.hpp"
#include "test_support.hpp"

namespace bexec_tests {

namespace {
struct legacy_wait_sender {
  template <class Self>
  static consteval auto get_completion_signatures() {
    return bexec::completion_signatures<bexec::set_value_t(int)>{};
  }

  template <class Receiver>
  auto connect(Receiver receiver) const {
    return bexec::connect(bexec::just(5), std::move(receiver));
  }
};
}  // namespace

TEST(integration, sync_wait_accepts_signatures_without_an_environment) {
  using namespace bexec::this_thread;
  auto plain = sync_wait(legacy_wait_sender{});
  ASSERT_TRUE(plain);
  EXPECT_EQ(*plain, std::make_tuple(5));

  auto result = sync_wait_with_variant(legacy_wait_sender{});
  ASSERT_TRUE(result);
  EXPECT_EQ(std::get<0>(*result), *plain);
  const auto wrapped = bexec::into_variant(legacy_wait_sender{});
  EXPECT_EQ(sync_wait(wrapped), std::make_optional(std::make_tuple(*result)));
}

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

TEST(integration, sync_wait_supplies_the_scheduler_for_deferred_connections) {
  auto make = []() noexcept { return receiver_scheduler_sender{}; };
  auto check = [](auto work) {
    auto result = bexec::this_thread::sync_wait(std::move(work));
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 42);
  };
  check(bexec::let_value(bexec::just(), make));
  check(bexec::repeat_until(make, []() noexcept { return true; }));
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
  auto wait = [](auto child) {
    auto work =
        bexec::when_all(std::move(child)) |
        bexec::upon_error([](std::exception_ptr) noexcept { return 2.5; });
    return bexec::this_thread::sync_wait_with_variant(std::move(work));
  };
  auto ready = wait(bexec::just(1));
  static_assert(std::same_as<decltype(ready),
                             std::optional<std::variant<std::tuple<int>>>>);
  ASSERT_TRUE(ready);
  EXPECT_EQ(std::get<0>(*ready), std::make_tuple(1));

  // The wait environment exposes the potentially throwing child connection.
  auto result = wait(legacy_wait_sender{});
  static_assert(std::variant_size_v<typename decltype(result)::value_type> ==
                2);
  ASSERT_TRUE(result);
  EXPECT_EQ(std::get<std::tuple<int>>(*result), std::make_tuple(5));
}

namespace {
template <class Tag, class... Others>
struct borrowed_sender {
  using completion_signatures =
      bexec::completion_signatures<Others..., Tag(int)>;

  template <class Self, class Env>
  static consteval auto get_completion_signatures() {
    if constexpr (requires(const Env& env) { bexec::get_scheduler(env); }) {
      return bexec::completion_signatures<Others..., Tag(const int&)>{};
    } else {
      return completion_signatures{};
    }
  }

  template <class Receiver>
  struct operation {
    Receiver receiver;
    void start() noexcept {
      const int payload = 41;
      Tag{}(std::move(receiver), payload);
    }
  };

  template <class Receiver>
  auto connect(Receiver receiver) const noexcept {
    return operation<Receiver>{std::move(receiver)};
  }
};
}  // namespace

TEST(integration, sync_wait_owns_errors_borrowed_from_the_completed_sender) {
  using borrowed_error_sender =
      borrowed_sender<bexec::set_error_t, bexec::set_value_t(int)>;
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

namespace {
struct inline_scheduler {
  auto schedule() const noexcept { return bexec::just(); }
  bool operator==(const inline_scheduler&) const = default;
};

struct distinguish_payload {
  double operator()(std::exception_ptr) const noexcept { return -1; }
  double operator()(int&& value) const noexcept { return value + 0.5; }
  int operator()(const int& value) const noexcept { return value; }
};
}  // namespace

TEST(integration, stored_completions_use_owned_payload_overloads) {
  using value_sender = borrowed_sender<bexec::set_value_t>;
  auto direct = bexec::this_thread::sync_wait(
      bexec::starts_on(inline_scheduler{}, value_sender{}) |
      bexec::then(distinguish_payload{}));
  ASSERT_TRUE(direct);
  EXPECT_EQ(std::get<0>(*direct), 41);

  auto scheduled = bexec::this_thread::sync_wait(
      bexec::on(inline_scheduler{}, value_sender{}) |
      bexec::then(distinguish_payload{}));
  ASSERT_TRUE(scheduled);
  EXPECT_EQ(std::get<0>(*scheduled), 41.5);

  auto grouped = bexec::this_thread::sync_wait(
      bexec::when_all(borrowed_sender<bexec::set_error_t>{}, bexec::just()) |
      bexec::upon_error(distinguish_payload{}));
  ASSERT_TRUE(grouped);
  EXPECT_EQ(std::get<0>(*grouped), 41.5);

  auto repeated = bexec::this_thread::sync_wait(
      bexec::repeat_until(
          []() noexcept { return borrowed_sender<bexec::set_error_t>{}; },
          []() noexcept { return true; }) |
      bexec::upon_error(distinguish_payload{}));
  ASSERT_TRUE(repeated);
  EXPECT_EQ(std::get<0>(*repeated), 41.5);
}

}  // namespace bexec_tests
