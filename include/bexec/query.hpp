/**
 * @file include/bexec/query.hpp
 * @brief Environment query customization points and query tags.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Defines get_stop_token, get_allocator, get_scheduler, and query so
 * environments can answer member-based queries with sensible fallback behavior.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_QUERY_HPP_
#define BEXEC_INCLUDE_BEXEC_QUERY_HPP_

#include <bexec/stop_token.hpp>
#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace bexec {

namespace detail {

// Check the implicit conversion used by a by-value return, including a
// potentially throwing copy from a reference. Prvalues need no move.
template <class T>
void accept_decayed(std::decay_t<T>) noexcept;

template <class Env, class Tag>
concept has_member_query =
    requires(Env& env, const Tag& tag) { std::as_const(env).query(tag); };

template <class Env, class Tag>
concept nothrow_value_query = requires(Env& env, const Tag& tag) {
  {
    accept_decayed<decltype(std::as_const(env).query(tag))>(
        std::as_const(env).query(tag))
  } noexcept;
};

}  // namespace detail

/**
 * @brief Query object used to obtain a stop token from a queryable object.
 */
struct get_stop_token_t {
  template <class Env>
    requires(!detail::has_member_query<Env, get_stop_token_t> ||
             detail::nothrow_value_query<Env, get_stop_token_t>)
  constexpr auto operator()(Env&& env) const noexcept {
    if constexpr (detail::has_member_query<Env, get_stop_token_t>) {
      return std::as_const(env).query(*this);
    } else {
      return never_stop_token{};
    }
  }
};

/**
 * @brief Query object used to obtain an allocator from a queryable object.
 */
struct get_allocator_t {
  template <class Env>
    requires(!detail::has_member_query<Env, get_allocator_t> ||
             detail::nothrow_value_query<Env, get_allocator_t>)
  constexpr auto operator()(Env&& env) const noexcept {
    if constexpr (detail::has_member_query<Env, get_allocator_t>) {
      return std::as_const(env).query(*this);
    } else {
      return std::allocator<std::byte>{};
    }
  }
};

/**
 * @brief Query object used to obtain a scheduler from a queryable object.
 */
struct get_scheduler_t {
  template <class Env>
    requires requires(Env&& env, const get_scheduler_t& self) {
      { std::as_const(env).query(self) } noexcept;
    }
  constexpr decltype(auto) operator()(Env&& env) const noexcept {
    return std::as_const(env).query(*this);
  }
};

/**
 * @brief Query object used to obtain a delegation scheduler from an
 * environment.
 */
struct get_delegation_scheduler_t {
  template <class Env>
    requires requires(Env&& env, const get_delegation_scheduler_t& self) {
      { std::as_const(env).query(self) } noexcept;
    }
  constexpr decltype(auto) operator()(Env&& env) const noexcept {
    return std::as_const(env).query(*this);
  }
};

inline constexpr get_stop_token_t get_stop_token{};
inline constexpr get_allocator_t get_allocator{};
inline constexpr get_scheduler_t get_scheduler{};
inline constexpr get_delegation_scheduler_t get_delegation_scheduler{};

/**
 * @brief Invokes a query object with a queryable object.
 */
struct query_t {
  template <class Env, class QueryTag, class... Args>
    requires requires(QueryTag&& tag, Env&& env, Args&&... args) {
      std::forward<QueryTag>(tag)(std::forward<Env>(env),
                                  std::forward<Args>(args)...);
    }
  constexpr decltype(auto) operator()(Env&& env, QueryTag&& tag,
                                      Args&&... args) const
      noexcept(noexcept(std::forward<QueryTag>(tag)(
          std::forward<Env>(env), std::forward<Args>(args)...))) {
    return std::forward<QueryTag>(tag)(std::forward<Env>(env),
                                       std::forward<Args>(args)...);
  }
};

inline constexpr query_t query{};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_QUERY_HPP_
