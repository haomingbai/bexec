/**
 * @file tests/basic/repeat_until.cpp
 * @brief Tests the repeat_until sender algorithm.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Verifies repeated synchronous work, error and stopped propagation,
 * cancellation checks, and scheduler-based asynchronous repetition.
 */

#include <bexec/just.hpp>
#include <bexec/let.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/repeat_until.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/scheduler.hpp>
#include <bexec/sender.hpp>
#include <bexec/then.hpp>
#include <bexec/when_all.hpp>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <variant>

#include "test_support.hpp"

namespace bexec_tests {

// Type-level extraction: a noexcept factory + noexcept predicate with nothrow
// child value/error storage declares no set_error(std::exception_ptr); a
// throwing predicate or factory keeps it.
using nothrow_repeat = decltype(bexec::repeat_until(
    []() noexcept { return bexec::just(1); }, []() noexcept { return true; }));
static_assert(
    bexec::completion_signatures_of_t<nothrow_repeat>::template count_of<
        bexec::set_error_t>() == 0,
    "noexcept repeat_until must not declare set_error(exception_ptr)");
using throwing_predicate_repeat = decltype(bexec::repeat_until(
    []() noexcept { return bexec::just(1); }, []() -> bool { throw 1; }));
static_assert(
    bexec::completion_signatures_of_t<
        throwing_predicate_repeat>::template count_of<bexec::set_error_t>() ==
        1,
    "throwing predicate repeat_until must declare set_error(exception_ptr)");
using throwing_factory_repeat =
    decltype(bexec::repeat_until([]() -> bexec::just_sender<int> { throw 1; },
                                 []() noexcept { return true; }));
static_assert(
    bexec::completion_signatures_of_t<
        throwing_factory_repeat>::template count_of<bexec::set_error_t>() == 1,
    "throwing factory repeat_until must declare set_error(exception_ptr)");

using repeat_factory = decltype([] { return bexec::just(); });
using repeat_predicate = decltype([] { return true; });
static_assert(
    std::invocable<bexec::repeat_until_t, repeat_factory, repeat_predicate>);
static_assert(
    !std::invocable<bexec::repeat_until_t, repeat_predicate, repeat_predicate>);
static_assert(
    !std::invocable<bexec::repeat_until_t, repeat_factory, decltype([] {})>);
static_assert(!std::invocable<bexec::repeat_until_t, int, repeat_predicate>);

namespace {
// A virtual delivery method can be emitted even for the connection used
// only to inspect the exception specification of a child sender.
struct virtual_child {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(int)>;

  template <class Receiver>
  struct operation {
    explicit operation(Receiver out) noexcept : receiver(std::move(out)) {}
    virtual ~operation() = default;
    virtual void start() noexcept {
      (void)bexec::get_env(receiver);
      bexec::set_value(std::move(receiver), 42);
    }
    Receiver receiver;
  };

  template <class Receiver>
  auto connect(Receiver out) const noexcept {
    return operation<Receiver>{std::move(out)};
  }
};

struct reference_child {
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(int)>;

  template <class Receiver>
  auto connect(Receiver r) & noexcept {
    return bexec::connect(bexec::just(1), std::move(r));
  }

  template <class Receiver>
  auto connect(Receiver r) && noexcept {
    return bexec::connect(bexec::just(2), std::move(r));
  }
};
}  // namespace

TEST(basic, virtual_children_support_environment_sensitive_setup_queries) {
  struct env {
    explicit env(int) {}
  };
  struct result {
    unsigned& calls;
    env get_env() const noexcept { return env{1}; }
    void set_value(int n) noexcept {
      EXPECT_EQ(n, 42);
      ++calls;
    }
    void set_stopped() noexcept { ADD_FAILURE(); }
  };
  auto make = []() noexcept { return virtual_child{}; };
  unsigned calls = 0;
  auto direct =
      bexec::connect(bexec::let_value(bexec::just(), make), result{calls});
  bexec::start(direct);
  auto loop = bexec::repeat_until(make, []() noexcept { return true; });
  auto repeated = bexec::connect(std::move(loop), result{calls});
  bexec::start(repeated);
  EXPECT_EQ(calls, 2u);
}

TEST(basic, repeat_until_connects_the_factory_result_as_returned) {
  reference_child child;
  auto work =
      bexec::repeat_until([&]() noexcept -> reference_child& { return child; },
                          []() noexcept { return true; });
  any_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::value);
  EXPECT_EQ(out.state->int_value, 1);
}

