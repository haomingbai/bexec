/**
 * @file tests/integration/vocabulary.cpp
 * @brief Layered environment-query integration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/env.hpp>
#include <bexec/into_variant.hpp>
#include <bexec/just.hpp>
#include <bexec/let.hpp>
#include <bexec/query.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/sync_wait.hpp>
#include <bexec/then.hpp>
#include <tuple>
#include <type_traits>
#include <variant>

#include "test_support.hpp"

namespace bexec_tests {

TEST(integration, vocabulary_layered_environment_queries) {
  bexec::run_loop loop;
  bexec::inplace_stop_source source;
  bexec::env_with_scheduler scheduler_env{loop.get_scheduler(),
                                          bexec::empty_env{}};
  bexec::env_with_stop_token env{source.get_token(), scheduler_env};

  EXPECT_EQ(bexec::get_scheduler(env), loop.get_scheduler());
  EXPECT_EQ(bexec::get_delegation_scheduler(env), loop.get_scheduler());
  EXPECT_FALSE(bexec::get_stop_token(env).stop_requested());
  EXPECT_TRUE(source.request_stop());
  EXPECT_TRUE(bexec::get_stop_token(env).stop_requested());
}

namespace {
// Under a scheduler a reusable sender borrows the original result, while
// consuming it can switch representation or complete without a value.
template <bool StopOnMove = false>
struct qualified_sender {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(double)>;

  template <class Self, class Env>
  static consteval auto get_completion_signatures() {
    if constexpr (std::is_lvalue_reference_v<Self> ||
                  !requires(const Env& env) { bexec::get_scheduler(env); }) {
      return completion_signatures{};
    } else if constexpr (StopOnMove) {
      return bexec::completion_signatures<bexec::set_stopped_t()>{};
    } else {
      return bexec::completion_signatures<bexec::set_value_t(int)>{};
    }
  }

  template <class Receiver>
  auto connect(Receiver r) const& noexcept {
    return bexec::connect(bexec::just(2.5), std::move(r));
  }

  template <class Receiver>
  auto connect(Receiver r) && noexcept {
    if constexpr (!requires { bexec::get_scheduler(bexec::get_env(r)); }) {
      return bexec::connect(bexec::just(2.5), std::move(r));
    } else if constexpr (StopOnMove) {
      return bexec::connect(bexec::just_stopped(), std::move(r));
    } else {
      return bexec::connect(bexec::just(2), std::move(r));
    }
  }
};
}  // namespace

TEST(integration, adaptors_use_the_selected_connect_overload) {
  const auto next =
      bexec::then(qualified_sender<>{}, [](auto v) noexcept { return v; });
  const auto child = bexec::let_value(
      qualified_sender<>{}, [](auto v) noexcept { return bexec::just(v); });
  const auto wrapped = bexec::into_variant(qualified_sender<>{});
  auto a = bexec::this_thread::sync_wait(next);
  auto b = bexec::this_thread::sync_wait(child);
  auto c = bexec::this_thread::sync_wait(wrapped);
  ASSERT_TRUE(a && b && c);
  EXPECT_EQ(std::get<0>(*a), 2.5);
  EXPECT_EQ(std::get<0>(*b), 2.5);
  EXPECT_EQ(std::get<0>(std::get<0>(std::get<0>(*c))), 2.5);
}

TEST(integration, into_variant_has_no_value_for_a_stop_only_environment) {
  auto work =
      bexec::into_variant(qualified_sender<true>{}) |
      bexec::then([](std::variant<std::tuple<double>>) noexcept { return 42; });
  EXPECT_FALSE(bexec::this_thread::sync_wait(std::move(work)));
}

}  // namespace bexec_tests
