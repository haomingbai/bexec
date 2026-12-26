/**
 * @file include/bexec/scope_concepts.hpp
 * @brief Scope association and token requirements.
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_SCOPE_CONCEPTS_HPP_
#define BEXEC_INCLUDE_BEXEC_SCOPE_CONCEPTS_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <type_traits>
#include <utility>

namespace bexec {

namespace detail {

struct scope_token_test_sender {
  using completion_signatures = bexec::completion_signatures<set_value_t()>;
};

}  // namespace detail

/**
 * @brief Concept for an owning association obtained from a scope token.
 */
template <class Assoc>
concept scope_association =
    std::movable<std::remove_cvref_t<Assoc>> &&
    std::is_nothrow_move_constructible_v<std::remove_cvref_t<Assoc>> &&
    std::is_nothrow_move_assignable_v<std::remove_cvref_t<Assoc>> &&
    std::is_nothrow_default_constructible_v<std::remove_cvref_t<Assoc>> &&
    std::default_initializable<std::remove_cvref_t<Assoc>> &&
    requires(const std::remove_cvref_t<Assoc>& assoc) {
      { static_cast<bool>(assoc) } noexcept;
      {
        assoc.try_associate()
      } noexcept -> std::same_as<std::remove_cvref_t<Assoc>>;
    };

/**
 * @brief Concept for tokens that associate and wrap scope-bound senders.
 */
template <class Token>
concept scope_token =
    std::copyable<std::remove_cvref_t<Token>> &&
    std::is_nothrow_copy_constructible_v<std::remove_cvref_t<Token>> &&
    std::is_nothrow_move_constructible_v<std::remove_cvref_t<Token>> &&
    std::is_nothrow_copy_assignable_v<std::remove_cvref_t<Token>> &&
    std::is_nothrow_move_assignable_v<std::remove_cvref_t<Token>> &&
    requires(const std::remove_cvref_t<Token>& token,
             detail::scope_token_test_sender sender) {
      { token.try_associate() } noexcept -> scope_association;
      { token.wrap(std::move(sender)) } noexcept -> bexec::sender;
    };

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_SCOPE_CONCEPTS_HPP_
