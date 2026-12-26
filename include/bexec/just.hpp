/**
 * @file include/bexec/just.hpp
 * @brief Synchronous sender factories for immediate completions.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Defines just, just_error, and just_stopped senders that complete
 * synchronously with value, error, or stopped receiver signals.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_JUST_HPP_
#define BEXEC_INCLUDE_BEXEC_JUST_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/receiver.hpp>
#include <concepts>
#include <tuple>
#include <type_traits>
#include <utility>

namespace bexec {

/**
 * @brief Sender produced by just(values...).
 */
template <class... Values>
class just_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<set_value_t(Values...)>;

  template <class... Args>
    requires(sizeof...(Args) != 1 ||
             (!std::same_as<std::remove_cvref_t<Args>, just_sender> && ...)) &&
            (std::constructible_from<Values, Args> && ...)
  explicit just_sender(Args&&... values) noexcept(
      std::is_nothrow_constructible_v<std::tuple<Values...>, Args...>)
      : values_(std::forward<Args>(values)...) {}

  template <class Receiver>
  class operation {
   public:
    template <class Tuple>
      requires std::constructible_from<std::tuple<Values...>, Tuple>
    operation(Tuple&& values, Receiver receiver) noexcept(
        std::is_nothrow_constructible_v<std::tuple<Values...>, Tuple> &&
        std::is_nothrow_move_constructible_v<Receiver>)
        : values_(std::forward<Tuple>(values)),
          receiver_(std::move(receiver)) {}

    /** @brief Completes synchronously with set_value(values...). */
    void start() noexcept {
      std::apply(
          [this](auto&... values) {
            bexec::set_value(std::move(receiver_), std::move(values)...);
          },
          values_);
    }

   private:
    std::tuple<Values...> values_;
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) && noexcept(
      std::is_nothrow_move_constructible_v<std::tuple<Values...>> &&
      std::is_nothrow_move_constructible_v<Receiver>) {
    return operation<Receiver>{std::move(values_), std::move(receiver)};
  }

  template <class Receiver>
    requires((std::copy_constructible<Values> && ...))
  auto connect(Receiver receiver) const& noexcept(
      std::is_nothrow_copy_constructible_v<std::tuple<Values...>> &&
      std::is_nothrow_move_constructible_v<Receiver>) {
    return operation<Receiver>{values_, std::move(receiver)};
  }

 private:
  std::tuple<Values...> values_;
};

template <class... Values>
just_sender(Values...) -> just_sender<Values...>;

/**
 * @brief Sender produced by just_error(error).
 */
template <class Error>
class just_error_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<set_error_t(Error)>;

  template <class E>
    requires(!std::same_as<std::remove_cvref_t<E>, just_error_sender>) &&
            std::constructible_from<Error, E>
  explicit just_error_sender(E&& error) noexcept(
      std::is_nothrow_constructible_v<Error, E>)
      : error_(std::forward<E>(error)) {}

  template <class Receiver>
  class operation {
   public:
    template <class E>
      requires std::constructible_from<Error, E>
    operation(E&& error, Receiver receiver) noexcept(
        std::is_nothrow_constructible_v<Error, E> &&
        std::is_nothrow_move_constructible_v<Receiver>)
        : error_(std::forward<E>(error)), receiver_(std::move(receiver)) {}

    /** @brief Completes synchronously with set_error(error). */
    void start() noexcept {
      bexec::set_error(std::move(receiver_), std::move(error_));
    }

   private:
    Error error_;
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) && noexcept(
      std::is_nothrow_move_constructible_v<Error> &&
      std::is_nothrow_move_constructible_v<Receiver>) {
    return operation<Receiver>{std::move(error_), std::move(receiver)};
  }

  template <class Receiver>
    requires std::copy_constructible<Error>
  auto connect(Receiver receiver) const& noexcept(
      std::is_nothrow_copy_constructible_v<Error> &&
      std::is_nothrow_move_constructible_v<Receiver>) {
    return operation<Receiver>{error_, std::move(receiver)};
  }

 private:
  Error error_;
};

template <class Error>
just_error_sender(Error) -> just_error_sender<Error>;

/**
 * @brief Sender produced by just_stopped().
 */
class just_stopped_sender {
 public:
  using completion_signatures = bexec::completion_signatures<set_stopped_t()>;

  template <class Receiver>
  class operation {
   public:
    explicit operation(Receiver receiver) noexcept(
        std::is_nothrow_move_constructible_v<Receiver>)
        : receiver_(std::move(receiver)) {}

    /** @brief Completes synchronously with set_stopped(). */
    void start() noexcept { bexec::set_stopped(std::move(receiver_)); }

   private:
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) const
      noexcept(std::is_nothrow_move_constructible_v<Receiver>) {
    return operation<Receiver>{std::move(receiver)};
  }
};

/**
 * @brief Function object that creates just senders.
 */
struct just_t {
  template <class... Values>
    requires(std::constructible_from<std::decay_t<Values>, Values> && ...)
  [[nodiscard]] auto operator()(Values&&... values) const
      noexcept(std::is_nothrow_constructible_v<
               std::tuple<std::decay_t<Values>...>, Values...>) {
    return just_sender<std::decay_t<Values>...>{
        std::forward<Values>(values)...};
  }
};

/**
 * @brief Function object that creates just_error senders.
 */
struct just_error_t {
  template <class Error>
    requires std::constructible_from<std::decay_t<Error>, Error>
  [[nodiscard]] auto operator()(Error&& error) const
      noexcept(std::is_nothrow_constructible_v<std::decay_t<Error>, Error>) {
    return just_error_sender<std::decay_t<Error>>{std::forward<Error>(error)};
  }
};

/**
 * @brief Function object that creates just_stopped senders.
 */
struct just_stopped_t {
  [[nodiscard]] just_stopped_sender operator()() const noexcept { return {}; }
};

inline constexpr just_t just{};
inline constexpr just_error_t just_error{};
inline constexpr just_stopped_t just_stopped{};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_JUST_HPP_
