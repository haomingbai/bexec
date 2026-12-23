/**
 * @file tests/integration/into_variant.cpp
 * @brief into_variant and when_all integration tests.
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
#include <bexec/when_all.hpp>
#include <string>
#include <tuple>
#include <type_traits>
#include <variant>

#include "choice_sender.hpp"
#include "test_support.hpp"

namespace bexec_tests {

TEST(integration, into_variant_composes_with_when_all) {
  auto result = bexec::this_thread::sync_wait(bexec::when_all_with_variant(
      choice_sender{choice_sender::outcome::string},
      choice_sender{choice_sender::outcome::integer}));

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(
      std::holds_alternative<std::tuple<std::string>>(std::get<0>(*result)));
  EXPECT_TRUE(std::holds_alternative<std::tuple<int>>(std::get<1>(*result)));
}

TEST(integration, into_variant_advertises_future_registration_errors) {
  bexec::simple_counting_scope scope;
  auto work = bexec::into_variant(
      bexec::spawn_future(bexec::just(1), scope.get_token()));
  using signals =
      bexec::completion_signatures_of_t<decltype(work), failing_env>;
  EXPECT_EQ(signals::count_of<bexec::set_error_t>(), 1U);

  failing_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
  ASSERT_TRUE(out.state->exception);
  EXPECT_THROW(std::rethrow_exception(out.state->exception), std::bad_alloc);
}

namespace {
struct recovery_receiver : failing_receiver {
  template <class... Tuples>
  void set_value(std::variant<Tuples...> value) noexcept {
    state->signal = signal_kind::value;
    EXPECT_EQ(sizeof...(Tuples), 2U);
    std::visit(
        [](const auto& tuple) {
          EXPECT_TRUE((
              std::same_as<std::decay_t<decltype(tuple)>, std::tuple<double>>));
          EXPECT_EQ(std::get<0>(tuple), 2.5);
        },
        value);
  }
};
}  // namespace

TEST(integration, into_variant_preserves_the_recovery_value_type) {
  bexec::simple_counting_scope scope;
  auto work =
      bexec::spawn_future(bexec::just(1), scope.get_token()) |
      bexec::upon_error([](std::exception_ptr) noexcept { return 2.5; }) |
      bexec::into_variant();
  recovery_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::value);
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
}

}  // namespace bexec_tests