TEST(basic, repeat_until_reports_throwing_predicate_conversion) {
  struct decision {
    explicit operator bool() const { throw std::runtime_error("decision"); }
  };
  auto work = bexec::repeat_until([]() noexcept { return bexec::just(1); },
                                  []() noexcept { return decision{}; });
  EXPECT_FALSE(decltype(work)::predicate_nothrow);
  EXPECT_TRUE(decltype(work)::need_exception_ptr);
  any_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  ASSERT_EQ(out.state->signal, signal_kind::error);
  ASSERT_TRUE(out.state->exception);
  EXPECT_THROW(std::rethrow_exception(out.state->exception),
               std::runtime_error);
}

TEST(basic, repeat_until_only_copies_borrowed_completions) {
  auto check = [](auto child, signal_kind expected) {
    auto work = bexec::repeat_until([child]() noexcept { return child; },
                                    []() noexcept { return true; });
    static_assert(!decltype(work)::need_exception_ptr);
    any_receiver out;
    auto op = bexec::connect(std::move(work), out);
    bexec::start(op);
    EXPECT_EQ(out.state->signal, expected);
    EXPECT_FALSE(out.state->exception);
  };
  check(borrowed_completion<bexec::set_value_t>{}, signal_kind::value);
  check(borrowed_completion<bexec::set_error_t>{}, signal_kind::error);
}

TEST(basic, repeat_until_completion_paths) {
  {
    int count = 0;
    auto sender = bexec::repeat_until(
        [&] { return bexec::just() | bexec::then([&] { ++count; }); },
        [&] { return count == 3; });

    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(std::move(sender), any_receiver{state});
    bexec::start(operation);

    EXPECT_EQ(count, 3);
    EXPECT_EQ(state->signal, signal_kind::value);
  }

  {
    int count = 0;
    auto sender = bexec::repeat_until(
        [&] { return bexec::just() | bexec::then([&] { ++count; }); },
        [&] { return count == 10000; });

    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(std::move(sender), any_receiver{state});
    bexec::start(operation);

    EXPECT_EQ(count, 10000);
    EXPECT_EQ(state->signal, signal_kind::value);
  }

  {
    bexec::run_loop loop;
    int count = 0;
    auto sender = bexec::repeat_until(
        [&] {
          return bexec::schedule(loop.get_scheduler()) |
                 bexec::then([&] { return ++count; });
        },
        [&] { return count == 5; });

    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(std::move(sender), any_receiver{state});
    bexec::start(operation);

    loop.finish();
    loop.run();
    EXPECT_EQ(count, 5);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 5);
  }

  {
    int count = 0;
    auto sender = bexec::repeat_until([&] { return bexec::just(++count); },
                                      [&] { return count == 4; });

    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(std::move(sender), any_receiver{state});
    bexec::start(operation);

    EXPECT_EQ(count, 4);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 4);
  }

  {
    int count = 0;
    auto sender = bexec::repeat_until(
        [&] { return bexec::just(std::make_unique<int>(++count)); },
        [&] { return count == 2; });

    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(std::move(sender), any_receiver{state});
    bexec::start(operation);

    EXPECT_EQ(count, 2);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 2);
  }

  {
    auto sender = bexec::repeat_until(
        [] { return bexec::just_error(std::string{"bad"}); },
        [] { return false; });

    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(std::move(sender), any_receiver{state});
    bexec::start(operation);

    EXPECT_EQ(state->signal, signal_kind::error);
  }

  {
    auto sender = bexec::repeat_until([] { return bexec::just_stopped(); },
                                      [] { return false; });

    auto state = std::make_shared<shared_state>();
    auto operation = bexec::connect(std::move(sender), any_receiver{state});
    bexec::start(operation);

    EXPECT_EQ(state->signal, signal_kind::stopped);
  }
}

// Covers the predicate-throwing branch of process_one(value_completion<Tuple>&)
// in detail/repeat_until.hpp: when the predicate is not statically nothrow
// invocable, its invocation is wrapped in try/catch and any exception is
// forwarded downstream as set_error(std::exception_ptr).
TEST(basic, repeat_until_predicate_throws) {
  auto state = std::make_shared<shared_state>();
  auto sender =
      bexec::repeat_until([] { return bexec::just(1); },
                          []() -> bool { throw std::runtime_error("pred"); });

  auto op = bexec::connect(std::move(sender), any_receiver{state});
  bexec::start(op);

  EXPECT_EQ(state->signal, signal_kind::error);
  EXPECT_TRUE(static_cast<bool>(state->exception));
}

// Covers the factory-throwing branch of drain(): the try/catch around the
// factory invocation and child connect in detail/repeat_until.hpp:238-260.
// The exception is forwarded downstream as set_error(std::exception_ptr).
TEST(basic, repeat_until_factory_throws) {
  auto state = std::make_shared<shared_state>();
  auto sender = bexec::repeat_until(
      []() -> bexec::just_sender<int> { throw std::runtime_error("factory"); },
      []() { return true; });

  auto op = bexec::connect(std::move(sender), any_receiver{state});
  bexec::start(op);

  EXPECT_EQ(state->signal, signal_kind::error);
  EXPECT_TRUE(static_cast<bool>(state->exception));
}

