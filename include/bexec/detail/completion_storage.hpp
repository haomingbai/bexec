/**
 * @file include/bexec/detail/completion_storage.hpp
 * @brief Construct a completion directly in its operation's variant.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-12-24
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_COMPLETION_STORAGE_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_COMPLETION_STORAGE_HPP_

#include <bexec/detail/type_traits.hpp>
#include <exception>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

namespace bexec::detail {

// The alternative determines whether construction can throw. The variant's
// in-place constructor itself need not be declared noexcept.
template <class Alternative, class Failure = std::exception_ptr, class Variant,
          class... Args>
void emplace_completion(std::optional<Variant>& slot, Args&&... args) noexcept {
  static_assert(variant_contains_v<Alternative, Variant>,
                "completion type missing from the declared alternatives");
  if constexpr (std::is_nothrow_constructible_v<Alternative, Args...>) {
    slot.emplace(std::in_place_type<Alternative>, std::forward<Args>(args)...);
  } else {
    static_assert(std::is_nothrow_constructible_v<Failure, std::exception_ptr>);
    try {
      slot.emplace(std::in_place_type<Alternative>,
                   std::forward<Args>(args)...);
    } catch (...) {
      slot.emplace(std::in_place_type<Failure>, std::current_exception());
    }
  }
}

// Adaptors that stage all three channels distinguish a value from an
// error of the same type with the wrappers used by completion_variant_t.
template <class Variant, class... Args>
void emplace_value_completion(std::optional<Variant>& slot,
                              Args&&... args) noexcept {
  emplace_completion<value_completion<decayed_tuple<Args...>>,
                     error_completion<std::exception_ptr>>(
      slot, std::forward<Args>(args)...);
}

template <class Variant, class Error>
void emplace_error_completion(std::optional<Variant>& slot,
                              Error&& error) noexcept {
  emplace_completion<error_completion<std::decay_t<Error>>,
                     error_completion<std::exception_ptr>>(
      slot, std::forward<Error>(error));
}

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_COMPLETION_STORAGE_HPP_
