/**
 * @file include/bexec/detail/scope_stop_token.hpp
 * @brief Combined scope and receiver cancellation.
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_SCOPE_STOP_TOKEN_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_SCOPE_STOP_TOKEN_HPP_

#include <atomic>
#include <bexec/env.hpp>
#include <bexec/query.hpp>
#include <bexec/stop_token.hpp>
#include <concepts>
#include <type_traits>
#include <utility>

namespace bexec::detail {

template <class BaseToken>
class scope_stop_token;

template <class BaseToken>
inline constexpr bool
    is_builtin_stoppable_token_v<scope_stop_token<BaseToken>> = true;

template <class BaseToken, class Callback>
class scope_stop_callback {
  struct callback_ref {
    scope_stop_callback* self;

    void operator()() const noexcept { self->call_once(); }
  };

  using scope_callback_type = inplace_stop_token::callback_type<callback_ref>;
  using base_callback_type =
      typename BaseToken::template callback_type<callback_ref>;

  // Both registrations see named tokens. A custom token may select a
  // different constructor for a mutable lvalue than for a temporary.
  template <class Arg>
  static constexpr bool nothrow_registration =
      std::is_nothrow_constructible_v<std::decay_t<Callback>, Arg> &&
      std::is_nothrow_constructible_v<scope_callback_type, inplace_stop_token&,
                                      callback_ref> &&
      std::is_nothrow_constructible_v<base_callback_type, BaseToken&,
                                      callback_ref>;

 public:
  scope_stop_callback(const scope_stop_callback&) = delete;
  scope_stop_callback& operator=(const scope_stop_callback&) = delete;
  scope_stop_callback(scope_stop_callback&&) = delete;
  scope_stop_callback& operator=(scope_stop_callback&&) = delete;

  template <class CallbackArg>
  scope_stop_callback(
      scope_stop_token<BaseToken> token,
      CallbackArg&& callback) noexcept(nothrow_registration<CallbackArg>)
      : callback_(std::forward<CallbackArg>(callback)),
        scope_callback_(token.scope_token_, callback_ref{this}),
        base_callback_(token.base_token_, callback_ref{this}) {}

 private:
  void call_once() noexcept {
    bool expected = false;
    if (!called_.compare_exchange_strong(expected, true,
                                         std::memory_order_acq_rel,
                                         std::memory_order_acquire)) {
      return;
    }

    callback_();
  }

  std::decay_t<Callback> callback_;
  std::atomic_bool called_{false};
  // Either registration may invoke inline, so both fields above must
  // already be live. If the second registration throws, the first one
  // unregisters before its callback and the once flag are destroyed.
  scope_callback_type scope_callback_;
  base_callback_type base_callback_;
};

template <class BaseToken>
class scope_stop_token {
 public:
  template <class Callback>
  using callback_type = scope_stop_callback<BaseToken, std::decay_t<Callback>>;

  scope_stop_token(inplace_stop_token scope_token, BaseToken base_token)
      : scope_token_(std::move(scope_token)),
        base_token_(std::move(base_token)) {}

  [[nodiscard]] bool stop_requested() const noexcept {
    return scope_token_.stop_requested() || base_token_.stop_requested();
  }

 private:
  template <class, class>
  friend class scope_stop_callback;

  inplace_stop_token scope_token_;
  BaseToken base_token_;
};

template <class BaseEnv>
class env_with_scope_stop_token {
 public:
  env_with_scope_stop_token(inplace_stop_token scope_token, BaseEnv base)
      : scope_token_(std::move(scope_token)), base_(std::move(base)) {}

  [[nodiscard]] auto query(get_stop_token_t) const noexcept {
    return scope_stop_token{scope_token_, bexec::get_stop_token(base_)};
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
  inplace_stop_token scope_token_;
  BaseEnv base_;
};

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_SCOPE_STOP_TOKEN_HPP_
