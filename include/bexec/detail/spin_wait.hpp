/**
 * @file include/bexec/detail/spin_wait.hpp
 * @brief Short spin with a processor hint followed by yielding.
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_SPIN_WAIT_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_SPIN_WAIT_HPP_

#include <cstdint>
#include <thread>

namespace bexec::detail {

inline void cpu_pause() noexcept {
#if defined(__i386__) || defined(__x86_64__)
  asm volatile("pause");
#elif defined(__aarch64__) || defined(__arm__)
  asm volatile("yield");
#elif defined(__powerpc64__)
  asm volatile("or 27,27,27");
#endif
}

struct spin_wait {
  static constexpr std::uint32_t yield_threshold = 20;
  std::uint32_t count{0};

  void wait() noexcept {
    if (count++ < yield_threshold) {
      cpu_pause();
    } else {
      std::this_thread::yield();
    }
  }
};

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_SPIN_WAIT_HPP_
