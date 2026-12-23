/**
 * @file include/bexec/on.hpp
 * @brief Public scheduling adaptors starts_on and on.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-19
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_ON_HPP_
#define BEXEC_INCLUDE_BEXEC_ON_HPP_

#include <bexec/completion_signatures.hpp>
#include <bexec/concepts.hpp>
#include <bexec/detail/config.hpp>
#include <bexec/detail/manual_lifetime.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/env.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/receiver.hpp>
#include <bexec/scheduler.hpp>
#include <bexec/sender.hpp>
#include <exception>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace bexec {

template <class Scheduler, class Sender>
class starts_on_sender;

namespace detail {

template <class Scheduler>
using schedule_sender_for_t =
    remove_cvref_t<decltype(bexec::schedule(std::declval<Scheduler&>()))>;

template <class Scheduler, class Env>
using scheduled_env_t = env_with_scheduler<Scheduler, remove_cvref_t<Env>>;

// The schedule sender sees the incoming environment. Only the child sees the
// target scheduler added by starts_on_child_receiver.
template <class Scheduler, class Sender, class... Env>
struct starts_on_completion_signatures {
  using schedule_sender = schedule_sender_for_t<Scheduler>;
  using child =
      sender_completion_signatures_t<Sender,
                                     scheduled_env_t<Scheduler, Env>...>;
  using schedule_errors = set_error_signatures_from_type_list_t<
      sender_error_types_t<schedule_sender, Env...>>;
  using schedule_stopped =
      maybe_type_list_t<sender_sends_stopped_v<schedule_sender, Env...>,
                        set_stopped_t()>;
  using signatures = unique_type_list_t<concat_type_lists_t<
      completion_signatures_to_type_list_t<child>, schedule_errors,
      type_list<set_error_t(std::exception_ptr)>, schedule_stopped>>;
  using type = completion_signatures_from_type_list_t<signatures>;
};

template <class Scheduler, class Sender, class... Env>
using starts_on_completion_signatures_t =
    typename starts_on_completion_signatures<Scheduler, Sender, Env...>::type;

template <class Operation, class Receiver>
class starts_on_schedule_receiver {
 public:
  using env_type = receiver_env_t<Receiver>;

  explicit starts_on_schedule_receiver(Operation& operation)
      : operation_(&operation) {}

  [[nodiscard]] env_type get_env() const
      noexcept(noexcept(bexec::get_env(std::declval<Receiver&>()))) {
    return bexec::get_env(operation_->receiver());
  }

  void set_value() noexcept { operation_->start_child(); }

  template <class Error>
  void set_error(Error&& error) noexcept {
    operation_->schedule_error(std::forward<Error>(error));
  }

  void set_stopped() noexcept { operation_->schedule_stopped(); }

 private:
  Operation* operation_;
};

template <class Operation, class Receiver, class Scheduler>
class starts_on_child_receiver {
 public:
  using env_type = scheduled_env_t<Scheduler, receiver_env_t<Receiver>>;

  explicit starts_on_child_receiver(Operation& operation)
      : operation_(&operation) {}

  [[nodiscard]] env_type get_env() const noexcept {
    return env_type{operation_->scheduler(),
                    bexec::get_env(operation_->receiver())};
  }

  template <class... Args>
  void set_value(Args&&... args) noexcept {
    bexec::set_value(std::move(operation_->receiver()),
                     std::forward<Args>(args)...);
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    bexec::set_error(std::move(operation_->receiver()),
                     std::forward<Error>(error));
  }

  void set_stopped() noexcept {
    bexec::set_stopped(std::move(operation_->receiver()));
  }

 private:
  Operation* operation_;
};

template <class Receiver>
using receiver_scheduler_t = remove_cvref_t<decltype(bexec::get_scheduler(
    bexec::get_env(std::declval<Receiver&>())))>;

template <class Scheduler, class Sender, class... Env>
struct on_completion_signatures {
  // on_child_receiver also supplies the target scheduler to the entire
  // starts_on operation, including its schedule sender.
  using source_completions =
      starts_on_completion_signatures_t<Scheduler, Sender,
                                        scheduled_env_t<Scheduler, Env>...>;
  // starts_on forwards references. on moves its own payload into the
  // downstream call, which can select a different overload.
  using signatures = unique_type_list_t<concat_type_lists_t<
      stored_signature_list_t<source_completions>,
      type_list<set_error_t(std::exception_ptr), set_stopped_t()>>>;
  using type = completion_signatures_from_type_list_t<signatures>;
};

template <class Scheduler, class Sender, class... Env>
using on_completion_signatures_t =
    typename on_completion_signatures<Scheduler, Sender, Env...>::type;

template <class Operation, class Receiver, class Scheduler>
class on_child_receiver {
 public:
  using env_type = scheduled_env_t<Scheduler, receiver_env_t<Receiver>>;

  explicit on_child_receiver(Operation& operation) : operation_(&operation) {}

  [[nodiscard]] env_type get_env() const noexcept {
    return env_type{operation_->target_scheduler(),
                    bexec::get_env(operation_->receiver())};
  }

  template <class... Args>
  void set_value(Args&&... args) noexcept {
    operation_->store_value(std::forward<Args>(args)...);
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    operation_->store_error(std::forward<Error>(error));
  }

  void set_stopped() noexcept { operation_->store_stopped(); }

 private:
  Operation* operation_;
};

template <class Operation, class Receiver>
class on_final_receiver {
 public:
  using env_type = receiver_env_t<Receiver>;

  explicit on_final_receiver(Operation& operation) : operation_(&operation) {}

  [[nodiscard]] env_type get_env() const
      noexcept(noexcept(bexec::get_env(std::declval<Receiver&>()))) {
    return bexec::get_env(operation_->receiver());
  }

  void set_value() noexcept { operation_->deliver_stored(); }

  template <class Error>
  void set_error(Error&& error) noexcept {
    bexec::set_error(std::move(operation_->receiver()),
                     std::forward<Error>(error));
  }

  void set_stopped() noexcept {
    bexec::set_stopped(std::move(operation_->receiver()));
  }

 private:
  Operation* operation_;
};

}  // namespace detail

template <class Scheduler, class Sender>
class starts_on_sender {
 public:
  using completion_signatures =
      detail::starts_on_completion_signatures_t<Scheduler, Sender>;

  template <class Self, class Env>
  [[nodiscard]] static consteval auto get_completion_signatures() {
    return detail::starts_on_completion_signatures_t<Scheduler, Sender, Env>{};
  }

  template <class SchedulerArg, class SenderArg>
    requires std::constructible_from<Scheduler, SchedulerArg> &&
                 std::constructible_from<Sender, SenderArg>
  starts_on_sender(SchedulerArg&& scheduler, SenderArg&& sender)
      : scheduler_(std::forward<SchedulerArg>(scheduler)),
        sender_(std::forward<SenderArg>(sender)) {}

  template <class Receiver>
  class operation {
   public:
    using operation_type = operation;
    using schedule_sender_type = detail::schedule_sender_for_t<Scheduler>;
    using schedule_receiver_type =
        detail::starts_on_schedule_receiver<operation_type, Receiver>;
    using schedule_operation_type =
        decltype(bexec::connect(std::declval<schedule_sender_type>(),
                                std::declval<schedule_receiver_type>()));
    using child_receiver_type =
        detail::starts_on_child_receiver<operation_type, Receiver, Scheduler>;
    using child_operation_type = decltype(bexec::connect(
        std::declval<Sender>(), std::declval<child_receiver_type>()));

    operation(Scheduler scheduler, Sender sender, Receiver receiver)
        : scheduler_(std::move(scheduler)),
          sender_(std::move(sender)),
          receiver_(std::move(receiver)) {}

    operation(const operation&) = delete;
    operation& operator=(const operation&) = delete;
    operation(operation&&) = delete;
    operation& operator=(operation&&) = delete;

    Receiver& receiver() noexcept { return receiver_; }
    Scheduler scheduler() const { return scheduler_; }

    void start() noexcept { start_schedule(); }

    void start_schedule() noexcept {
      if constexpr (noexcept(bexec::connect(
                        bexec::schedule(scheduler_),
                        std::declval<schedule_receiver_type>()))) {
        schedule_operation_.emplace_from([this]() -> schedule_operation_type {
          return bexec::connect(bexec::schedule(scheduler_),
                                schedule_receiver_type{*this});
        });
        bexec::start(*schedule_operation_);
      } else {
        try {
          schedule_operation_.emplace_from([this]() -> schedule_operation_type {
            return bexec::connect(bexec::schedule(scheduler_),
                                  schedule_receiver_type{*this});
          });
          bexec::start(*schedule_operation_);
        } catch (...) {
          bexec::set_error(std::move(receiver_), std::current_exception());
        }
      }
    }

    void start_child() noexcept {
      if constexpr (noexcept(
                        bexec::connect(std::declval<Sender>(),
                                       std::declval<child_receiver_type>()))) {
        child_operation_.emplace_from([this]() -> child_operation_type {
          return bexec::connect(std::move(sender_), child_receiver_type{*this});
        });
        bexec::start(*child_operation_);
      } else {
        try {
          child_operation_.emplace_from([this]() -> child_operation_type {
            return bexec::connect(std::move(sender_),
                                  child_receiver_type{*this});
          });
          bexec::start(*child_operation_);
        } catch (...) {
          bexec::set_error(std::move(receiver_), std::current_exception());
        }
      }
    }

    template <class Error>
    void schedule_error(Error&& error) noexcept {
      bexec::set_error(std::move(receiver_), std::forward<Error>(error));
    }

    void schedule_stopped() noexcept {
      bexec::set_stopped(std::move(receiver_));
    }

   private:
    Scheduler scheduler_;
    Sender sender_;
    Receiver receiver_;
    detail::manual_lifetime<schedule_operation_type> schedule_operation_;
    detail::manual_lifetime<child_operation_type> child_operation_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) && {
    return operation<Receiver>{std::move(scheduler_), std::move(sender_),
                               std::move(receiver)};
  }

  template <class Receiver>
    requires std::copy_constructible<Sender>
  auto connect(Receiver receiver) const& {
    return operation<Receiver>{scheduler_, sender_, std::move(receiver)};
  }

 private:
  Scheduler scheduler_;
  Sender sender_;
};

template <class Scheduler, class Sender>
class on_sender {
 public:
  using completion_signatures =
      detail::on_completion_signatures_t<Scheduler, Sender>;

  template <class Self, class Env>
  [[nodiscard]] static consteval auto get_completion_signatures() {
    return detail::on_completion_signatures_t<Scheduler, Sender, Env>{};
  }

  template <class SchedulerArg, class SenderArg>
    requires std::constructible_from<Scheduler, SchedulerArg> &&
                 std::constructible_from<Sender, SenderArg>
  on_sender(SchedulerArg&& scheduler, SenderArg&& sender)
      : scheduler_(std::forward<SchedulerArg>(scheduler)),
        sender_(std::forward<SenderArg>(sender)) {}

  template <class Receiver>
  class operation {
   public:
    using operation_type = operation;
    using final_scheduler_type = detail::receiver_scheduler_t<Receiver>;
    using source_sender_type = starts_on_sender<Scheduler, Sender>;
    using source_receiver_type =
        detail::on_child_receiver<operation_type, Receiver, Scheduler>;
    using source_operation_type =
        decltype(bexec::connect(std::declval<source_sender_type>(),
                                std::declval<source_receiver_type>()));
    using final_schedule_sender_type =
        detail::schedule_sender_for_t<final_scheduler_type>;
    using final_receiver_type =
        detail::on_final_receiver<operation_type, Receiver>;
    using final_operation_type =
        decltype(bexec::connect(std::declval<final_schedule_sender_type>(),
                                std::declval<final_receiver_type>()));
    using source_completions = bexec::completion_signatures_of_t<
        source_sender_type, typename source_receiver_type::env_type>;
    using completion_variant = detail::completion_variant_t<source_completions>;

    operation(Scheduler scheduler, Sender sender, Receiver receiver)
        : target_scheduler_(std::move(scheduler)),
          final_scheduler_(bexec::get_scheduler(bexec::get_env(receiver))),
          sender_(std::move(sender)),
          receiver_(std::move(receiver)) {}

    operation(const operation&) = delete;
    operation& operator=(const operation&) = delete;
    operation(operation&&) = delete;
    operation& operator=(operation&&) = delete;

    Receiver& receiver() noexcept { return receiver_; }
    Scheduler target_scheduler() const { return target_scheduler_; }

    void start() noexcept { start_source(); }

    void start_source() noexcept {
      if constexpr (noexcept(
                        bexec::connect(std::declval<source_sender_type>(),
                                       std::declval<source_receiver_type>()))) {
        source_operation_.emplace_from([this]() -> source_operation_type {
          return bexec::connect(
              source_sender_type{target_scheduler_, std::move(sender_)},
              source_receiver_type{*this});
        });
        bexec::start(*source_operation_);
      } else {
        try {
          source_operation_.emplace_from([this]() -> source_operation_type {
            return bexec::connect(
                source_sender_type{target_scheduler_, std::move(sender_)},
                source_receiver_type{*this});
          });
          bexec::start(*source_operation_);
        } catch (...) {
          store_error(std::current_exception());
        }
      }
    }

    template <class... Args>
    void store_value(Args&&... args) noexcept {
      using tuple_type = detail::decayed_tuple<Args...>;
      // The completion wrapper also moves the materialized tuple.
      if constexpr (std::is_nothrow_constructible_v<tuple_type, Args...> &&
                    std::is_nothrow_move_constructible_v<tuple_type>) {
        stored_.emplace(
            std::in_place_type<detail::value_completion<tuple_type>>,
            tuple_type{std::forward<Args>(args)...});
      } else {
        try {
          stored_.emplace(
              std::in_place_type<detail::value_completion<tuple_type>>,
              tuple_type{std::forward<Args>(args)...});
        } catch (...) {
          stored_.emplace(
              std::in_place_type<detail::error_completion<std::exception_ptr>>,
              std::current_exception());
        }
      }
      start_final();
    }

    template <class Error>
    void store_error(Error&& error) noexcept {
      using error_type = std::decay_t<Error>;
      if constexpr (std::is_nothrow_constructible_v<error_type, Error> &&
                    std::is_nothrow_move_constructible_v<error_type>) {
        stored_.emplace(
            std::in_place_type<detail::error_completion<error_type>>,
            std::forward<Error>(error));
      } else {
        try {
          stored_.emplace(
              std::in_place_type<detail::error_completion<error_type>>,
              std::forward<Error>(error));
        } catch (...) {
          stored_.emplace(
              std::in_place_type<detail::error_completion<std::exception_ptr>>,
              std::current_exception());
        }
      }
      start_final();
    }

    void store_stopped() noexcept {
      stored_.emplace(std::in_place_type<detail::stopped_completion>);
      start_final();
    }

    void start_final() noexcept {
      if constexpr (noexcept(
                        bexec::connect(bexec::schedule(final_scheduler_),
                                       std::declval<final_receiver_type>()))) {
        final_operation_.emplace_from([this]() -> final_operation_type {
          return bexec::connect(bexec::schedule(final_scheduler_),
                                final_receiver_type{*this});
        });
        bexec::start(*final_operation_);
      } else {
        try {
          final_operation_.emplace_from([this]() -> final_operation_type {
            return bexec::connect(bexec::schedule(final_scheduler_),
                                  final_receiver_type{*this});
          });
          bexec::start(*final_operation_);
        } catch (...) {
          bexec::set_error(std::move(receiver_), std::current_exception());
        }
      }
    }

    void deliver_stored() noexcept {
      std::visit(
          [this](auto& completion) noexcept { this->deliver_one(completion); },
          *stored_);
    }

    template <class Tuple>
    void deliver_one(detail::value_completion<Tuple>& completion) noexcept {
      std::apply(
          [this](auto&&... args) noexcept {
            bexec::set_value(std::move(receiver_),
                             std::forward<decltype(args)>(args)...);
          },
          std::move(completion.values));
    }

    template <class Error>
    void deliver_one(detail::error_completion<Error>& completion) noexcept {
      bexec::set_error(std::move(receiver_), std::move(completion.error));
    }

    void deliver_one(detail::stopped_completion&) noexcept {
      bexec::set_stopped(std::move(receiver_));
    }

   private:
    Scheduler target_scheduler_;
    final_scheduler_type final_scheduler_;
    Sender sender_;
    Receiver receiver_;
    std::optional<completion_variant> stored_;
    detail::manual_lifetime<source_operation_type> source_operation_;
    detail::manual_lifetime<final_operation_type> final_operation_;
  };

  template <class Receiver>
    requires requires(Receiver& receiver) {
      bexec::get_scheduler(bexec::get_env(receiver));
    }
  auto connect(Receiver receiver) && {
    return operation<Receiver>{std::move(scheduler_), std::move(sender_),
                               std::move(receiver)};
  }

  template <class Receiver>
    requires std::copy_constructible<Sender> && requires(Receiver& receiver) {
      bexec::get_scheduler(bexec::get_env(receiver));
    }
  auto connect(Receiver receiver) const& {
    return operation<Receiver>{scheduler_, sender_, std::move(receiver)};
  }

 private:
  Scheduler scheduler_;
  Sender sender_;
};

/**
 * @brief Function object that creates starts_on(scheduler, sender).
 */
