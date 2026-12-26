/**
 * @file tests/basic/sync_wait.cpp
 * @brief Basic sync_wait completion tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/just.hpp>
#include <bexec/sync_wait.hpp>
#include <bexec/then.hpp>
#include <exception>
#include <functional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <variant>

#include "test_support.hpp"

namespace bexec_tests {

TEST(basic, waits_are_passable_function_objects) {
  using namespace bexec::this_thread;
  static_assert(std::same_as<decltype(sync_wait), const sync_wait_t>);
  static_assert(std::same_as<decltype(sync_wait_with_variant),
                             const sync_wait_with_variant_t>);
  auto result = std::invoke(sync_wait, bexec::just());
  EXPECT_TRUE(result.has_value());
  auto values = std::invoke(sync_wait_with_variant, bexec::just(42));
  ASSERT_TRUE(values);
  EXPECT_EQ(std::get<0>(std::get<std::tuple<int>>(*values)), 42);
}

TEST(basic, sync_wait_value_error_and_stopped) {
  auto value = bexec::this_thread::sync_wait(bexec::just(1, 2));
  ASSERT_TRUE(value.has_value());
  EXPECT_EQ(std::get<0>(*value), 1);
  EXPECT_EQ(std::get<1>(*value), 2);

  EXPECT_FALSE(
      bexec::this_thread::sync_wait(bexec::just_stopped()).has_value());

  bool caught = false;
  try {
    (void)bexec::this_thread::sync_wait(bexec::just_error(42));
  } catch (int error) {
    caught = error == 42;
  }
  EXPECT_TRUE(caught);
}

namespace {
struct borrowed_throwing_error {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(),
                                   bexec::set_error_t(const throwing_value&)>;

  template <class Receiver>
  struct operation {
    Receiver receiver;
    void start() noexcept {
      const throwing_value error;
      bexec::set_error(std::move(receiver), error);
    }
  };

  template <class Receiver>
  auto connect(Receiver receiver) const noexcept {
    return operation<Receiver>{std::move(receiver)};
  }
};
}  // namespace

TEST(basic, sync_wait_rethrows_failure_to_store_a_borrowed_error) {
  EXPECT_THROW((void)bexec::this_thread::sync_wait(borrowed_throwing_error{}),
               std::runtime_error);
  EXPECT_THROW((void)bexec::this_thread::sync_wait_with_variant(
                   borrowed_throwing_error{}),
               std::runtime_error);
}

TEST(basic, sync_wait_error_construction_and_rethrow) {
  // set_value else-branch: value move construction throws, caught and
  // re-thrown by sync_wait as std::exception_ptr (via throw_error).
  {
    bool caught = false;
    try {
      (void)bexec::this_thread::sync_wait(throwing_value_sender{});
    } catch (const std::runtime_error& error) {
      caught = std::string(error.what()) == "throwing_value move";
    }
    EXPECT_TRUE(caught);
  }

  // throw_error: an std::exception_ptr error is rethrown unchanged.
  {
    bool caught = false;
    try {
      (void)bexec::this_thread::sync_wait(bexec::just_error(
          std::make_exception_ptr(std::runtime_error("rethrown"))));
    } catch (const std::runtime_error& error) {
      caught = std::string(error.what()) == "rethrown";
    }
    EXPECT_TRUE(caught);
  }
}

namespace {
template <class Sender>
concept accepts_plain_wait =
    requires(Sender s) { bexec::this_thread::sync_wait(std::move(s)); };

struct wait_sensitive_sender {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_stopped_t()>;
  bool fail;

  template <class Self, class Env>
  static consteval auto get_completion_signatures() {
    if constexpr (requires(const Env& env) { bexec::get_scheduler(env); }) {
      return bexec::completion_signatures<bexec::set_value_t(int),
                                          bexec::set_value_t(double),
                                          bexec::set_error_t(int)>{};
    } else {
      return completion_signatures{};
    }
  }

  template <class Receiver>
  struct operation {
    Receiver receiver;
    bool fail;
    void start() noexcept {
      if constexpr (requires {
                      bexec::get_scheduler(bexec::get_env(receiver));
                    }) {
        if (fail)
          bexec::set_error(std::move(receiver), 41);
        else
          bexec::set_value(std::move(receiver), 2.5);
      } else {
        bexec::set_stopped(std::move(receiver));
      }
    }
  };

  template <class Receiver>
  auto connect(Receiver receiver) const noexcept {
    return operation<Receiver>{std::move(receiver), fail};
  }
};
}  // namespace

TEST(basic, sync_wait_selects_the_variant_for_multiple_actual_values) {
  static_assert(!accepts_plain_wait<wait_sensitive_sender>);
  auto value =
      bexec::this_thread::sync_wait_with_variant(wait_sensitive_sender{false});
  ASSERT_TRUE(value);
  EXPECT_EQ(std::get<0>(std::get<std::tuple<double>>(*value)), 2.5);
  EXPECT_THROW((void)bexec::this_thread::sync_wait_with_variant(
                   wait_sensitive_sender{true}),
               int);
}

TEST(basic, sync_wait_rethrows_an_environment_specific_error) {
  auto work = wait_sensitive_sender{true} |
              bexec::then([](auto value) noexcept { return double(value); });
  EXPECT_THROW((void)bexec::this_thread::sync_wait(std::move(work)), int);
}

TEST(basic, sync_wait_deduplicates_owned_errors) {
  struct errors {
    using completion_signatures = bexec::completion_signatures<
        bexec::set_error_t(const int&), bexec::set_error_t(int),
        bexec::set_error_t(const std::exception_ptr&)>;
  };
  using stored = bexec::this_thread::detail::sync_wait_error_variant_t<errors>;
  static_assert(std::same_as<stored, std::variant<int, std::exception_ptr>>);
}

}  // namespace bexec_tests
