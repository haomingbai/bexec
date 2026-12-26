/**
 * @file tests/basic/stop_token.cpp
 * @brief Basic stop-token registration tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/stop_token.hpp>
#include <optional>
#include <type_traits>

#include "test_support.hpp"

namespace bexec_tests {

TEST(basic, stop_callback_noexcept_matches_owned_storage) {
  struct callback {
    callback() = default;
    callback(const callback&) noexcept(false) {}
    callback(callback&&) noexcept = default;
    void operator()() noexcept {}
  };
  using token = bexec::inplace_stop_token;
  using registration = bexec::inplace_stop_callback<callback&>;
  static_assert(
      std::is_nothrow_constructible_v<registration, token, callback&>);
  static_assert(!std::is_nothrow_constructible_v<
                bexec::inplace_stop_callback<const callback&>, token,
                const callback&>);
  callback fn;
  bexec::inplace_stop_source source;
  registration cb{source.get_token(), fn};
  EXPECT_TRUE(source.request_stop());
}

TEST(basic, stop_token_registration_and_unregistration) {
  bexec::inplace_stop_source source;
  auto token = source.get_token();
  int callbacks = 0;
  {
    bexec::inplace_stop_callback callback{token, [&] { ++callbacks; }};
  }
  EXPECT_TRUE(source.request_stop());
  EXPECT_EQ(callbacks, 0);

  bexec::inplace_stop_callback late{token, [&] { ++callbacks; }};
  EXPECT_EQ(callbacks, 1);
  EXPECT_FALSE(source.request_stop());
}

TEST(basic, late_registration_during_notification) {
  bexec::inplace_stop_source source;
  int calls = 0;
  auto register_late = [&]() noexcept {
    bexec::inplace_stop_callback late{source.get_token(),
                                      [&]() noexcept { ++calls; }};
    EXPECT_EQ(calls, 1);
  };
  bexec::inplace_stop_callback first{source.get_token(), register_late};
  source.request_stop();
  EXPECT_EQ(calls, 1);
}

TEST(basic, removing_an_inner_callback_repairs_its_neighbors) {
  bexec::inplace_stop_source source;
  const auto token = source.get_token();
  int calls = 0;
  auto increment = [&] { ++calls; };
  using registration = bexec::inplace_stop_callback<decltype(increment)>;
  std::optional<registration> first{std::in_place, token, increment};
  std::optional<registration> middle{std::in_place, token, increment};
  registration last{token, increment};
  middle.reset();
  first.reset();
  EXPECT_TRUE(source.request_stop());
  EXPECT_EQ(calls, 1);
}

}  // namespace bexec_tests
