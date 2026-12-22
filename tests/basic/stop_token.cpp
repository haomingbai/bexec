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

#include "test_support.hpp"

namespace bexec_tests {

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
  bexec::inplace_stop_callback first{source.get_token(), [&]() noexcept {
                                       bexec::inplace_stop_callback late{
                                           source.get_token(),
                                           [&]() noexcept { ++calls; }};
                                       EXPECT_EQ(calls, 1);
                                     }};
  source.request_stop();
  EXPECT_EQ(calls, 1);
}

}  // namespace bexec_tests
