/**
 * @file include/bexec/associate.hpp
 * @brief Scope association sender adaptor.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-07-23
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Defines the public associate(sender, token) pipeable sender adaptor. Its
 * associated sender and operation-state representations are intentionally
 * implementation details.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_ASSOCIATE_HPP_
#define BEXEC_INCLUDE_BEXEC_ASSOCIATE_HPP_

#include <bexec/detail/associate.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/scope_concepts.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <type_traits>
#include <utility>

namespace bexec {

namespace detail {

template <class Token>
class associate_closure {
 public:
  explicit associate_closure(Token token) noexcept(
      std::is_nothrow_move_constructible_v<Token>)
      : token_(std::move(token)) {}

  template <sender Sender>
    requires std::constructible_from<std::remove_cvref_t<Sender>, Sender>
  [[nodiscard]] auto operator()(Sender&& sender) const& {
    return make_associated_sender(token_, std::forward<Sender>(sender));
  }

  template <sender Sender>
    requires std::constructible_from<std::remove_cvref_t<Sender>, Sender>
  [[nodiscard]] auto operator()(Sender&& sender) && {
    return make_associated_sender(std::move(token_),
                                  std::forward<Sender>(sender));
  }

 private:
  Token token_;
};

}  // namespace detail

template <sender Sender, scope_token Token>
  requires std::constructible_from<std::remove_cvref_t<Sender>, Sender>
[[nodiscard]] auto operator|(Sender&& sender,
                             detail::associate_closure<Token> closure) {
  return std::move(closure)(std::forward<Sender>(sender));
}

/**
 * @brief Pipeable sender adaptor that associates work with a scope token.
 *
 * The returned sender is unspecified. It owns a successful association and
 * completes with set_stopped() without connecting the wrapped child when the
 * token rejects association.
 */
struct associate_t {
  template <sender Sender, scope_token Token>
    requires bexec::sender<
                 std::remove_cvref_t<decltype(detail::wrap_scope_sender(
                     std::declval<const Token&>(), std::declval<Sender>()))>> &&
             std::constructible_from<std::remove_cvref_t<Sender>, Sender>
  [[nodiscard]] auto operator()(Sender&& sender, Token token) const {
    return detail::make_associated_sender(std::move(token),
                                          std::forward<Sender>(sender));
  }

  template <scope_token Token>
  [[nodiscard]] auto operator()(Token token) const {
    return detail::associate_closure<std::remove_cvref_t<Token>>{
        std::move(token)};
  }
};

inline constexpr associate_t associate{};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_ASSOCIATE_HPP_
