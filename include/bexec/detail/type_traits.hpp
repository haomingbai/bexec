/**
 * @file include/bexec/detail/type_traits.hpp
 * @brief Internal template utilities for sender/adaptor metadata.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Provides variant membership checks, signature gathering
 * helpers and shared type-list utilities for algorithms.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_TYPE_TRAITS_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_TYPE_TRAITS_HPP_

#include <bexec/completion_signatures.hpp>
#include <concepts>
#include <exception>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace bexec::detail {

// Adaptors with connect() && and connect() const& move their upstream only
// for a non-const rvalue. The selected overload can change its signatures.
template <class Self, class Sender>
using adaptor_upstream_t =
    std::conditional_t<std::is_lvalue_reference_v<Self> ||
                           std::is_const_v<std::remove_reference_t<Self>>,
                       const Sender&, Sender>;

template <class... Ts>
using decayed_tuple = std::tuple<std::decay_t<Ts>...>;

template <bool Include, class... Ts>
struct maybe_type_list {
  using type = type_list<>;
};

template <class... Ts>
struct maybe_type_list<true, Ts...> {
  using type = type_list<Ts...>;
};

template <bool Include, class... Ts>
using maybe_type_list_t = typename maybe_type_list<Include, Ts...>::type;

template <class T, class Variant>
struct variant_contains;

template <class T, class... Ts>
struct variant_contains<T, std::variant<Ts...>>
    : std::bool_constant<(std::same_as<T, Ts> || ...)> {};

template <class T, class Variant>
inline constexpr bool variant_contains_v = variant_contains<T, Variant>::value;

template <class Sender, class... Env>
struct sender_completion_signatures {
  using type = bexec::completion_signatures_of_t<Sender, Env...>;
};

template <class Sender, class... Env>
using sender_completion_signatures_t =
    typename sender_completion_signatures<Sender, Env...>::type;

template <class Sender, class... Env>
using sender_error_types_t =
    gather_signatures_t<set_error_t,
                        sender_completion_signatures_t<Sender, Env...>,
                        bexec::single_type, type_list>;

template <class Sender, class... Env>
inline constexpr bool sender_sends_stopped_v =
    (sender_completion_signatures_t<Sender, Env...>::template count_of<
         set_stopped_t>() != 0);

// An error may be borrowed for the duration of set_error. Storage must own
// the payload and coalesce references to the same object type.
template <class Sender, class... Env>
using sender_stored_error_types_t =
    gather_signatures_t<set_error_t,
                        sender_completion_signatures_t<Sender, Env...>,
                        std::decay_t, type_list>;

template <class Sender, class... Env>
using sender_errors_with_exception_t = unique_type_list_t<
    concat_type_lists_t<sender_stored_error_types_t<Sender, Env...>,
                        type_list<std::exception_ptr>>>;

template <class Signature>
struct decayed_completion_signature;

template <class Tag, class... Args>
struct decayed_completion_signature<Tag(Args...)> {
  using type = Tag(std::decay_t<Args>...);
};

template <class Signature>
using decayed_completion_signature_t =
    typename decayed_completion_signature<Signature>::type;

template <class Completions>
struct stored_signature_list;

template <class... Signatures>
struct stored_signature_list<completion_signatures<Signatures...>> {
  using type = type_list<decayed_completion_signature_t<Signatures>...>;
};

template <class Completions>
using stored_signature_list_t =
    typename stored_signature_list<Completions>::type;

template <class Signature>
struct value_tuple_for_signature {
  using type = type_list<>;
};

template <class... Args>
struct value_tuple_for_signature<set_value_t(Args...)> {
  using type = type_list<decayed_tuple<Args...>>;
};

template <class Completions>
struct value_tuple_list;

template <class... Signatures>
struct value_tuple_list<completion_signatures<Signatures...>> {
  using type = concat_type_lists_t<
      typename value_tuple_for_signature<Signatures>::type...>;
};

template <class Completions>
using value_tuple_list_t = typename value_tuple_list<Completions>::type;

template <class Sender, class... Env>
using sender_value_tuple_list_t =
    value_tuple_list_t<sender_completion_signatures_t<Sender, Env...>>;

template <class Sender, class... Env>
using sender_unique_value_tuple_list_t =
    unique_type_list_t<sender_value_tuple_list_t<Sender, Env...>>;

template <class List>
struct type_list_size;

template <class... Ts>
struct type_list_size<type_list<Ts...>>
    : std::integral_constant<std::size_t, sizeof...(Ts)> {};

template <class List>
inline constexpr std::size_t type_list_size_v = type_list_size<List>::value;

template <class List>
struct first_type_in_type_list;

template <class T, class... Rest>
struct first_type_in_type_list<type_list<T, Rest...>> {
  using type = T;
};

template <class List>
using first_type_in_type_list_t = typename first_type_in_type_list<List>::type;

template <class Sender, class... Env>
inline constexpr std::size_t sender_value_completion_count_v =
    type_list_size_v<sender_value_tuple_list_t<Sender, Env...>>;

template <class Sender, class... Env>
inline constexpr bool sender_has_single_value_completion_v =
    (sender_value_completion_count_v<Sender, Env...> == 1U);

template <class Sender, class... Env>
using sender_single_value_tuple_t =
    first_type_in_type_list_t<sender_value_tuple_list_t<Sender, Env...>>;

template <class Tuple>
struct set_value_signature_from_tuple;

template <class... Args>
struct set_value_signature_from_tuple<std::tuple<Args...>> {
  using type = set_value_t(Args...);
};

template <class Tuple>
using set_value_signature_from_tuple_t =
    typename set_value_signature_from_tuple<Tuple>::type;

template <class List>
struct set_value_signatures_from_tuple_list;

template <class... Tuples>
struct set_value_signatures_from_tuple_list<type_list<Tuples...>> {
  using type = type_list<set_value_signature_from_tuple_t<Tuples>...>;
};

template <class List>
using set_value_signatures_from_tuple_list_t =
    typename set_value_signatures_from_tuple_list<List>::type;

template <class ErrorList>
struct set_error_signatures_from_type_list;

template <class... Errors>
struct set_error_signatures_from_type_list<type_list<Errors...>> {
  using type = type_list<set_error_t(Errors)...>;
};

template <class ErrorList>
using set_error_signatures_from_type_list_t =
    typename set_error_signatures_from_type_list<ErrorList>::type;

// ---------------------------------------------------------------------------
// Compile-time noexcept extraction helpers.
//
// These mirror the runtime `if constexpr` fast paths: when every value/error
// completion can be stored without throwing, and every user callable on the
// path is nothrow-invocable, an adaptor's completion_signatures need not
// declare set_error_t(std::exception_ptr). Non-matching signatures are treated
// as nothrow so an empty category (e.g. no error completions) folds to true.
// ---------------------------------------------------------------------------

// Whether the arguments of one value completion nothrow-construct the stored
// decayed tuple (the runtime store_value fast-path condition).
template <class Signature>
struct value_signature_nothrow_store : std::true_type {};

template <class... Args>
struct value_signature_nothrow_store<set_value_t(Args...)>
    : std::is_nothrow_constructible<decayed_tuple<Args...>, Args...> {};

// Whether the error type of one error completion nothrow-constructs its stored
// decayed form (the runtime store_error fast-path condition).
template <class Signature>
struct error_signature_nothrow_store : std::true_type {};

template <class Error>
struct error_signature_nothrow_store<set_error_t(Error)>
    : std::is_nothrow_constructible<std::decay_t<Error>, Error> {};

template <class Completions>
struct all_values_nothrow_store;

template <class... Signatures>
struct all_values_nothrow_store<completion_signatures<Signatures...>>
    : std::bool_constant<(value_signature_nothrow_store<Signatures>::value &&
                          ...)> {};

template <class Completions>
inline constexpr bool all_values_nothrow_store_v =
    all_values_nothrow_store<Completions>::value;

template <class Completions>
struct all_errors_nothrow_store;

template <class... Signatures>
struct all_errors_nothrow_store<completion_signatures<Signatures...>>
    : std::bool_constant<(error_signature_nothrow_store<Signatures>::value &&
                          ...)> {};

template <class Completions>
inline constexpr bool all_errors_nothrow_store_v =
    all_errors_nothrow_store<Completions>::value;

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_TYPE_TRAITS_HPP_
