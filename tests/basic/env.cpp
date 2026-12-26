/**
 * @file tests/basic/env.cpp
 * @brief Tests receiver environment and query behavior.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Verifies empty_env, get_env fallback behavior, env_with_stop_token,
 * get_stop_token, and delegated environment queries.
 */

#include <bexec/counting_scope.hpp>
#include <bexec/env.hpp>
#include <bexec/just.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/sender.hpp>
#include <bexec/sync_wait.hpp>
#include <concepts>
#include <cstddef>
#include <memory>

#include "test_support.hpp"

namespace bexec_tests {

namespace {

struct throwing_queries {
  bexec::empty_env get_env() const;
  bexec::never_stop_token query(bexec::get_stop_token_t) const;
  std::allocator<std::byte> query(bexec::get_allocator_t) const;
  int query(bexec::get_scheduler_t) const;
  int query(bexec::get_delegation_scheduler_t) const;
};

struct throwing_copy {
  throwing_copy(const throwing_copy&) noexcept(false);
};

struct borrowed_results {
  const throwing_copy& get_env() const noexcept;
  const throwing_copy& query(bexec::get_stop_token_t) const noexcept;
  const throwing_copy& query(bexec::get_allocator_t) const noexcept;
  const throwing_copy& query(bexec::get_scheduler_t) const noexcept;
};

struct immovable_env {
  immovable_env() = default;
  immovable_env(immovable_env&&) = delete;
  immovable_env get_env() const noexcept { return {}; }
};

static_assert(!std::invocable<bexec::get_env_t, throwing_queries>);
static_assert(!std::invocable<bexec::get_stop_token_t, throwing_queries>);
static_assert(!std::invocable<bexec::get_allocator_t, throwing_queries>);
static_assert(!std::invocable<bexec::get_scheduler_t, throwing_queries>);
static_assert(
    !std::invocable<bexec::get_delegation_scheduler_t, throwing_queries>);
static_assert(!std::invocable<bexec::get_env_t, borrowed_results>);
static_assert(!std::invocable<bexec::get_stop_token_t, borrowed_results>);
static_assert(!std::invocable<bexec::get_allocator_t, borrowed_results>);
static_assert(std::same_as<decltype(bexec::get_scheduler(borrowed_results{})),
                           const throwing_copy&>);
static_assert(
    std::same_as<decltype(bexec::get_env(immovable_env{})), immovable_env>);

}  // namespace

struct allocator_counts {
  int allocations{0};
  int deallocations{0};
};

template <class T>
struct counting_allocator {
  using value_type = T;

  std::shared_ptr<allocator_counts> counts;

  counting_allocator() = default;

  explicit counting_allocator(std::shared_ptr<allocator_counts> counts_value)
      : counts(std::move(counts_value)) {}

  template <class U>
  counting_allocator(const counting_allocator<U>& other) noexcept
      : counts(other.counts) {}

  [[nodiscard]] T* allocate(std::size_t count) {
    if (counts) {
      ++counts->allocations;
    }
    return std::allocator<T>{}.allocate(count);
  }

  void deallocate(T* pointer, std::size_t count) noexcept {
    if (counts) {
      ++counts->deallocations;
    }
    std::allocator<T>{}.deallocate(pointer, count);
  }

  template <class U>
  bool operator==(const counting_allocator<U>& other) const noexcept {
    return counts == other.counts;
  }
};

struct allocator_env {
  counting_allocator<std::byte> allocator;

  [[nodiscard]] counting_allocator<std::byte> query(
      bexec::get_allocator_t) const noexcept {
    return allocator;
  }
};

TEST(basic, environment_query_contracts) {
  auto fallback_allocator =
      bexec::query(bexec::empty_env{}, bexec::get_allocator);
  static_assert(
      std::same_as<decltype(fallback_allocator), std::allocator<std::byte>>);

  auto counts = std::make_shared<allocator_counts>();
  allocator_env custom_env{counting_allocator<std::byte>{counts}};
  auto custom_allocator = bexec::get_allocator(custom_env);
  auto queried_custom_allocator =
      bexec::query(custom_env, bexec::get_allocator);
  EXPECT_EQ(custom_allocator.counts, counts);
  EXPECT_EQ(queried_custom_allocator.counts, counts);

  bexec::inplace_stop_source source;
  source.request_stop();

  using env_type = bexec::env_with_stop_token<>;
  env_type env{source.get_token()};

  bexec::run_loop loop;
  auto state = std::make_shared<shared_state>();
  env_receiver<env_type> receiver{state, env};

  auto operation =
      bexec::connect(bexec::schedule(loop.get_scheduler()), receiver);
  bexec::start(operation);

  EXPECT_EQ(state->signal, signal_kind::none);
  loop.finish();
  loop.run();
  EXPECT_EQ(state->signal, signal_kind::stopped);
}

TEST(basic, spawn_uses_the_supplied_allocator_through_completion) {
  auto counts = std::make_shared<allocator_counts>();
  allocator_env env{counting_allocator<std::byte>{counts}};
  bexec::simple_counting_scope scope;
  bexec::spawn(bexec::just(), scope.get_token(), env);
  EXPECT_EQ(counts->allocations, 1);
  EXPECT_EQ(counts->deallocations, 1);
  auto future = bexec::spawn_future(bexec::just(3), scope.get_token(), env);
  EXPECT_EQ(counts->allocations, 2);
  EXPECT_EQ(counts->deallocations, 1);
  auto result = bexec::this_thread::sync_wait(std::move(future));
  ASSERT_TRUE(result);
  EXPECT_EQ(std::get<0>(*result), 3);
  EXPECT_EQ(counts->deallocations, 2);
}

TEST(basic, failed_spawn_connect_releases_the_allocated_state) {
  // A connect failure happens before start, outside the sender's signals.
  struct failing_child : throwing_connect_sender {
    using completion_signatures =
        bexec::completion_signatures<bexec::set_value_t()>;
  };
  auto counts = std::make_shared<allocator_counts>();
  allocator_env env{counting_allocator<std::byte>{counts}};
  bexec::simple_counting_scope scope;
  EXPECT_THROW(bexec::spawn(failing_child{}, scope.get_token(), env),
               std::runtime_error);
  EXPECT_EQ(counts->allocations, 1);
  EXPECT_EQ(counts->deallocations, 1);
  EXPECT_THROW(
      (void)bexec::spawn_future(failing_child{}, scope.get_token(), env),
      std::runtime_error);
  EXPECT_EQ(counts->allocations, 2);
  EXPECT_EQ(counts->deallocations, 2);
}

}  // namespace bexec_tests
