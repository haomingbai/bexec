/**
 * @file include/bexec/detail/schedule.hpp
 * @brief Shared scheduling step for starts_on, on and deferred scope joins.
 * @author Haoming Bai <haomingbai@hotmail.com>
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_SCHEDULE_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_SCHEDULE_HPP_

#include <bexec/detail/manual_lifetime.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/query.hpp>
#include <bexec/receiver.hpp>
#include <bexec/scheduler.hpp>
#include <bexec/sender.hpp>
#include <concepts>
#include <exception>
#include <system_error>
#include <tuple>
#include <utility>

namespace bexec::detail {

template <class Scheduler>
using schedule_sender_for_t =
    decltype(bexec::schedule(std::declval<Scheduler&>()));

// Each step uses a small receiver pointing back to its parent operation.
// Keep a copy for setup failure: the sender may move its receiver before
// connect() throws. The step's own set_error decides where to deliver it.
template <class Operation, class StepReceiver, class MakeSender>
void connect_and_start(manual_lifetime<Operation>& slot, StepReceiver out,
                       MakeSender make_sender) noexcept {
  auto connect = [&]() -> Operation {
    return bexec::connect(make_sender(), StepReceiver{out});
  };
  if constexpr (noexcept(bexec::connect(make_sender(), StepReceiver{out}))) {
    slot.emplace_from(connect);
  } else {
    try {
      slot.emplace_from(connect);
    } catch (...) {
      bexec::set_error(std::move(out), std::current_exception());
      return;
    }
  }
  // start() is noexcept and may synchronously destroy the parent.
  bexec::start(*slot);
}

// Include creation of the schedule sender in the guarded expression.
template <class Operation, class StepReceiver, class Scheduler>
void start_schedule(manual_lifetime<Operation>& slot, StepReceiver out,
                    Scheduler& scheduler) noexcept {
  bexec::detail::connect_and_start(
      slot, out,
      [&]() noexcept(noexcept(bexec::schedule(scheduler))) -> decltype(auto) {
        return bexec::schedule(scheduler);
      });
}

// A scheduling step has no payload. Some schedulers report their status
// through set_value(error_code). The raw schedule sender stays unchanged.
template <class... Values>
consteval bool schedule_values_supported(type_list<Values...>) {
  return ((std::same_as<Values, std::tuple<>> ||
           std::same_as<Values, std::tuple<std::error_code>>) &&
          ...);
}

template <class Scheduler, class... Env>
concept scheduling_target =
    scheduler<std::remove_cvref_t<Scheduler>&> &&
    valid_completion_signatures<sender_completion_signatures_t<
        schedule_sender_for_t<std::remove_cvref_t<Scheduler>>, Env...>> &&
    schedule_values_supported(
        sender_unique_value_tuple_list_t<
            schedule_sender_for_t<std::remove_cvref_t<Scheduler>>, Env...>{});

template <class ScheduleSender, class... Env>
using schedule_errors_t = concat_type_lists_t<
    set_error_signatures_from_type_list_t<
        sender_error_types_t<ScheduleSender, Env...>>,
    maybe_type_list_t<type_list_contains_v<std::tuple<std::error_code>,
                                           sender_unique_value_tuple_list_t<
                                               ScheduleSender, Env...>>,
                      set_error_t(std::error_code)>>;

template <class Env>
using env_scheduler_t = std::remove_cvref_t<decltype(bexec::get_scheduler(
    std::declval<const Env&>()))>;

template <class Receiver>
using receiver_scheduler_t = env_scheduler_t<receiver_env_t<Receiver>>;

template <class Env>
concept has_return_scheduler_for_env =
    scheduling_target<env_scheduler_t<Env>, Env>;

// Unbound queries can describe a round trip without choosing its return
// scheduler. A supplied scheduler must support the scheduling protocol.
template <class Env>
concept valid_return_schedule = !requires { typename env_scheduler_t<Env>; } ||
                                has_return_scheduler_for_env<Env>;

template <class Env>
struct return_schedule_errors {
  using type = type_list<>;
};

template <class Env>
  requires has_return_scheduler_for_env<Env>
struct return_schedule_errors<Env> {
  using type =
      schedule_errors_t<schedule_sender_for_t<env_scheduler_t<Env>>, Env>;
};

template <class Operation, class Receiver>
class schedule_receiver {
 public:
  explicit schedule_receiver(Operation& operation) noexcept
      : operation_(&operation) {}

  [[nodiscard]] receiver_env_t<Receiver> get_env() const noexcept {
    return bexec::get_env(operation_->receiver());
  }

  void set_value() noexcept { operation_->schedule_value(); }

  void set_value(std::error_code status) noexcept {
    if (status) {
      set_error(std::move(status));
    } else {
      set_value();
    }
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

// Check the actual receiver before instantiating the parent's storage.
template <class Operation, class Receiver,
          class Scheduler = receiver_scheduler_t<Receiver>>
concept schedules_to = scheduling_target<Scheduler, receiver_env_t<Receiver>> &&
                       sender_to<schedule_sender_for_t<Scheduler>,
                                 schedule_receiver<Operation, Receiver>>;

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_SCHEDULE_HPP_
