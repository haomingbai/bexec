/**
 * @file include/bexec/detail/associate.hpp
 * @brief Implementation of the scope association sender.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-07-22
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_ASSOCIATE_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_ASSOCIATE_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/detail/manual_lifetime.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <type_traits>
#include <utility>

namespace bexec::detail {

template <class Token, class Sender>
auto wrap_scope_sender(const Token& token, Sender&& sender) noexcept(
    noexcept(token.wrap(std::forward<Sender>(sender))))
    -> decltype(token.wrap(std::forward<Sender>(sender))) {
  return token.wrap(std::forward<Sender>(sender));
}

template <class Completions>
struct associated_completion_signatures;

template <class... Signatures>
struct associated_completion_signatures<completion_signatures<Signatures...>> {
  using type = completion_signatures_from_type_list_t<
      unique_type_list_t<concat_type_lists_t<type_list<Signatures...>,
                                             type_list<set_stopped_t()>>>>;
};

template <class Completions>
using associated_completion_signatures_t =
    typename associated_completion_signatures<Completions>::type;

template <class Token, class Sender>
class associate_data {
 public:
  using wrapped_sender_type = std::remove_cvref_t<decltype(wrap_scope_sender(
      std::declval<const Token&>(), std::declval<Sender>()))>;
  using association_type =
      std::remove_cvref_t<decltype(std::declval<Token&>().try_associate())>;

  associate_data(Token token, Sender&& sender) {
    sender_.emplace_from([&]() -> wrapped_sender_type {
      return wrap_scope_sender(token, std::forward<Sender>(sender));
    });
    association_ = token.try_associate();
    if (!association_) {
      sender_.reset();
    }
  }

  associate_data(const associate_data& other)
    requires std::copy_constructible<wrapped_sender_type>
      : association_(other.association_.try_associate()) {
    if (association_) {
      sender_.emplace(*other.sender_);
    }
  }

  associate_data& operator=(const associate_data&) = delete;

  associate_data(associate_data&& other) noexcept(
      std::is_nothrow_move_constructible_v<wrapped_sender_type>)
      : association_{} {
    if (other.sender_.has_value()) {
      sender_.emplace(std::move(*other.sender_));
    }
    association_ = std::move(other.association_);
    other.sender_.reset();
  }

  associate_data& operator=(associate_data&&) = delete;

  [[nodiscard]] bool has_sender() const noexcept { return sender_.has_value(); }

  [[nodiscard]] association_type release_association() noexcept {
    return std::move(association_);
  }

  [[nodiscard]] wrapped_sender_type&& release_sender() noexcept {
    return std::move(*sender_);
  }

  void reset_sender() noexcept { sender_.reset(); }

 private:
  association_type association_{};
  manual_lifetime<wrapped_sender_type> sender_;
};

template <class Token, class Sender>
class associated_sender {
 public:
  using data_type = associate_data<Token, Sender>;
  using wrapped_sender_type = typename data_type::wrapped_sender_type;
  using completion_signatures = associated_completion_signatures_t<
      bexec::completion_signatures_of_t<wrapped_sender_type>>;

  template <class Self, class Env>
  [[nodiscard]] static consteval auto get_completion_signatures() {
    if constexpr (sender_in<wrapped_sender_type, Env>) {
      return associated_completion_signatures_t<
          bexec::completion_signatures_of_t<wrapped_sender_type, Env>>{};
    }
  }

  associated_sender(Token token, Sender&& sender)
      : data_(std::move(token), std::forward<Sender>(sender)) {}

  associated_sender(const associated_sender&)
    requires std::copy_constructible<data_type>
  = default;

  associated_sender& operator=(const associated_sender&) = delete;
  associated_sender(associated_sender&&) = default;
  associated_sender& operator=(associated_sender&&) = delete;

  template <class Receiver>
  class operation {
   private:
    using child_receiver = receiver_ref<Receiver>;
    using child_operation_type = decltype(bexec::connect(
        std::declval<wrapped_sender_type>(), std::declval<child_receiver>()));

   public:
    operation(data_type&& data, Receiver&& receiver)
        : receiver_(std::move(receiver)) {
      if (!data.has_sender()) return;
      association_ = data.release_association();
      // Connect the stored sender directly. Even when connect throws, drop
      // it before unwinding the association and allowing a join to finish.
      struct consume_sender {
        data_type& data;
        ~consume_sender() { data.reset_sender(); }
      } consume{data};
      child_.emplace_from([this, &data]() -> child_operation_type {
        return bexec::connect(data.release_sender(), child_receiver{receiver_});
      });
    }

    operation(const operation&) = delete;
    operation& operator=(const operation&) = delete;
    operation(operation&&) = delete;
    operation& operator=(operation&&) = delete;

    void start() noexcept {
      if (child_.has_value()) {
        bexec::start(*child_);
      } else {
        bexec::set_stopped(std::move(receiver_));
      }
    }

   private:
    typename data_type::association_type association_;
    Receiver receiver_;
    manual_lifetime<child_operation_type> child_;
  };

  template <class Receiver>
    requires sender_to<wrapped_sender_type, receiver_ref<Receiver>>
  auto connect(Receiver receiver) && {
    return operation<Receiver>{std::move(data_), std::move(receiver)};
  }

  template <class Receiver>
    requires std::copy_constructible<data_type> &&
             sender_to<wrapped_sender_type, receiver_ref<Receiver>>
  auto connect(Receiver receiver) const& {
    return operation<Receiver>{data_type{data_}, std::move(receiver)};
  }

 private:
  data_type data_;
};

template <class Token, class Sender>
auto make_associated_sender(Token token, Sender&& sender) {
  return associated_sender<Token, Sender>{std::move(token),
                                          std::forward<Sender>(sender)};
}

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_ASSOCIATE_HPP_