TEST(basic, repeat_until_stores_values_from_the_child_environment) {
  const auto work =
      bexec::repeat_until([]() noexcept { return env_value_sender{}; },
                          []() noexcept { return true; });
  static_assert(
      std::same_as<bexec::value_types_of_t<decltype(work), failing_env>,
                   std::variant<std::tuple<double>>>);
  static_assert(
      std::same_as<bexec::error_types_of_t<decltype(work), failing_env>,
                   bexec::type_list<>>);
  struct receiver : failing_receiver {
    void set_value(double value) noexcept {
      EXPECT_EQ(value, 2.5);
      state->signal = signal_kind::value;
    }
    void set_value(int) = delete;
  };
  receiver out;
  auto op = bexec::connect(work, out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::value);
}

TEST(basic, repeat_until_connects_without_moving_copied_callables) {
  struct factory : borrowed_payload {
    auto operator()() const noexcept { return bexec::just(7); }
  };
  struct done : borrowed_payload {
    bool operator()() const noexcept { return true; }
  };
  struct receiver {
    void set_value(int n) noexcept { EXPECT_EQ(n, 7); }
    void set_stopped() noexcept { ADD_FAILURE(); }
  };
  const factory make;
  const done stop;
  const auto work = bexec::repeat_until(make, stop);
  static_assert(noexcept(bexec::repeat_until(make, stop)));
  static_assert(noexcept(bexec::connect(work, receiver{})));
  static_assert(!noexcept(bexec::connect(
      std::declval<std::remove_const_t<decltype(work)>>(), receiver{})));
  auto op = bexec::connect(work, receiver{});
  bexec::start(op);
}

TEST(basic, repeat_until_composes_in_when_all_without_an_error_channel) {
  auto work = bexec::repeat_until([]() noexcept { return bexec::just(42); },
                                  []() noexcept { return true; });
  any_receiver out;
  static_assert(noexcept(bexec::connect(std::move(work), std::move(out))));
  auto op = bexec::connect(bexec::when_all(std::move(work)), out);
  bexec::start(op);
  EXPECT_EQ(out.state->signal, signal_kind::value);
  EXPECT_EQ(out.state->int_value, 42);
}

TEST(basic, repeat_until_reports_setup_failure_without_a_child_error_channel) {
  auto work = bexec::repeat_until(
      []() noexcept { return throwing_schedule_scheduler::sender{}; },
      []() noexcept { return true; });
  EXPECT_TRUE((std::same_as<bexec::error_types_of_t<decltype(work)>,
                            std::variant<std::exception_ptr>>));
  any_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  ASSERT_EQ(out.state->signal, signal_kind::error);
  ASSERT_TRUE(out.state->exception);
  EXPECT_THROW(std::rethrow_exception(out.state->exception),
               std::runtime_error);
}

TEST(basic, repeat_until_reports_throwing_child_connection) {
  auto work = bexec::repeat_until([] { return throwing_connect_sender{}; },
                                  []() noexcept { return true; });
  any_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  ASSERT_TRUE(out.state->exception);
  EXPECT_THROW(std::rethrow_exception(out.state->exception),
               std::runtime_error);
}

TEST(basic, repeat_until_nothrow_factory_can_report_child_connection_failure) {
  auto work =
      bexec::repeat_until([]() noexcept { return throwing_connect_sender{}; },
                          []() noexcept { return true; });
  static_assert(!decltype(work)::need_exception_ptr);
  static_assert(std::same_as<bexec::error_types_of_t<decltype(work)>,
                             std::variant<std::exception_ptr>>);
  any_receiver out;
  auto op = bexec::connect(std::move(work), out);
  bexec::start(op);
  ASSERT_TRUE(out.state->exception);
  EXPECT_THROW(std::rethrow_exception(out.state->exception),
               std::runtime_error);
}

TEST(basic, repeat_until_observes_stop_before_the_next_factory_call) {
  bexec::inplace_stop_source source;
  int iterations = 0;
  auto work = bexec::repeat_until(
      [&] {
        ++iterations;
        return bexec::just();
      },
      [&] {
        source.request_stop();
        return false;
      });
  auto state = std::make_shared<shared_state>();
  using env = bexec::env_with_stop_token<>;
  auto operation = bexec::connect(
      std::move(work), env_receiver<env>{state, env{source.get_token()}});
  bexec::start(operation);
  EXPECT_EQ(iterations, 1);
  EXPECT_EQ(state->signal, signal_kind::stopped);
}

}  // namespace bexec_tests