struct starts_on_t {
  template <scheduler Scheduler, sender Sender>
    requires std::constructible_from<detail::remove_cvref_t<Scheduler>,
                                     Scheduler> &&
             std::constructible_from<detail::remove_cvref_t<Sender>, Sender>
  [[nodiscard]] auto operator()(Scheduler&& scheduler, Sender&& sender) const {
    return starts_on_sender<detail::remove_cvref_t<Scheduler>,
                            detail::remove_cvref_t<Sender>>{
        std::forward<Scheduler>(scheduler), std::forward<Sender>(sender)};
  }
};

/**
 * @brief Function object that creates on(scheduler, sender).
 */
struct on_t {
  template <scheduler Scheduler, sender Sender>
    requires std::constructible_from<detail::remove_cvref_t<Scheduler>,
                                     Scheduler> &&
             std::constructible_from<detail::remove_cvref_t<Sender>, Sender>
  [[nodiscard]] auto operator()(Scheduler&& scheduler, Sender&& sender) const {
    return on_sender<detail::remove_cvref_t<Scheduler>,
                     detail::remove_cvref_t<Sender>>{
        std::forward<Scheduler>(scheduler), std::forward<Sender>(sender)};
  }
};

inline constexpr starts_on_t starts_on{};
inline constexpr on_t on{};

}  // namespace bexec
#endif  // BEXEC_INCLUDE_BEXEC_ON_HPP_
