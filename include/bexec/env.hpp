/**
 * @file include/bexec/env.hpp
 * @brief Environment helpers for stop-token-aware receivers.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Defines empty_env and env_with_stop_token so receivers and algorithms can
 * answer get_stop_token/get_allocator while delegating other queries.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_ENV_HPP_
#define BEXEC_INCLUDE_BEXEC_ENV_HPP_

#include <bexec/query.hpp>
#include <bexec/stop_token.hpp>
#include <concepts>
#include <type_traits>
#include <utility>

namespace bexec {

/**
 * @brief Empty environment that provides fallback stop token and allocator.
 */
struct empty_env {
  /** @brief Returns a token that never requests stop. */
  [[nodiscard]] never_stop_token query(get_stop_token_t) const noexcept {
    return {};
  }

  /** @brief Returns the default allocator used by allocator-aware operations.
   */
  [[nodiscard]] std::allocator<std::byte> query(
      get_allocator_t) const noexcept {
    return {};
  }
};

/**
 * @brief Environment wrapper that overrides get_stop_token and delegates other
 * queries.
 */
template <class BaseEnv = empty_env>
class env_with_stop_token {
 public:
  env_with_stop_token(inplace_stop_token token, BaseEnv base = {})
      : token_(std::move(token)), base_(std::move(base)) {}

  [[nodiscard]] inplace_stop_token query(get_stop_token_t) const noexcept {
    return token_;
  }

  template <class QueryTag, class... Args>
    requires(!std::same_as<std::remove_cvref_t<QueryTag>, get_stop_token_t> &&
             requires(const BaseEnv& base, QueryTag&& tag, Args&&... args) {
               bexec::query(base, std::forward<QueryTag>(tag),
                            std::forward<Args>(args)...);
             })
  decltype(auto) query(QueryTag&& tag, Args&&... args) const
      noexcept(noexcept(bexec::query(base_, std::forward<QueryTag>(tag),
                                     std::forward<Args>(args)...))) {
    return bexec::query(base_, std::forward<QueryTag>(tag),
                        std::forward<Args>(args)...);
  }

 private:
  inplace_stop_token token_;
  BaseEnv base_;
};

/**
 * @brief Environment wrapper that overrides get_scheduler and delegates other
 * queries.
 */
template <class Scheduler, class BaseEnv = empty_env>
class env_with_scheduler {
 public:
  env_with_scheduler(Scheduler scheduler, BaseEnv base = {})
      : scheduler_(std::move(scheduler)), base_(std::move(base)) {}

  [[nodiscard]] Scheduler query(get_scheduler_t) const
      noexcept(std::is_nothrow_copy_constructible_v<Scheduler>) {
    return scheduler_;
  }

  [[nodiscard]] Scheduler query(get_delegation_scheduler_t) const
      noexcept(std::is_nothrow_copy_constructible_v<Scheduler>) {
    return scheduler_;
  }

  template <class QueryTag, class... Args>
    requires(!std::same_as<std::remove_cvref_t<QueryTag>, get_scheduler_t> &&
             !std::same_as<std::remove_cvref_t<QueryTag>,
                           get_delegation_scheduler_t> &&
             requires(const BaseEnv& base, QueryTag&& tag, Args&&... args) {
               bexec::query(base, std::forward<QueryTag>(tag),
                            std::forward<Args>(args)...);
             })
  decltype(auto) query(QueryTag&& tag, Args&&... args) const
      noexcept(noexcept(bexec::query(base_, std::forward<QueryTag>(tag),
                                     std::forward<Args>(args)...))) {
    return bexec::query(base_, std::forward<QueryTag>(tag),
                        std::forward<Args>(args)...);
  }

 private:
  Scheduler scheduler_;
  BaseEnv base_;
};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_ENV_HPP_
