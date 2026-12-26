/**
 * @file include/bexec/detail/spawn_future.hpp
 * @brief Shared child state and single-consumer sender for spawn_future.
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_DETAIL_SPAWN_FUTURE_HPP_
#define BEXEC_INCLUDE_BEXEC_DETAIL_SPAWN_FUTURE_HPP_

#include <atomic>
#include <bexec/completion_signatures.hpp>
#include <bexec/detail/associate.hpp>
#include <bexec/detail/scope_stop_token.hpp>
#include <bexec/detail/type_traits.hpp>
#include <bexec/env.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/query.hpp>
#include <bexec/receiver.hpp>
#include <bexec/sender.hpp>
#include <bexec/stop_token.hpp>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace bexec::detail {

template <class Signature>
struct completion_result_tuple;

template <class Tag, class... Args>
struct completion_result_tuple<Tag(Args...)> {
  using type = std::tuple<Tag, std::decay_t<Args>...>;
};

template <class Signature>
using completion_result_tuple_t =
    typename completion_result_tuple<Signature>::type;

// Whether every argument of every completion signature nothrow-constructs its
// stored decayed form (the spawn_future set_complete fast-path condition).
template <class Signature>
struct completion_args_nothrow_store : std::true_type {};

template <class... Args>
struct completion_args_nothrow_store<set_value_t(Args...)>
    : std::bool_constant<(
          std::is_nothrow_constructible_v<std::decay_t<Args>, Args> && ...)> {};

template <class Error>
struct completion_args_nothrow_store<set_error_t(Error)>
    : std::bool_constant<
          std::is_nothrow_constructible_v<std::decay_t<Error>, Error>> {};

template <class Completions>
struct all_completion_args_nothrow_store;

template <class... Signatures>
struct all_completion_args_nothrow_store<completion_signatures<Signatures...>>
    : std::bool_constant<(completion_args_nothrow_store<Signatures>::value &&
                          ...)> {};

template <class Completions>
inline constexpr bool all_completion_args_nothrow_store_v =
    all_completion_args_nothrow_store<Completions>::value;

template <class Completions>
struct spawn_future_result_variant;

template <class... Signatures>
struct spawn_future_result_variant<completion_signatures<Signatures...>> {
  using exception_result = std::tuple<set_error_t, std::exception_ptr>;
  static constexpr bool need_exception = !all_completion_args_nothrow_store_v<
      completion_signatures<Signatures...>>;
  using result_list = unique_type_list_t<
      concat_type_lists_t<type_list<std::monostate, std::tuple<set_stopped_t>>,
                          maybe_type_list_t<need_exception, exception_result>,
                          type_list<completion_result_tuple_t<Signatures>...>>>;
  using type = variant_from_type_list_t<result_list>;
};

template <class Completions>
using spawn_future_result_variant_t =
    typename spawn_future_result_variant<Completions>::type;

template <class Completions>
struct spawn_future_completion_signatures;

template <class... Signatures>
struct spawn_future_completion_signatures<
    completion_signatures<Signatures...>> {
  using exception_signature = set_error_t(std::exception_ptr);
  static constexpr bool need_exception = !all_completion_args_nothrow_store_v<
      completion_signatures<Signatures...>>;
  using signature_list = unique_type_list_t<concat_type_lists_t<
      type_list<set_stopped_t()>,
      maybe_type_list_t<need_exception, exception_signature>,
      type_list<decayed_completion_signature_t<Signatures>...>>>;
  using type = completion_signatures_from_type_list_t<signature_list>;
};

template <class Completions>
using spawn_future_completion_signatures_t =
    typename spawn_future_completion_signatures<Completions>::type;

template <class State, class Env>
class spawn_future_receiver {
 public:
  spawn_future_receiver(State* state, inplace_stop_token stop_token,
                        const Env& env) noexcept
      : state_(state), stop_token_(std::move(stop_token)), env_(&env) {}

  [[nodiscard]] auto get_env() const noexcept {
    return env_with_scope_stop_token<const Env&>{stop_token_, *env_};
  }

  template <class... Args>
  void set_value(Args&&... args) noexcept {
    set_complete<set_value_t>(std::forward<Args>(args)...);
  }

  template <class Error>
  void set_error(Error&& error) noexcept {
    set_complete<set_error_t>(std::forward<Error>(error));
  }

  void set_stopped() noexcept { set_complete<set_stopped_t>(); }

 private:
  template <class Tag, class... Args>
  void set_complete(Args&&... args) noexcept {
    using result_type = std::tuple<Tag, std::decay_t<Args>...>;
    constexpr bool nothrow =
        (std::is_nothrow_constructible_v<std::decay_t<Args>, Args> && ...);

    if constexpr (!nothrow) {
      try {
        state_->result().template emplace<result_type>(
            Tag{}, std::forward<Args>(args)...);
      } catch (...) {
        using error_result = std::tuple<set_error_t, std::exception_ptr>;
        state_->result().template emplace<error_result>(
            set_error_t{}, std::current_exception());
      }
    } else {
      state_->result().template emplace<result_type>(
          Tag{}, std::forward<Args>(args)...);
    }

    state_->complete();
  }

  State* state_;
  inplace_stop_token stop_token_;
  const Env* env_;
};

// The mutex decides which result wins and who may deliver it. Lifetime is
// separate: the child and the consumer each retain the state until their last
// access. Either side can finish first, even on the same call stack.
template <class Sender, class Token, class Env, class ByteAllocator>
class spawn_future_state {
 public:
  using child_env = env_with_scope_stop_token<const Env&>;
  using completions = bexec::completion_signatures_of_t<Sender, child_env>;
  using completion_signatures =
      spawn_future_completion_signatures_t<completions>;
  using result_variant = spawn_future_result_variant_t<completions>;
  using receiver_type = spawn_future_receiver<spawn_future_state, Env>;
  using operation_type = decltype(bexec::connect(
      std::declval<Sender>(), std::declval<receiver_type>()));
  using byte_allocator_type = ByteAllocator;
  using allocator_type = typename std::allocator_traits<
      byte_allocator_type>::template rebind_alloc<spawn_future_state>;
  using allocator_traits = std::allocator_traits<allocator_type>;
  using association_type =
      std::remove_cvref_t<decltype(std::declval<Token&>().try_associate())>;

  spawn_future_state(byte_allocator_type byte_allocator, Sender sender,
                     Token token, Env env)
      : byte_allocator_(std::move(byte_allocator)),
        env_(std::move(env)),
        operation_(bexec::connect(
            std::move(sender),
            receiver_type{this, stop_source_.get_token(), env_})),
        association_(token.try_associate()) {
    if (association_) {
      bexec::start(operation_);
    } else {
      bexec::set_stopped(receiver_type{this, stop_source_.get_token(), env_});
    }
  }

  spawn_future_state(const spawn_future_state&) = delete;
  spawn_future_state& operator=(const spawn_future_state&) = delete;
  spawn_future_state(spawn_future_state&&) = delete;
  spawn_future_state& operator=(spawn_future_state&&) = delete;

  [[nodiscard]] result_variant& result() noexcept { return result_; }

  void complete() noexcept {
    delivery claimed;
    bool last;
    {
      std::lock_guard lock(mutex_);
      // Publish result_ only if cancellation has not already won.
      if (outcome_ == outcome::pending) {
        outcome_ = outcome::child;
        claimed = claim_delivery_locked();
      }
      // Publish the producer's exit together with the result. A claimed
      // receiver holds the consumer side through the terminal call.
      last = release_side_locked();
    }
    // If the consumer already left, it abandoned the handle or delivered
    // stopped. In either case there is no receiver left to dispatch to.
    if (last) {
      destroy_self();
      return;
    }
    claimed.dispatch();
  }

  template <class Receiver>
  void consume(Receiver& receiver) noexcept {
    delivery claimed;
    {
      std::lock_guard lock(mutex_);
      consumer_ = &receiver;
      deliver_ = deliver_to_receiver<Receiver>;
      claimed = claim_delivery_locked();
    }
    claimed.dispatch();
  }

  void try_cancel() noexcept {
    {
      std::lock_guard lock(mutex_);
      if (outcome_ != outcome::pending) return;
      // Decide before a child can recover synchronously. Even a child that
      // completes on another thread must leave the stop source alive.
      outcome_ = outcome::forwarding_stop;
    }
    stop_source_.request_stop();

    delivery claimed;
    {
      std::lock_guard lock(mutex_);
      outcome_ = outcome::stopped;
      claimed = claim_delivery_locked();
    }
    claimed.dispatch();
  }

  void abandon() noexcept {
    outcome observed;
    {
      std::lock_guard lock(mutex_);
      observed = outcome_;
    }
    if (observed == outcome::pending) stop_source_.request_stop();
    release_consumer(observed);
  }

 private:
  // Under mutex_, pending becomes either child or forwarding_stop. Only
  // the thread returning from request_stop() can advance the latter to
  // stopped. A later child completion still releases the producer side.
  enum class outcome { pending, child, forwarding_stop, stopped };

  struct delivery {
    spawn_future_state* owner = nullptr;
    void* receiver = nullptr;
    outcome result = outcome::pending;

    // An empty claim must touch only this local object. After unlocking,
    // another thread may already have delivered and destroyed the state.
    void dispatch() const noexcept {
      if (!owner) return;
      owner->deliver_(*this);
      owner->release_consumer(result);
    }
  };

  // Taking the receiver grants exclusive delivery. Unregister outside the
  // lock because a concurrent callback may need mutex_ to return.
  delivery claim_delivery_locked() noexcept {
    if (!consumer_ || outcome_ == outcome::pending ||
        outcome_ == outcome::forwarding_stop) {
      return {};
    }
    return {this, std::exchange(consumer_, nullptr), outcome_};
  }

  // Exactly two sides can exit. The second owns destruction after unlock.
  [[nodiscard]] bool release_side_locked() noexcept {
    return std::exchange(one_side_done_, true);
  }

  void release_consumer(outcome observed) noexcept {
    // Observing child under mutex_ also observes the producer's exit.
    // Cancellation and abandonment can finish first. Check again under
    // the lock only after delivery or the internal stop request returns.
    if (observed != outcome::child) {
      std::lock_guard lock(mutex_);
      if (!release_side_locked()) return;
    }
    destroy_self();
  }

  template <class Receiver>
  static void deliver_to_receiver(const delivery& claimed) noexcept {
    auto& receiver = *static_cast<Receiver*>(claimed.receiver);
    if (claimed.result == outcome::stopped) {
      bexec::set_stopped(std::move(receiver));
      return;
    }
    std::visit(
        [&receiver](auto& result) noexcept {
          using result_type = std::remove_cvref_t<decltype(result)>;
          if constexpr (!std::same_as<result_type, std::monostate>) {
            std::apply(
                [&receiver](auto& tag, auto&... values) noexcept {
                  tag(std::move(receiver), std::move(values)...);
                },
                result);
          }
        },
        claimed.owner->result_);
  }

  void destroy_self() noexcept {
    // The local association keeps join() pending through deallocation.
    association_type association = std::move(association_);
    allocator_type allocator{std::move(byte_allocator_)};
    spawn_future_state* self = this;
    allocator_traits::destroy(allocator, self);
    allocator_traits::deallocate(allocator, self, 1);
  }

  byte_allocator_type byte_allocator_;
  Env env_;
  inplace_stop_source stop_source_;
  operation_type operation_;
  association_type association_;
  result_variant result_;

  // consume() publishes consumer_ and deliver_ together under the mutex.
  // Only the successful claimant reads the immutable function pointer.
  std::mutex mutex_;
  void* consumer_{nullptr};
  void (*deliver_)(const delivery&) noexcept {nullptr};
  outcome outcome_{outcome::pending};
  bool one_side_done_{false};  // guarded by mutex_, independent of outcome_
};

template <class State>
class spawn_future_state_handle {
 public:
  spawn_future_state_handle() noexcept = default;
  explicit spawn_future_state_handle(State* state) noexcept : state_(state) {}

  spawn_future_state_handle(const spawn_future_state_handle&) = delete;
  spawn_future_state_handle& operator=(const spawn_future_state_handle&) =
      delete;

  spawn_future_state_handle(spawn_future_state_handle&& other) noexcept
      : state_(std::exchange(other.state_, nullptr)) {}

  spawn_future_state_handle& operator=(
      spawn_future_state_handle&& other) noexcept {
    if (this != &other) {
      reset();
      state_ = std::exchange(other.state_, nullptr);
    }
    return *this;
  }

  ~spawn_future_state_handle() { reset(); }

  [[nodiscard]] State* get() const noexcept { return state_; }
  [[nodiscard]] State* release() noexcept {
    return std::exchange(state_, nullptr);
  }

 private:
  void reset() noexcept {
    if (state_ == nullptr) {
      return;
    }

    std::exchange(state_, nullptr)->abandon();
  }

  State* state_{nullptr};
};

template <class State>
class spawn_future_sender {
  struct cancel_callback {
    State* state;
    void operator()() const noexcept { state->try_cancel(); }
  };

  template <class Env>
  using token_for = decltype(bexec::get_stop_token(std::declval<const Env&>()));

  template <class Env>
  static constexpr bool registration_nothrow = std::is_nothrow_constructible_v<
      typename token_for<Env>::template callback_type<cancel_callback>,
      token_for<Env>, cancel_callback>;

 public:
  using completion_signatures = typename State::completion_signatures;

  template <class Self, class Env>
  [[nodiscard]] static consteval auto get_completion_signatures() {
    using sigs = unique_type_list_t<concat_type_lists_t<
        completion_signatures_to_type_list_t<completion_signatures>,
        maybe_type_list_t<!registration_nothrow<Env>,
                          set_error_t(std::exception_ptr)>>>;
    return completion_signatures_from_type_list_t<sigs>{};
  }

  explicit spawn_future_sender(spawn_future_state_handle<State> state) noexcept
      : state_(std::move(state)) {}

  spawn_future_sender(const spawn_future_sender&) = delete;
  spawn_future_sender& operator=(const spawn_future_sender&) = delete;
  spawn_future_sender(spawn_future_sender&&) noexcept = default;
  spawn_future_sender& operator=(spawn_future_sender&&) noexcept = default;

  template <class Receiver>
  class operation {
   private:
    using env_type = receiver_env_t<Receiver>;
    using stop_token_type = token_for<env_type>;
    using stop_callback_type =
        typename stop_token_type::template callback_type<cancel_callback>;

    class future_receiver {
     public:
      future_receiver(Receiver& receiver,
                      std::optional<stop_callback_type>& stop_callback) noexcept
          : receiver_(&receiver), stop_callback_(&stop_callback) {}

      [[nodiscard]] auto get_env() const noexcept {
        return bexec::get_env(*receiver_);
      }

      template <class... Args>
      void set_value(Args&&... args) noexcept {
        stop_callback_->reset();
        bexec::set_value(std::move(*receiver_), std::forward<Args>(args)...);
      }

      template <class Error>
      void set_error(Error&& error) noexcept {
        stop_callback_->reset();
        bexec::set_error(std::move(*receiver_), std::forward<Error>(error));
      }

      void set_stopped() noexcept {
        stop_callback_->reset();
        bexec::set_stopped(std::move(*receiver_));
      }

     private:
      Receiver* receiver_;
      std::optional<stop_callback_type>* stop_callback_;
    };

   public:
    operation(spawn_future_state_handle<State> state, Receiver receiver)
        : state_(std::move(state)),
          receiver_(std::move(receiver)),
          future_receiver_(receiver_, stop_callback_) {}

    operation(const operation&) = delete;
    operation& operator=(const operation&) = delete;
    operation(operation&&) = delete;
    operation& operator=(operation&&) = delete;

    void start() noexcept {
      // Registration may invoke inline and then throw. Keep the consumer
      // handle private until construction succeeds so neither path can
      // deliver to a partially initialized operation.
      if constexpr (registration_nothrow<env_type>) {
        register_stop_callback();
      } else {
        try {
          register_stop_callback();
        } catch (...) {
          auto error = std::current_exception();
          state_.release()->abandon();
          bexec::set_error(std::move(receiver_), std::move(error));
          return;
        }
      }
      // Publishing the receiver can immediately complete and destroy *this.
      state_.release()->consume(future_receiver_);
    }

   private:
    void register_stop_callback() {
      stop_callback_.emplace(bexec::get_stop_token(bexec::get_env(receiver_)),
                             cancel_callback{state_.get()});
    }

    spawn_future_state_handle<State> state_;
    Receiver receiver_;
    std::optional<stop_callback_type> stop_callback_;
    future_receiver future_receiver_;
  };

  template <class Receiver>
    requires receiver_of<Receiver,
                         completion_signatures_of_t<spawn_future_sender,
                                                    receiver_env_t<Receiver>>>
  auto connect(Receiver receiver) && {
    return operation<Receiver>{std::move(state_), std::move(receiver)};
  }

 private:
  spawn_future_state_handle<State> state_;
};

template <class Sender, class Token, class Env>
auto spawn_future(Sender&& sender, Token token, Env&& env) {
  using token_type = std::remove_cvref_t<Token>;
  using env_type = std::remove_cvref_t<Env>;
  env_type env_object{std::forward<Env>(env)};
  auto wrapped_sender = wrap_scope_sender(token, std::forward<Sender>(sender));
  using wrapped_sender_type = std::remove_cvref_t<decltype(wrapped_sender)>;
  using byte_allocator = decltype(bexec::get_allocator(env_object));
  using state_type = spawn_future_state<wrapped_sender_type, token_type,
                                        env_type, byte_allocator>;
  using allocator_type = typename state_type::allocator_type;
  using allocator_traits = std::allocator_traits<allocator_type>;

  byte_allocator byte_alloc = bexec::get_allocator(env_object);
  allocator_type allocator{byte_alloc};
  state_type* state = allocator_traits::allocate(allocator, 1);

  if constexpr (noexcept(allocator_traits::construct(
                    allocator, state, std::move(byte_alloc),
                    std::move(wrapped_sender), std::move(token),
                    std::move(env_object)))) {
    allocator_traits::construct(allocator, state, std::move(byte_alloc),
                                std::move(wrapped_sender), std::move(token),
                                std::move(env_object));
  } else {
    try {
      allocator_traits::construct(allocator, state, std::move(byte_alloc),
                                  std::move(wrapped_sender), std::move(token),
                                  std::move(env_object));
    } catch (...) {
      allocator_traits::deallocate(allocator, state, 1);
      throw;
    }
  }

  return spawn_future_sender<state_type>{
      spawn_future_state_handle<state_type>{state}};
}

}  // namespace bexec::detail
#endif  // BEXEC_INCLUDE_BEXEC_DETAIL_SPAWN_FUTURE_HPP_
