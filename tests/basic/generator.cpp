/**
 * @file tests/basic/generator.cpp
 * @brief Basic generator range and iterator tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-22
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/generator.hpp>
#include <concepts>
#include <ranges>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include "test_support.hpp"

namespace bexec_tests {
namespace {

bexec::generator<int> values() {
  co_yield 1;
  co_yield 2;
  co_yield 3;
}

bexec::generator<int> empty_values() { co_return; }

}  // namespace

TEST(basic, generator_models_single_pass_range) {
  static_assert(std::ranges::input_range<bexec::generator<int>>);
  static_assert(
      std::same_as<std::ranges::range_reference_t<bexec::generator<int>>,
                   const int&>);
  static_assert(!std::copy_constructible<bexec::generator<int>>);
  static_assert(std::movable<bexec::generator<int>>);

  int expected = 1;
  for (int value : values()) {
    EXPECT_EQ(value, expected);
    ++expected;
  }
  EXPECT_EQ(expected, 4);

  int count = 0;
  for ([[maybe_unused]] int value : empty_values()) {
    ++count;
  }
  EXPECT_EQ(count, 0);
}

TEST(basic, generator_exception_propagates) {
  auto gen = []() -> bexec::generator<int> {
    co_yield 1;
    throw std::runtime_error("gen boom");
  }();
  auto it = gen.begin();
  EXPECT_EQ(*it, 1);
  bool caught = false;
  try {
    ++it;
  } catch (const std::runtime_error& e) {
    caught = std::string(e.what()) == "gen boom";
  }
  EXPECT_TRUE(caught);
}

TEST(basic, moving_started_generator_keeps_its_position) {
  auto original = values();
  auto it = original.begin();
  ASSERT_EQ(*it, 1);
  auto moved = std::move(original);
  EXPECT_EQ(original.begin(), original.end());
  EXPECT_EQ(*it, 1);
  EXPECT_EQ(*moved.begin(), 1);
  EXPECT_EQ(*++it, 2);

  bexec::generator<int> assigned;
  assigned = std::move(moved);
  ASSERT_EQ(moved.begin(), moved.end());
  EXPECT_EQ(*assigned.begin(), 2);
  EXPECT_EQ(*it, 2);
  EXPECT_EQ(*++it, 3);
  ++it;
  EXPECT_EQ(it, assigned.end());
  EXPECT_EQ(assigned.begin(), assigned.end());
}

TEST(basic, assigning_a_fresh_generator_resets_the_started_state) {
  auto gen = values();
  EXPECT_EQ(*gen.begin(), 1);
  gen = values();
  auto it = gen.begin();
  ASSERT_NE(it, gen.end());
  EXPECT_EQ(*it, 1);
  it++;
  EXPECT_EQ(*it.operator->(), 2);
}

}  // namespace bexec_tests
