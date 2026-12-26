/**
 * @file tests/basic/counting_scope.cpp
 * @brief Tests standard-style counting scopes and detached spawn.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-22
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/associate.hpp>
#include <bexec/completion_signatures.hpp>
#include <bexec/counting_scope.hpp>
#include <bexec/just.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/query.hpp>
#include <bexec/receiver.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/sender.hpp>
#include <bexec/sync_wait.hpp>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

#include "stop_overlap.hpp"
#include "test_support.hpp"

namespace bexec_tests {

TEST(basic, associated_child_forwards_stopped_and_releases_on_destruction) {
  bexec::simple_counting_scope scope;
  auto associate = bexec::associate(scope.get_token());
  {
    auto child = bexec::just_stopped() | associate;
    EXPECT_FALSE(bexec::this_thread::sync_wait(std::move(child)));
  }
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
}

namespace {

template <class Token>
concept can_release_unowned_association =
    requires(Token token) { token.disassociate(); };

static_assert(
    !can_release_unowned_association<bexec::simple_counting_scope::token>);
static_assert(!can_release_unowned_association<bexec::counting_scope::token>);

using integer_future = decltype(bexec::spawn_future(
    bexec::just(1), std::declval<bexec::simple_counting_scope::token>()));
struct incomplete_receiver {
  void set_value(int) noexcept {}
};
static_assert(
    !std::invocable<bexec::connect_t, integer_future, incomplete_receiver>);

struct scheduler_env {
  bexec::run_loop::scheduler scheduler;

  [[nodiscard]] bexec::run_loop::scheduler query(
      bexec::get_scheduler_t) const noexcept {
    return scheduler;
  }

  [[nodiscard]] bexec::run_loop::scheduler query(
      bexec::get_delegation_scheduler_t) const noexcept {
    return scheduler;
  }
};

using join_sender_type =
    decltype(std::declval<bexec::simple_counting_scope&>().join());
using simple_scope_token_type =
    decltype(std::declval<bexec::simple_counting_scope&>().get_token());
using simple_scope_association_type =
    decltype(std::declval<const simple_scope_token_type&>().try_associate());
using counting_scope_token_type =
    decltype(std::declval<bexec::counting_scope&>().get_token());
using counting_scope_association_type =
    decltype(std::declval<const counting_scope_token_type&>().try_associate());
using associated_just_sender_type = decltype(bexec::associate(
    bexec::just(42), std::declval<counting_scope_token_type>()));

static_assert(bexec::sender<join_sender_type>);
static_assert(!bexec::sender_to<join_sender_type, any_receiver>);
static_assert(bexec::scope_token<simple_scope_token_type>);
static_assert(bexec::scope_token<counting_scope_token_type>);
static_assert(bexec::scope_association<simple_scope_association_type>);
static_assert(bexec::scope_association<counting_scope_association_type>);
static_assert(bexec::sender<associated_just_sender_type>);
static_assert(bexec::sends_stopped<associated_just_sender_type>);
static_assert(std::move_constructible<associated_just_sender_type>);
static_assert(std::copy_constructible<associated_just_sender_type>);

struct stop_observer_state {
  bool value{false};
  bool stopped{false};
};

struct future_receiver_state {
  bexec_tests::signal_kind signal{bexec_tests::signal_kind::none};
  int first{0};
  std::string second;
  std::string error;
};

struct future_receiver {
  std::shared_ptr<future_receiver_state> state =
      std::make_shared<future_receiver_state>();

  void set_value() noexcept { state->signal = signal_kind::value; }

  void set_value(int value) noexcept {
    state->signal = signal_kind::value;
    state->first = value;
  }

  void set_value(int first, std::string second) noexcept {
    state->signal = signal_kind::value;
    state->first = first;
    state->second = std::move(second);
  }

  void set_error(std::string error) noexcept {
    state->signal = signal_kind::error;
    state->error = std::move(error);
  }

  template <class Error>
  void set_error(Error&&) noexcept {
    state->signal = signal_kind::error;
  }

  void set_stopped() noexcept { state->signal = signal_kind::stopped; }
};

struct stoppable_future_receiver : future_receiver {
  bexec::inplace_stop_token stop_token;

  [[nodiscard]] auto get_env() const noexcept {
    return bexec::env_with_stop_token{stop_token};
  }
};

class stop_observing_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(),
                                   bexec::set_stopped_t()>;

  explicit stop_observing_sender(stop_observer_state& state) noexcept
      : state_(&state) {}

  template <class Receiver>
  class operation {
   public:
    operation(stop_observer_state& state, Receiver receiver)
        : state_(&state), receiver_(std::move(receiver)) {}

    void start() noexcept {
      auto token = bexec::get_stop_token(bexec::get_env(receiver_));
      if (token.stop_requested()) {
        state_->stopped = true;
        bexec::set_stopped(std::move(receiver_));
      } else {
        state_->value = true;
        bexec::set_value(std::move(receiver_));
      }
    }

   private:
    stop_observer_state* state_;
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) const {
    return operation<Receiver>{*state_, std::move(receiver)};
  }

 private:
  stop_observer_state* state_;
};

struct lifetime_state {
  bool started{false};
  bool destroyed{false};
  void* operation{nullptr};
  void (*complete)(void*) noexcept {nullptr};
};

class lifetime_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t()>;

  explicit lifetime_sender(lifetime_state& state) noexcept : state_(&state) {}

  template <class Receiver>
  class operation {
   public:
    operation(lifetime_state& state, Receiver receiver)
        : state_(&state), receiver_(std::move(receiver)) {}

    operation(const operation&) = delete;
    operation& operator=(const operation&) = delete;
    operation(operation&&) = delete;
    operation& operator=(operation&&) = delete;

    ~operation() { state_->destroyed = true; }

    void start() noexcept {
      state_->started = true;
      state_->operation = this;
      state_->complete = [](void* raw) noexcept {
        static_cast<operation*>(raw)->complete();
      };
    }

   private:
    void complete() noexcept { bexec::set_value(std::move(receiver_)); }

    lifetime_state* state_;
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) const {
    return operation<Receiver>{*state_, std::move(receiver)};
  }

 private:
  lifetime_state* state_;
};

struct concurrent_completion_state {
  std::mutex mutex;
  std::condition_variable condition;
  bool start_entered{false};
  bool allow_start_return{false};
  bool start_returned{false};
  bool completion_returned{false};
  bool child_destroyed{false};
  bool child_destroyed_before_start_return{false};
  void* operation{nullptr};
  void (*complete)(void*) noexcept {nullptr};
};

class concurrent_completion_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t()>;

  explicit concurrent_completion_sender(
      concurrent_completion_state& state) noexcept
      : state_(&state) {}

  template <class Receiver>
  class operation {
   public:
    operation(concurrent_completion_state& state, Receiver receiver)
        : state_(&state), receiver_(std::move(receiver)) {}

    operation(const operation&) = delete;
    operation& operator=(const operation&) = delete;
    operation(operation&&) = delete;
    operation& operator=(operation&&) = delete;

    ~operation() {
      std::lock_guard lock(state_->mutex);
      state_->child_destroyed = true;
      state_->child_destroyed_before_start_return = !state_->start_returned;
      state_->condition.notify_all();
    }

    void start() noexcept {
      std::unique_lock lock(state_->mutex);
      state_->operation = this;
      state_->complete = [](void* raw) noexcept {
        static_cast<operation*>(raw)->complete();
      };
      state_->start_entered = true;
      state_->condition.notify_all();
      state_->condition.wait(lock,
                             [this] { return state_->allow_start_return; });
      state_->start_returned = true;
      state_->condition.notify_all();
    }

   private:
    void complete() noexcept {
      bexec::set_value(std::move(receiver_));

      std::lock_guard lock(state_->mutex);
      state_->completion_returned = true;
      state_->condition.notify_all();
    }

    concurrent_completion_state* state_;
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) const {
    return operation<Receiver>{*state_, std::move(receiver)};
  }

 private:
  concurrent_completion_state* state_;
};

class flag_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t()>;

  explicit flag_sender(bool& started) noexcept : started_(&started) {}

  template <class Receiver>
  class operation {
   public:
    operation(bool& started, Receiver receiver)
        : started_(&started), receiver_(std::move(receiver)) {}

    void start() noexcept {
      *started_ = true;
      bexec::set_value(std::move(receiver_));
    }

   private:
    bool* started_;
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) const {
    return operation<Receiver>{*started_, std::move(receiver)};
  }

 private:
  bool* started_;
};

struct connect_tracking_state {
  bool connected{false};
  bool started{false};
};

class connect_tracking_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t()>;

  explicit connect_tracking_sender(connect_tracking_state& state) noexcept
      : state_(&state) {}

  template <class Receiver>
  class operation {
   public:
    operation(connect_tracking_state& state, Receiver receiver)
        : state_(&state), receiver_(std::move(receiver)) {
      state_->connected = true;
    }

    void start() noexcept {
      state_->started = true;
      bexec::set_value(std::move(receiver_));
    }

   private:
    connect_tracking_state* state_;
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) const {
    return operation<Receiver>{*state_, std::move(receiver)};
  }

 private:
  connect_tracking_state* state_;
};

struct async_stop_state {
  bool started{false};
  bool stop_requested{false};
  bool destroyed{false};
  void* operation{nullptr};
  void (*complete)(void*) noexcept {nullptr};
  void (*check_stop)(void*) noexcept {nullptr};
};

class async_stop_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(),
                                   bexec::set_stopped_t()>;

  explicit async_stop_sender(async_stop_state& state) noexcept
      : state_(&state) {}

  template <class Receiver>
  class operation {
   public:
    using stop_token_type = decltype(bexec::get_stop_token(
        bexec::get_env(std::declval<Receiver&>())));

    operation(async_stop_state& state, Receiver receiver)
        : state_(&state),
          receiver_(std::move(receiver)),
          stop_token_(bexec::get_stop_token(bexec::get_env(receiver_))) {}

    operation(const operation&) = delete;
    operation& operator=(const operation&) = delete;
    operation(operation&&) = delete;
    operation& operator=(operation&&) = delete;

    ~operation() { state_->destroyed = true; }

    void start() noexcept {
      state_->started = true;
      state_->operation = this;
      state_->complete = [](void* raw) noexcept {
        static_cast<operation*>(raw)->complete();
      };
      state_->check_stop = [](void* raw) noexcept {
        static_cast<operation*>(raw)->check_stop();
      };
    }

   private:
    void check_stop() noexcept {
      state_->stop_requested = stop_token_.stop_requested();
    }

    void complete() noexcept {
      check_stop();
      if (state_->stop_requested) {
        bexec::set_stopped(std::move(receiver_));
      } else {
        bexec::set_value(std::move(receiver_));
      }
    }

    async_stop_state* state_;
    Receiver receiver_;
    stop_token_type stop_token_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) const {
    return operation<Receiver>{*state_, std::move(receiver)};
  }

 private:
  async_stop_state* state_;
};

template <class Receiver>
auto connect_join(bexec::simple_counting_scope& scope, Receiver receiver) {
  return bexec::connect(scope.join(), std::move(receiver));
}

template <class Receiver>
auto connect_join(bexec::counting_scope& scope, Receiver receiver) {
  return bexec::connect(scope.join(), std::move(receiver));
}

}  // namespace

namespace {
struct throwing_join_scheduler {
  auto schedule() const -> decltype(bexec::just()) {
    throw std::runtime_error("schedule");
  }
  bool operator==(const throwing_join_scheduler&) const = default;
};
}  // namespace

TEST(basic, deferred_join_reports_schedule_creation_failure) {
  struct receiver : any_receiver {
    auto get_env() const noexcept {
      return bexec::env_with_scheduler{throwing_join_scheduler{}};
    }
  };
  bexec::simple_counting_scope scope;
  auto active = scope.get_token().try_associate();
  receiver out;
  auto op = bexec::connect(scope.join(), out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::none);
  active = {};
  ASSERT_TRUE(out.state->exception);
  EXPECT_THROW(std::rethrow_exception(out.state->exception),
               std::runtime_error);
}

TEST(basic, counting_scope_lifecycle_paths) {
  {
    bexec::simple_counting_scope scope;
    bexec::run_loop loop;
    env_receiver<scheduler_env> receiver;
    receiver.env = scheduler_env{loop.get_scheduler()};
    auto state = receiver.state;

    auto operation = connect_join(scope, std::move(receiver));
    auto token = scope.get_token();
    auto association = token.try_associate();
    EXPECT_TRUE(association);
    association = {};
    EXPECT_EQ(state->signal, signal_kind::none);

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_FALSE(scope.get_token().try_associate());
  }

  {
    bexec::simple_counting_scope scope;
    bexec::run_loop loop;
    auto token = scope.get_token();
    auto association = token.try_associate();
    EXPECT_TRUE(association);

    env_receiver<scheduler_env> receiver;
    receiver.env = scheduler_env{loop.get_scheduler()};
    auto state = receiver.state;
    auto operation = connect_join(scope, std::move(receiver));

    bexec::start(operation);
    auto late_association = scope.get_token().try_associate();
    EXPECT_TRUE(late_association);
    EXPECT_EQ(state->signal, signal_kind::none);

    association = {};
    EXPECT_EQ(state->signal, signal_kind::none);
    late_association = {};
    EXPECT_EQ(state->signal, signal_kind::none);
    loop.finish();
    loop.run();
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_FALSE(scope.get_token().try_associate());
  }

  {
    bexec::simple_counting_scope scope;
    bexec::run_loop loop;
    auto token = scope.get_token();
    auto first_association = token.try_associate();
    auto second_association = token.try_associate();
    EXPECT_TRUE(first_association);
    EXPECT_TRUE(second_association);

    env_receiver<scheduler_env> first_receiver;
    first_receiver.env = scheduler_env{loop.get_scheduler()};
    auto first_state = first_receiver.state;
    auto first = connect_join(scope, std::move(first_receiver));

    env_receiver<scheduler_env> second_receiver;
    second_receiver.env = scheduler_env{loop.get_scheduler()};
    auto second_state = second_receiver.state;
    auto second = connect_join(scope, std::move(second_receiver));

    bexec::start(first);
    bexec::start(second);
    first_association = {};
    second_association = {};

    loop.finish();
    loop.run();
    EXPECT_EQ(first_state->signal, signal_kind::value);
    EXPECT_EQ(second_state->signal, signal_kind::value);
  }

  {
    bexec::simple_counting_scope scope;
    scope.close();
    EXPECT_FALSE(scope.get_token().try_associate());

    bexec::run_loop loop;
    env_receiver<scheduler_env> receiver;
    receiver.env = scheduler_env{loop.get_scheduler()};
    auto state = receiver.state;
    auto operation = connect_join(scope, std::move(receiver));

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
  }

  {
    bexec::simple_counting_scope scope;
    auto token = scope.get_token();
    auto association = token.try_associate();
    EXPECT_TRUE(association);
    scope.close();
    EXPECT_FALSE(scope.get_token().try_associate());
    association = {};

    bexec::run_loop loop;
    env_receiver<scheduler_env> receiver;
    receiver.env = scheduler_env{loop.get_scheduler()};
    auto state = receiver.state;
    auto operation = connect_join(scope, std::move(receiver));

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
  }

  {
    bexec::counting_scope scope;
    stop_observer_state child_state;
    scope.request_stop();

    bexec::spawn(stop_observing_sender{child_state}, scope.get_token());
    EXPECT_FALSE(child_state.value);
    EXPECT_TRUE(child_state.stopped);

    bexec::run_loop loop;
    env_receiver<scheduler_env> receiver;
    receiver.env = scheduler_env{loop.get_scheduler()};
    auto state = receiver.state;
    auto operation = connect_join(scope, std::move(receiver));

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
  }

  {
    bexec::counting_scope scope;
    lifetime_state child_state;
    bexec::spawn(lifetime_sender{child_state}, scope.get_token());
    EXPECT_TRUE(child_state.started);
    EXPECT_FALSE(child_state.destroyed);

    bexec::run_loop loop;
    env_receiver<scheduler_env> receiver;
    receiver.env = scheduler_env{loop.get_scheduler()};
    auto state = receiver.state;
    auto operation = connect_join(scope, std::move(receiver));

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::none);
    child_state.complete(child_state.operation);
    EXPECT_TRUE(child_state.destroyed);
    EXPECT_EQ(state->signal, signal_kind::none);
    loop.finish();
    loop.run();
    EXPECT_EQ(state->signal, signal_kind::value);
  }

  {
    bexec::counting_scope scope;
    scope.close();
    bool started = false;
    bexec::spawn(flag_sender{started}, scope.get_token());
    EXPECT_FALSE(started);
  }

  {
    bexec::counting_scope scope;
    auto future = bexec::spawn_future(bexec::just(42), scope.get_token());

    future_receiver receiver;
    auto state = receiver.state;
    auto operation = bexec::connect(std::move(future), std::move(receiver));

    EXPECT_EQ(state->signal, signal_kind::none);
    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->first, 42);
  }

  {
    bexec::counting_scope scope;
    auto future = bexec::spawn_future(bexec::just(7, std::string{"ready"}),
                                      scope.get_token());

    future_receiver receiver;
    auto state = receiver.state;
    auto operation = bexec::connect(std::move(future), std::move(receiver));

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->first, 7);
    EXPECT_EQ(state->second, "ready");
  }

  {
    bexec::counting_scope scope;
    auto future = bexec::spawn_future(bexec::just_error(std::string{"failed"}),
                                      scope.get_token());

    future_receiver receiver;
    auto state = receiver.state;
    auto operation = bexec::connect(std::move(future), std::move(receiver));

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::error);
    EXPECT_EQ(state->error, "failed");
  }

  {
    bexec::counting_scope scope;
    auto future = bexec::spawn_future(bexec::just_stopped(), scope.get_token());

    future_receiver receiver;
    auto state = receiver.state;
    auto operation = bexec::connect(std::move(future), std::move(receiver));

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::stopped);
  }

  {
    bexec::counting_scope scope;
    scope.close();
    bool started = false;
    auto future = bexec::spawn_future(flag_sender{started}, scope.get_token());

    future_receiver receiver;
    auto state = receiver.state;
    auto operation = bexec::connect(std::move(future), std::move(receiver));

    bexec::start(operation);
    EXPECT_FALSE(started);
    EXPECT_EQ(state->signal, signal_kind::stopped);
  }

  {
    bexec::counting_scope scope;
    lifetime_state child_state;
    auto future =
        bexec::spawn_future(lifetime_sender{child_state}, scope.get_token());
    EXPECT_TRUE(child_state.started);
    EXPECT_FALSE(child_state.destroyed);

    bexec::run_loop loop;
    env_receiver<scheduler_env> join_receiver;
    join_receiver.env = scheduler_env{loop.get_scheduler()};
    auto join_state = join_receiver.state;
    auto join_operation = connect_join(scope, std::move(join_receiver));
    bexec::start(join_operation);
    EXPECT_EQ(join_state->signal, signal_kind::none);

    child_state.complete(child_state.operation);
    EXPECT_FALSE(child_state.destroyed);
    EXPECT_EQ(join_state->signal, signal_kind::none);

    {
      future_receiver receiver;
      auto state = receiver.state;
      auto future_operation =
          bexec::connect(std::move(future), std::move(receiver));
      bexec::start(future_operation);
      EXPECT_EQ(state->signal, signal_kind::value);
      EXPECT_EQ(join_state->signal, signal_kind::none);
    }

    EXPECT_TRUE(child_state.destroyed);
    loop.finish();
    loop.run();
    EXPECT_EQ(join_state->signal, signal_kind::value);
  }

  {
    bexec::counting_scope scope;
    async_stop_state child_state;

    {
      auto future = bexec::spawn_future(async_stop_sender{child_state},
                                        scope.get_token());
      EXPECT_TRUE(child_state.started);
      EXPECT_FALSE(child_state.stop_requested);
    }

    child_state.check_stop(child_state.operation);
    EXPECT_TRUE(child_state.stop_requested);
    EXPECT_FALSE(child_state.destroyed);
    child_state.complete(child_state.operation);
    EXPECT_TRUE(child_state.destroyed);

    bexec::run_loop loop;
    env_receiver<scheduler_env> receiver;
    receiver.env = scheduler_env{loop.get_scheduler()};
    auto state = receiver.state;
    auto operation = connect_join(scope, std::move(receiver));

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
  }
}

TEST(basic, counting_scope_spawn_waits_for_start_before_releasing_state) {
  bexec::simple_counting_scope scope;
  concurrent_completion_state child_state;

  std::thread starter([&] {
    bexec::spawn(concurrent_completion_sender{child_state}, scope.get_token());
  });

  void* child_operation = nullptr;
  void (*complete)(void*) noexcept = nullptr;
  {
    std::unique_lock lock(child_state.mutex);
    child_state.condition.wait(lock, [&] { return child_state.start_entered; });
    child_operation = child_state.operation;
    complete = child_state.complete;
  }

  std::thread completer([&] { complete(child_operation); });

  {
    std::unique_lock lock(child_state.mutex);
    child_state.condition.wait(lock,
                               [&] { return child_state.completion_returned; });
    EXPECT_FALSE(child_state.child_destroyed);
    child_state.allow_start_return = true;
    child_state.condition.notify_all();
  }

  completer.join();
  starter.join();

  {
    std::lock_guard lock(child_state.mutex);
    EXPECT_TRUE(child_state.start_returned);
    EXPECT_TRUE(child_state.child_destroyed);
    EXPECT_FALSE(child_state.child_destroyed_before_start_return);
  }

  scope.close();
  bexec::run_loop loop;
  env_receiver<scheduler_env> receiver;
  receiver.env = scheduler_env{loop.get_scheduler()};
  auto state = receiver.state;
  auto join_operation = connect_join(scope, std::move(receiver));
  bexec::start(join_operation);
  EXPECT_EQ(state->signal, signal_kind::value);
}

struct scope_metadata {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t()>;
};
struct scope_unbound : scope_metadata {
  template <class Self, class Env>
  static consteval auto get_completion_signatures() {}
};

TEST(basic, associated_senders_check_the_wrapped_connection_and_move) {
  auto check = []<class Token>(Token token) {
    using associated = decltype(bexec::associate(
        std::declval<const direct_connect_sender&>(), token));
    static_assert(!std::is_nothrow_move_constructible_v<associated>);
    using metadata = decltype(bexec::associate(scope_metadata{}, token));
    static_assert(bexec::sender_in<metadata>);
    static_assert(!bexec::sender_to<metadata, any_receiver>);
    static_assert(!bexec::sender_to<const metadata&, any_receiver>);
    using unbound = decltype(bexec::associate(scope_unbound{}, token));
    static_assert(!bexec::sender_in<unbound>);
  };
  check(simple_scope_token_type{});
  check(counting_scope_token_type{});
}

TEST(basic, associate_connects_an_lvalue_child_without_moving_it) {
  auto check = []<class Scope>() {
    Scope scope;
    const direct_connect_sender child;
    {
      auto work = bexec::associate(child, scope.get_token());
      any_receiver out;
      {
        auto op = bexec::connect(std::as_const(work), out);
        bexec::start(op);
        EXPECT_EQ(out.state->int_value, 42);
      }
      out.state->int_value = 0;
      auto op = bexec::connect(std::move(work), out);
      bexec::start(op);
      EXPECT_EQ(out.state->int_value, 42);
    }
    EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
  };
  EXPECT_NO_THROW(check.template operator()<bexec::simple_counting_scope>());
  EXPECT_NO_THROW(check.template operator()<bexec::counting_scope>());
}

TEST(basic, failed_associated_connection_releases_the_scope) {
  bexec::counting_scope scope;
  auto work = bexec::associate(throwing_connect_sender{}, scope.get_token());
  EXPECT_THROW((void)bexec::connect(std::move(work), any_receiver{}),
               std::runtime_error);

  bexec::run_loop loop;
  env_receiver<scheduler_env> out;
  out.env = scheduler_env{loop.get_scheduler()};
  auto join = bexec::connect(scope.join(), out);
  bexec::start(join);
  EXPECT_EQ(out.state->signal, signal_kind::value);
}

TEST(basic, counting_scope_associate_marks_sender_and_reports_rejection) {
  {
    bexec::simple_counting_scope scope;
    {
      bool started = false;
      auto associated =
          bexec::associate(flag_sender{started}, scope.get_token());

      future_receiver receiver;
      auto state = receiver.state;
      auto operation =
          bexec::connect(std::move(associated), std::move(receiver));

      EXPECT_FALSE(started);
      bexec::start(operation);
      EXPECT_TRUE(started);
      EXPECT_EQ(state->signal, signal_kind::value);
    }

    scope.close();
    bexec::run_loop loop;
    env_receiver<scheduler_env> receiver;
    receiver.env = scheduler_env{loop.get_scheduler()};
    auto state = receiver.state;
    auto join_operation = connect_join(scope, std::move(receiver));
    bexec::start(join_operation);
    EXPECT_EQ(state->signal, signal_kind::value);
  }

  {
    bexec::simple_counting_scope scope;
    scope.close();
    connect_tracking_state child_state;
    auto associated = connect_tracking_sender{child_state} |
                      bexec::associate(scope.get_token());

    future_receiver receiver;
    auto state = receiver.state;
    auto operation = bexec::connect(std::move(associated), std::move(receiver));

    bexec::start(operation);
    EXPECT_FALSE(child_state.connected);
    EXPECT_FALSE(child_state.started);
    EXPECT_EQ(state->signal, signal_kind::stopped);
  }
}

TEST(basic, counting_scope_spawn_connects_before_rejected_association) {
  {
    bexec::simple_counting_scope scope;
    scope.close();
    connect_tracking_state child_state;

    bexec::spawn(connect_tracking_sender{child_state}, scope.get_token());

    EXPECT_TRUE(child_state.connected);
    EXPECT_FALSE(child_state.started);
  }

  {
    bexec::simple_counting_scope scope;
    scope.close();
    connect_tracking_state child_state;
    auto future = bexec::spawn_future(connect_tracking_sender{child_state},
                                      scope.get_token());

    EXPECT_TRUE(child_state.connected);
    EXPECT_FALSE(child_state.started);

    future_receiver receiver;
    auto state = receiver.state;
    auto operation = bexec::connect(std::move(future), std::move(receiver));
    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::stopped);
  }
}

TEST(basic, counting_scope_spawn_future_forwards_downstream_stop) {
  bexec::counting_scope scope;
  async_stop_state child_state;
  auto future =
      bexec::spawn_future(async_stop_sender{child_state}, scope.get_token());
  ASSERT_TRUE(child_state.started);

  bexec::inplace_stop_source stop_source;
  stoppable_future_receiver receiver;
  receiver.stop_token = stop_source.get_token();
  auto state = receiver.state;
  auto operation = bexec::connect(std::move(future), std::move(receiver));
  bexec::start(operation);

  stop_source.request_stop();
  EXPECT_EQ(state->signal, signal_kind::stopped);

  child_state.check_stop(child_state.operation);
  EXPECT_TRUE(child_state.stop_requested);
  child_state.complete(child_state.operation);
  EXPECT_TRUE(child_state.destroyed);

  scope.close();
  bexec::run_loop loop;
  env_receiver<scheduler_env> join_receiver;
  join_receiver.env = scheduler_env{loop.get_scheduler()};
  auto join_state = join_receiver.state;
  auto join_operation = connect_join(scope, std::move(join_receiver));
  bexec::start(join_operation);
  EXPECT_EQ(join_state->signal, signal_kind::value);
}

TEST(basic, counting_scope_destruction_enforces_lifecycle) {
  EXPECT_DEATH(
      {
        std::optional<bexec::simple_counting_scope::association> association;
        {
          bexec::simple_counting_scope scope;
          association.emplace(scope.get_token().try_associate());
        }
      },
      "");

  EXPECT_DEATH(
      {
        std::optional<bexec::counting_scope::association> association;
        {
          bexec::counting_scope scope;
          association.emplace(scope.get_token().try_associate());
        }
      },
      "");
}

TEST(basic, future_retains_the_child_through_delivery_on_either_side) {
  struct receiver {
    lifetime_state& child;
    bool& delivered;
    void set_value() noexcept {
      EXPECT_FALSE(child.destroyed);
      delivered = true;
    }
    void set_stopped() noexcept { ADD_FAILURE(); }
  };

  for (bool ready : {false, true}) {
    bexec::simple_counting_scope scope;
    lifetime_state child;
    auto future =
        bexec::spawn_future(lifetime_sender{child}, scope.get_token());
    bool delivered = false;
    if (ready) child.complete(child.operation);
    auto op = bexec::connect(std::move(future), receiver{child, delivered});
    bexec::start(op);
    if (!ready) child.complete(child.operation);
    EXPECT_TRUE(delivered);
    EXPECT_TRUE(child.destroyed);
    scope.close();
  }
}

TEST(basic, abandoning_a_ready_future_releases_its_child) {
  bexec::simple_counting_scope scope;
  lifetime_state child;
  {
    auto future =
        bexec::spawn_future(lifetime_sender{child}, scope.get_token());
    child.complete(child.operation);
    EXPECT_FALSE(child.destroyed);
  }
  EXPECT_TRUE(child.destroyed);
  scope.close();
}

namespace {
// Let registration finish while the new callback is already forwarding stop.
struct racing_token {
  bexec::inplace_stop_source& source;
  std::jthread& cancel;
  stop_window& window;
  bool stop_requested() const noexcept { return source.stop_requested(); }

  template <class F>
  struct callback_type {
    bexec::inplace_stop_callback<F> registration;
    callback_type(racing_token token, F f)
        : registration(token.source.get_token(), std::move(f)) {
      token.cancel =
          std::jthread([&source = token.source] { source.request_stop(); });
      EXPECT_TRUE(
          token.window.entered.try_acquire_for(std::chrono::seconds(5)));
    }
  };

  racing_token query(bexec::get_stop_token_t) const noexcept { return *this; }
};
}  // namespace

TEST(basic, future_registers_the_consumer_while_stop_is_in_progress) {
  struct receiver {
    racing_token token;
    racing_token get_env() const noexcept { return token; }
    void set_error(std::exception_ptr) noexcept { ADD_FAILURE(); }
    void set_stopped() noexcept { ++token.window.deliveries; }
  };

  bexec::simple_counting_scope scope;
  bexec::inplace_stop_source source;
  stop_window window;
  std::jthread cancel;
  auto future =
      bexec::spawn_future(paused_stop_child{window}, scope.get_token());
  auto op =
      bexec::connect(std::move(future), receiver{{source, cancel, window}});
  bexec::start(op);
  window.complete_child();
  EXPECT_FALSE(window.child_destroyed.load());
  EXPECT_EQ(window.deliveries.load(), 0);
  window.resume.release();
  ASSERT_TRUE(cancel.joinable());
  cancel.join();
  EXPECT_EQ(window.deliveries.load(), 1);
  EXPECT_TRUE(window.child_destroyed.load());
  scope.close();
}

TEST(basic, future_pre_stopped_registration_preserves_ready_results) {
  for (bool ready : {false, true}) {
    bexec::simple_counting_scope s;
    bexec::run_loop q;
    bexec::inplace_stop_source outer;
    stop_trace t;
    auto f =
        bexec::spawn_future(bexec::schedule(q.get_scheduler()), s.get_token());
    using env = decltype(stop_probe{}.get_env());
    static_assert(bexec::completion_signatures_of_t<decltype(f), env>::count_of<
                      bexec::set_error_t>() == 0);
    q.finish();
    if (ready) q.run();
    outer.request_stop();
    auto op = bexec::connect(std::move(f), stop_probe{outer.get_token(), &t});
    bexec::start(op);
    EXPECT_EQ(t.result, ready ? signal_kind::value : signal_kind::stopped);
    if (!ready) q.run();
    EXPECT_EQ(t.count, 1);
    s.close();
  }
}

namespace {
// The combined token registers via a named base token, unlike direct use.
struct overload_token {
  bool stop_requested() const noexcept { return false; }
  template <class Fn>
  struct callback_type {
    callback_type(const overload_token&, Fn) noexcept {}
    callback_type(overload_token&, Fn) { throw std::bad_alloc{}; }
  };
};
struct overload_env {
  overload_token query(bexec::get_stop_token_t) const noexcept { return {}; }
};
struct overload_receiver : any_receiver {
  overload_env get_env() const noexcept { return {}; }
};
}  // namespace

TEST(basic, counting_scope_uses_combined_token_for_registration_errors) {
  bexec::counting_scope scope;
  auto token = scope.get_token();
  auto future = bexec::spawn_future(bexec::just(), token);
  using plain =
      bexec::completion_signatures_of_t<decltype(future), overload_env>;
  static_assert(plain::count_of<bexec::set_error_t>() == 0);
  // Detached work has no receiver for a registration error.
  static_assert(!std::is_invocable_v<decltype(bexec::spawn), decltype(future),
                                     decltype(token), overload_env>);
  auto work = bexec::associate(std::move(future), token);
  using wrapped =
      bexec::completion_signatures_of_t<decltype(work), overload_env>;
  static_assert(wrapped::count_of<bexec::set_error_t>() == 1);
  auto state = std::make_shared<shared_state>();
  auto op = bexec::connect(std::move(work), overload_receiver{{state}});
  bexec::start(op);
  ASSERT_TRUE(state->exception);
  EXPECT_THROW(std::rethrow_exception(state->exception), std::bad_alloc);
  scope.close();
}

namespace {
struct callback_then_throw_token {
  bool stop_requested() const noexcept { return true; }
  template <class F>
  struct callback_type {
    callback_type(callback_then_throw_token, F f) {
      f();
      throw std::bad_alloc{};
    }
  };
};
struct callback_then_throw_env {
  auto query(bexec::get_stop_token_t) const noexcept {
    return callback_then_throw_token{};
  }
};
struct registration_probe : any_receiver {
  int* calls;
  callback_then_throw_env get_env() const noexcept { return {}; }
  void set_value() noexcept {
    ++*calls;
    ADD_FAILURE() << "value escaped registration";
  }
  void set_stopped() noexcept {
    ++*calls;
    ADD_FAILURE() << "stopped escaped registration";
  }
  void set_error(std::exception_ptr error) noexcept {
    ++*calls;
    state->exception = std::move(error);
  }
};
}  // namespace

TEST(basic,
     future_keeps_consumer_private_when_registration_cancels_then_throws) {
  bexec::simple_counting_scope scope;
  stop_trace child;
  auto future = bexec::spawn_future(until_stop{&child}, scope.get_token());
  int calls = 0;
  auto state = std::make_shared<shared_state>();
  auto op =
      bexec::connect(std::move(future), registration_probe{{state}, &calls});
  bexec::start(op);
  EXPECT_EQ(calls, 1);
  EXPECT_FALSE(child.destroyed_inside);
  ASSERT_TRUE(state->exception);
  EXPECT_THROW(std::rethrow_exception(state->exception), std::bad_alloc);
  scope.close();
  EXPECT_TRUE(bexec::this_thread::sync_wait(scope.join()));
}

TEST(basic, combined_registration_rolls_back_when_the_second_token_throws) {
  for (bool already_stopped : {false, true}) {
    bexec::inplace_stop_source source;
    if (already_stopped) source.request_stop();
    auto token =
        bexec::detail::scope_stop_token{source.get_token(), overload_token{}};
    int calls = 0;
    auto callback = [&]() noexcept { ++calls; };
    using registration = decltype(token)::callback_type<decltype(callback)>;
    EXPECT_THROW((void)registration(token, callback), std::bad_alloc);
    // A failed second registration must leave no callback on the first source.
    source.request_stop();
    EXPECT_EQ(calls, already_stopped ? 1 : 0);
  }
}

TEST(basic, two_already_stopped_tokens_invoke_the_callback_once) {
  bexec::inplace_stop_source first, second;
  first.request_stop();
  second.request_stop();
  auto token =
      bexec::detail::scope_stop_token{first.get_token(), second.get_token()};
  int calls = 0;
  auto callback = [&]() noexcept { ++calls; };
  decltype(token)::callback_type<decltype(callback)> registration{token,
                                                                  callback};
  EXPECT_EQ(calls, 1);
}

TEST(basic, empty_and_closed_associations_cannot_extend_the_scope) {
  bexec::counting_scope scope;
  auto first = scope.get_token().try_associate();
  auto second = first.try_associate();
  ASSERT_TRUE(second);
  auto owner = std::move(second);
  EXPECT_FALSE(second.try_associate());
  scope.close();
  EXPECT_FALSE(first.try_associate());
  EXPECT_FALSE(owner.try_associate());
}

}  // namespace bexec_tests
