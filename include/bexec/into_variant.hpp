/**
 * @file include/bexec/into_variant.hpp
 * @brief Public into_variant sender adaptor.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-19
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_INTO_VARIANT_HPP_
#define BEXEC_INCLUDE_BEXEC_INTO_VARIANT_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <exception>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace bexec {

namespace detail {

template <class Sender, class... Env>
using into_variant_value_variant_t =
    variant_from_type_list_t<sender_unique_value_tuple_list_t<Sender, Env...>>;

template <class Sender, class... Env>
using into_variant_value_signature_list_t =
    maybe_type_list_t<(sender_value_completion_count_v<Sender, Env...> != 0),
                      set_value_t(
                          into_variant_value_variant_t<Sender, Env...>)>;

template <class Sender, class... Env>
struct into_variant_completion_signatures {
  using value_variant = into_variant_value_variant_t<Sender, Env...>;
  using values = into_variant_value_signature_list_t<Sender, Env...>;
  static constexpr bool values_nothrow = all_values_nothrow_store_v<
      sender_completion_signatures_t<Sender, Env...>>;
  using errors = set_error_signatures_from_type_list_t<
      unique_type_list_t<concat_type_lists_t<
          sender_error_types_t<Sender, Env...>,
          maybe_type_list_t<!values_nothrow, std::exception_ptr>>>>;
  using stopped = std::conditional_t<sender_sends_stopped_v<Sender, Env...>,
                                     type_list<set_stopped_t()>, type_list<>>;
  using signatures =
      unique_type_list_t<concat_type_lists_t<values, errors, stopped>>;
  using type = completion_signatures_from_type_list_t<signatures>;
};

template <class Sender, class... Env>
using into_variant_completion_signatures_t =
    typename into_variant_completion_signatures<Sender, Env...>::type;

template <class Receiver, class ValueVariant>
class into_variant_receiver {
 public:
  explicit into_variant_receiver(Receiver&& receiver) noexcept(
      std::is_nothrow_move_constructible_v<Receiver>)
      : receiver_(std::move(receiver)) {}

  [[nodiscard]] auto get_env() const
      noexcept(noexcept(bexec::get_env(receiver_))) {
    return bexec::get_env(receiver_);
  }

  template <class... Args>
  void set_value(Args&&... args) noexcept {
    using tuple_type = decayed_tuple<Args...>;
    const auto deliver = [&] {
      bexec::set_value(std::move(receiver_),
                       ValueVariant{std::in_place_type<tuple_type>,
                                    std::forward<Args>(args)...});
    };
    // In-place construction can only throw when the tuple constructor does.
    if constexpr (std::is_nothrow_constructible_v<tuple_type, Args...>) {
      deliver();
    } else {
      try {
        deliver();
      } catch (...) {
        bexec::set_error(std::move(receiver_), std::current_exception());
      }
    }
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    bexec::set_error(std::move(receiver_), std::forward<Error>(error));
  }

  void set_stopped() noexcept { bexec::set_stopped(std::move(receiver_)); }

 private:
  Receiver receiver_;
};

}  // namespace detail

template <class Sender>
class into_variant_sender {
  // Use the upstream's actual value alternatives for both connect overloads.
  // A stale variant can silently convert a new alternative to an existing one.
  template <class Receiver, class Upstream = Sender>
  using wrapped_receiver = detail::into_variant_receiver<
      Receiver, detail::into_variant_value_variant_t<
                    Upstream, detail::receiver_env_t<Receiver>>>;

 public:
  using completion_signatures =
      detail::into_variant_completion_signatures_t<Sender>;
  using value_variant = detail::into_variant_value_variant_t<Sender>;

  template <class Self, class Env>
  [[nodiscard]] static consteval auto get_completion_signatures() {
    using upstream = detail::adaptor_upstream_t<Self, Sender>;
    if constexpr (sender_in<upstream, Env>) {
      return detail::into_variant_completion_signatures_t<upstream, Env>{};
    }
  }

  template <class SenderArg>
    requires std::constructible_from<Sender, SenderArg>
  explicit into_variant_sender(SenderArg&& sender)
      : sender_(std::forward<SenderArg>(sender)) {}

  template <class Receiver>
    requires sender_in<Sender, detail::receiver_env_t<Receiver>> &&
             std::invocable<connect_t, Sender, wrapped_receiver<Receiver>>
  auto connect(Receiver receiver) && noexcept(noexcept(bexec::connect(
      std::move(sender_), wrapped_receiver<Receiver>{std::move(receiver)}))) {
    return bexec::connect(std::move(sender_),
                          wrapped_receiver<Receiver>{std::move(receiver)});
  }

  template <class Receiver>
    requires std::copy_constructible<Sender> &&
             sender_in<const Sender&, detail::receiver_env_t<Receiver>> &&
             std::invocable<connect_t, const Sender&,
                            wrapped_receiver<Receiver, const Sender&>>
  auto connect(Receiver receiver) const& noexcept(noexcept(bexec::connect(
      sender_,
      wrapped_receiver<Receiver, const Sender&>{std::move(receiver)}))) {
    return bexec::connect(sender_, wrapped_receiver<Receiver, const Sender&>{
                                       std::move(receiver)});
  }

 private:
  Sender sender_;
};

struct into_variant_closure {
  template <sender Sender>
    requires(detail::sender_value_completion_count_v<
                 std::remove_cvref_t<Sender>> != 0U) &&
            std::constructible_from<std::remove_cvref_t<Sender>, Sender>
  [[nodiscard]] auto operator()(Sender&& sender) const {
    return into_variant_sender<std::remove_cvref_t<Sender>>{
        std::forward<Sender>(sender)};
  }
};

template <sender Sender>
  requires(detail::sender_value_completion_count_v<
               std::remove_cvref_t<Sender>> != 0U) &&
          std::constructible_from<std::remove_cvref_t<Sender>, Sender>
[[nodiscard]] auto operator|(Sender&& sender, into_variant_closure closure) {
  return closure(std::forward<Sender>(sender));
}

/**
 * @brief Function object that creates or applies into_variant adaptors.
 */
struct into_variant_t {
  [[nodiscard]] into_variant_closure operator()() const { return {}; }

  template <sender Sender>
    requires(detail::sender_value_completion_count_v<
                 std::remove_cvref_t<Sender>> != 0U) &&
            std::constructible_from<std::remove_cvref_t<Sender>, Sender>
  [[nodiscard]] auto operator()(Sender&& sender) const {
    return into_variant_closure{}(std::forward<Sender>(sender));
  }
};

inline constexpr into_variant_t into_variant{};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_INTO_VARIANT_HPP_
