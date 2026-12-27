/**
 * @file tests/basic/on.cpp
 * @brief Basic starts_on scheduling tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <bexec/counting_scope.hpp>
#include <bexec/just.hpp>
#include <bexec/on.hpp>
#include <bexec/repeat_until.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/when_all.hpp>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <variant>

#include "test_support.hpp"

namespace bexec_tests {

namespace {
struct inline_scheduler {
  auto schedule() const noexcept { return bexec::just(); }
  bool operator==(const inline_scheduler&) const = default;
};

struct status_scheduler {
  std::error_code status;
  auto schedule() const noexcept { return bexec::just(status); }
  bool operator==(const status_scheduler&) const = default;
};

struct data_scheduler {
  auto schedule() const noexcept { return bexec::just(1); }
  bool operator==(const data_scheduler&) const = default;
};
static_assert(!std::invocable<bexec::starts_on_t, data_scheduler,
                              decltype(bexec::just())>);
static_assert(
    !std::invocable<bexec::on_t, data_scheduler, decltype(bexec::just())>);

// The factory accepts this scheduler. The actual environment gives its
// schedule sender a data payload, which a scheduling step cannot consume.
struct env_data_scheduler {
  struct sender {
    using completion_signatures =
        bexec::completion_signatures<bexec::set_value_t()>;
    template <class Self, class Env>
    static consteval auto get_completion_signatures() {
      if constexpr (requires(const Env& env) { bexec::get_scheduler(env); }) {
        return bexec::completion_signatures<bexec::set_value_t(int)>{};
      } else {
        return completion_signatures{};
      }
    }
    template <class R>
    auto connect(R r) const noexcept {
      if constexpr (requires { bexec::get_scheduler(bexec::get_env(r)); }) {
        return bexec::connect(bexec::just(1), std::move(r));
      } else {
        return bexec::connect(bexec::just(), std::move(r));
      }
    }
  };
  auto schedule() const noexcept { return sender{}; }
  bool operator==(const env_data_scheduler&) const = default;
};

struct with_scheduler : any_receiver {
  auto get_env() const noexcept {
    return bexec::env_with_scheduler{inline_scheduler{}};
  }
};

using starts = decltype(bexec::starts_on(env_data_scheduler{}, bexec::just()));
using round_trip = decltype(bexec::on(env_data_scheduler{}, bexec::just()));
static_assert(std::invocable<bexec::connect_t, starts, any_receiver>);
static_assert(!std::invocable<bexec::connect_t, starts, with_scheduler>);
static_assert(!std::invocable<bexec::connect_t, round_trip, with_scheduler>);

struct metadata_only {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t()>;
};

struct metadata_scheduler {
  auto schedule() const noexcept { return metadata_only{}; }
  bool operator==(const metadata_scheduler&) const = default;
};

struct unbound_only : metadata_only {
  template <class Self, class Env>
  static consteval auto get_completion_signatures() {}
};

TEST(basic, scheduling_checks_each_step_before_forming_storage) {
  using env = decltype(with_scheduler{}.get_env());
  using no_return = env_receiver<bexec::env_with_scheduler<metadata_scheduler>>;
  using join = decltype(std::declval<bexec::simple_counting_scope&>().join());
  using work = decltype(bexec::just());

  auto check = []<class Sender>(Sender sender) {
    using group = decltype(bexec::when_all(std::move(sender)));
    static_assert(bexec::sender_in<Sender, env>);
    static_assert(bexec::sender_in<group, env>);
    static_assert(!bexec::sender_to<Sender, with_scheduler>);
    static_assert(!bexec::sender_to<const Sender&, with_scheduler>);
    static_assert(!bexec::sender_to<group, with_scheduler>);
  };
  check(bexec::starts_on(inline_scheduler{}, metadata_only{}));
  check(bexec::on(inline_scheduler{}, metadata_only{}));
  check(bexec::starts_on(metadata_scheduler{}, work{}));
  check(bexec::on(metadata_scheduler{}, work{}));
  using returning = decltype(bexec::on(inline_scheduler{}, work{}));
  static_assert(bexec::sender_to<returning, with_scheduler>);
  static_assert(!bexec::sender_to<returning, no_return>);
  static_assert(!bexec::sender_to<join, no_return>);
}

TEST(basic, scheduling_rejects_invalid_environment_signatures) {
  using env = decltype(with_scheduler{}.get_env());
  static_assert(!bexec::sender_in<starts, env>);
  static_assert(!bexec::sender_in<round_trip, env>);
  using start = decltype(bexec::starts_on(inline_scheduler{}, unbound_only{}));
  using back = decltype(bexec::on(inline_scheduler{}, unbound_only{}));
  static_assert(!bexec::sender_in<start, env>);
  static_assert(!bexec::sender_in<back, env>);

  using invalid_return = bexec::env_with_scheduler<data_scheduler>;
  using returning = decltype(bexec::on(inline_scheduler{}, bexec::just()));
  using join = decltype(std::declval<bexec::simple_counting_scope&>().join());
  static_assert(!bexec::sender_in<returning, invalid_return>);
  static_assert(!bexec::sender_in<join, invalid_return>);
}

struct failed_return_scheduler {
  auto schedule() const noexcept { return bexec::just_error(17); }
  bool operator==(const failed_return_scheduler&) const = default;
};
}  // namespace

TEST(basic, on_declares_the_return_scheduler_error) {
  struct receiver : any_receiver {
    auto get_env() const noexcept {
      return bexec::env_with_scheduler{failed_return_scheduler{}};
    }
    using any_receiver::set_error;
    void set_error(int error) noexcept {
      state->signal = signal_kind::error;
      state->int_value = error;
    }
  };
  bexec::run_loop target;
  auto work = bexec::on(target.get_scheduler(), bexec::just(42));
  receiver out;
  using signals = bexec::completion_signatures_of_t<decltype(work),
                                                    decltype(out.get_env())>;
  EXPECT_EQ(signals::count_of<bexec::set_error_t>(), 2u);
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  target.finish();
  target.run();
  EXPECT_EQ(out.state->signal, signal_kind::error);
  EXPECT_EQ(out.state->int_value, 17);
}

TEST(basic, scheduling_steps_reject_error_code_values) {
  using work = decltype(bexec::just());
  static_assert(bexec::scheduler<status_scheduler>);
  static_assert(!std::invocable<bexec::starts_on_t, status_scheduler, work>);
  static_assert(!std::invocable<bexec::on_t, status_scheduler, work>);

  using env = bexec::env_with_scheduler<status_scheduler>;
  using returning = decltype(bexec::on(inline_scheduler{}, work{}));
  using join = decltype(std::declval<bexec::counting_scope&>().join());
  static_assert(!bexec::sender_in<returning, env>);
  static_assert(!bexec::sender_in<join, env>);
  static_assert(!bexec::sender_to<returning, env_receiver<env>>);
  static_assert(!bexec::sender_to<join, env_receiver<env>>);
}

TEST(basic, starts_on_preserves_an_error_code_from_the_child) {
  const auto ec = std::make_error_code(std::errc::operation_canceled);
  auto work = bexec::starts_on(inline_scheduler{},
                               bexec::schedule(status_scheduler{ec}));
  static_assert(std::same_as<bexec::error_types_of_t<decltype(work)>,
                             std::variant<std::exception_ptr>>);
  struct receiver {
    std::error_code& value;
    void set_value(std::error_code status) noexcept { value = status; }
    void set_error(std::exception_ptr) noexcept { ADD_FAILURE(); }
  };
  std::error_code observed;
  auto op = bexec::connect(std::move(work), receiver{observed});
  bexec::start(op);
  EXPECT_EQ(observed, ec);
}

TEST(basic, starts_on_defers_source_start) {
  bexec::run_loop loop;
  auto state = std::make_shared<shared_state>();
  auto sender = bexec::starts_on(loop.get_scheduler(), bexec::just(42));
  auto operation = bexec::connect(std::move(sender), any_receiver{state});

  bexec::start(operation);
  EXPECT_EQ(state->signal, signal_kind::none);
  loop.finish();
  loop.run();
  EXPECT_EQ(state->signal, signal_kind::value);
  EXPECT_EQ(state->int_value, 42);
}

TEST(basic, starts_on_schedule_connect_throws) {
  auto state = std::make_shared<shared_state>();
  auto sender = bexec::starts_on(throwing_schedule_scheduler{}, bexec::just(1));
  auto op = bexec::connect(std::move(sender), any_receiver{state});
  bexec::start(op);
  EXPECT_EQ(state->signal, signal_kind::error);
  EXPECT_TRUE(static_cast<bool>(state->exception));
}

TEST(basic, on_failed_return_connection_reports_error) {
  struct receiver : any_receiver {
    throwing_schedule_scheduler get_scheduler() const noexcept { return {}; }
    auto get_env() const noexcept {
      return bexec::env_with_scheduler{get_scheduler(), bexec::empty_env{}};
    }
  };
  bexec::run_loop target;
  auto state = std::make_shared<shared_state>();
  auto op = bexec::connect(bexec::on(target.get_scheduler(), bexec::just()),
                           receiver{{state}});
  bexec::start(op);
  target.finish();
  target.run();
  EXPECT_TRUE(state->exception);
}

namespace {
struct scheduler_aware_child {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t()>;

  template <class Self, class Env>
  static consteval auto get_completion_signatures() {
    if constexpr (requires(const Env& env) { bexec::get_scheduler(env); }) {
      return bexec::completion_signatures<bexec::set_error_t(int)>{};
    } else {
      return completion_signatures{};
    }
  }

  template <class Receiver>
  auto connect(Receiver r) const noexcept {
    if constexpr (requires { bexec::get_scheduler(bexec::get_env(r)); }) {
      return bexec::connect(bexec::just_error(7), std::move(r));
    } else {
      return bexec::connect(bexec::just(), std::move(r));
    }
  }
};
}  // namespace

TEST(basic, starts_on_child_sees_the_target_scheduler) {
  bexec::run_loop loop;
  auto work = bexec::starts_on(loop.get_scheduler(), scheduler_aware_child{});
  using signals =
      bexec::completion_signatures_of_t<decltype(work), bexec::empty_env>;
  static_assert(signals::count_of<bexec::set_value_t>() == 0);
  static_assert(signals::count_of<bexec::set_error_t>() == 2);
  any_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  loop.finish();
  loop.run();
  EXPECT_EQ(out.state->signal, signal_kind::error);
  EXPECT_FALSE(out.state->exception);
}

TEST(basic, stored_completions_have_owned_signatures) {
  struct sender {
    using completion_signatures =
        bexec::completion_signatures<bexec::set_value_t(const int&),
                                     bexec::set_error_t(int&),
                                     bexec::set_error_t(const int&)>;
  };

  using scheduler = bexec::run_loop::scheduler;
  using env = bexec::env_with_scheduler<scheduler>;
  using scheduled = bexec::on_sender<scheduler, sender>;
  static_assert(std::same_as<bexec::value_types_of_t<scheduled, env>,
                             std::variant<std::tuple<int>>>);
  static_assert(std::same_as<bexec::error_types_of_t<scheduled, env>,
                             std::variant<int, std::exception_ptr>>);

  using repeated = decltype(bexec::repeat_until(
      []() noexcept { return sender{}; }, []() noexcept { return true; }));
  static_assert(
      std::same_as<bexec::error_types_of_t<repeated, env>, std::variant<int>>);
}

namespace {
struct staged_receiver : any_receiver {
  bexec::run_loop::scheduler back;
  auto get_env() const noexcept { return bexec::env_with_scheduler{back}; }
};
}  // namespace

TEST(basic, on_constructs_borrowed_completions_in_the_return_slot) {
  auto check = [](auto child, signal_kind expected) {
    bexec::run_loop target, back;
    staged_receiver out{{}, back.get_scheduler()};
    auto op = bexec::connect(bexec::on(target.get_scheduler(), child), out);
    bexec::start(op);
    target.finish();
    target.run();
    EXPECT_EQ(out.state->signal, signal_kind::none);
    back.finish();
    back.run();
    EXPECT_EQ(out.state->signal, expected);
    EXPECT_FALSE(out.state->exception);
  };
  check(borrowed_completion<bexec::set_value_t>{}, signal_kind::value);
  check(borrowed_completion<bexec::set_error_t>{}, signal_kind::error);
}

namespace {
struct stopped_scheduler {
  auto schedule() const noexcept { return bexec::just_stopped(); }
  bool operator==(const stopped_scheduler&) const = default;
};

struct bad_error_sender {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_error_t(throwing_value)>;

  template <class Receiver>
  struct operation {
    Receiver out;
    void start() noexcept {
      bexec::set_error(std::move(out), throwing_value{});
    }
  };
  template <class Receiver>
  auto connect(Receiver out) const noexcept {
    return operation<Receiver>{std::move(out)};
  }
};
}  // namespace

TEST(basic, on_stages_an_error_storage_exception_for_return) {
  bexec::run_loop target, back;
  auto state = std::make_shared<shared_state>();
  auto work = bexec::on(target.get_scheduler(), bad_error_sender{});
  auto op = bexec::connect(std::move(work),
                           staged_receiver{{state}, back.get_scheduler()});
  bexec::start(op);
  target.finish();
  target.run();
  EXPECT_EQ(state->signal, signal_kind::none);
  back.finish();
  back.run();
  ASSERT_TRUE(state->exception);
  EXPECT_THROW(std::rethrow_exception(state->exception), std::runtime_error);
}

TEST(basic, on_return_stop_replaces_an_already_stored_error) {
  struct receiver : any_receiver {
    auto get_env() const noexcept {
      return bexec::env_with_scheduler{stopped_scheduler{}};
    }
  };
  bexec::run_loop target;
  auto work = bexec::on(target.get_scheduler(), bexec::just_error(1));
  receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  target.finish();
  target.run();
  EXPECT_EQ(out.state->signal, signal_kind::stopped);
}

}  // namespace bexec_tests
