/**
 * @file include/bexec/detail/child_setup.hpp
 * @brief Checks creation and connection of a child sender.
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_CHILD_SETUP_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_CHILD_SETUP_HPP_

#include <bexec/env.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <exception>
#include <functional>
#include <type_traits>
#include <utility>

namespace bexec::detail {

// Metadata is queried before the receiver is known. Wrap this receiver
// as for a real connection to expose the requested environment.
template <class Env = empty_env>
struct metadata_receiver {
  // A virtual operation may emit these calls even during a type query.
  // No instance exists, and Env need not be default constructible.
  metadata_receiver() = delete;
  [[noreturn]] Env get_env() const noexcept { std::terminate(); }
  template <class... Args>
  [[noreturn]] void set_value(Args&&...) noexcept {
    std::terminate();
  }
  template <class Error>
  [[noreturn]] void set_error(Error&&) noexcept {
    std::terminate();
  }
  [[noreturn]] void set_stopped() noexcept { std::terminate(); }
};

// Only inspect connect in an explicit environment. Instantiating a
// scheduler-dependent child with a default environment can be ill-formed.
// Metadata-only senders have no connection to inspect.
template <class Sender, class ChildReceiver, class... Env>
concept throwing_child_connect =
    (sizeof...(Env) != 0) && std::invocable<connect_t, Sender, ChildReceiver> &&
    !std::is_nothrow_invocable_v<connect_t, Sender, ChildReceiver>;

template <class Fn, class ChildReceiver, class... Args>
concept nothrow_child_setup = requires {
  {
    bexec::connect(std::invoke(std::declval<Fn&>(), std::declval<Args>()...),
                   std::declval<ChildReceiver>())
  } noexcept;
};

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_CHILD_SETUP_HPP_
