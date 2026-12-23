/**
 * @file tests/basic/let.cpp
 * @brief Tests the let sender adaptors.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-15
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Exercises let_value, let_error, and let_stopped replacement semantics,
 * forwarding behavior, exception-to-error conversion, move-only values, and
 * support for non-movable operation states.
 */

#include <bexec/just.hpp>
#include <bexec/let.hpp>
#include <bexec/operation_state.hpp>
#include <bexec/receiver.hpp>
#include <bexec/run_loop.hpp>
#include <bexec/scheduler.hpp>
#include <bexec/sender.hpp>
#include <bexec/then.hpp>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "test_support.hpp"

namespace bexec_tests {

// Type-level extraction: a noexcept let fn omits set_error(std::exception_ptr).
using nothrow_let =
    decltype(bexec::just(1) |
             bexec::let_value([](int v) noexcept { return bexec::just(v); }));
static_assert(
    bexec::completion_signatures_of_t<nothrow_let>::template count_of<
        bexec::set_error_t>() == 0,
    "noexcept let_value fn must not declare set_error(exception_ptr)");
using throwing_let = decltype(bexec::just(1) | bexec::let_value([](int) {
                                return bexec::just(2);
                              }));
static_assert(bexec::completion_signatures_of_t<
                  throwing_let>::template count_of<bexec::set_error_t>() == 1,
              "throwing let_value fn must declare set_error(exception_ptr)");

namespace {

class non_movable_value_sender {
 public:
  using completion_signatures =
      bexec::completion_signatures<bexec::set_value_t(int)>;

  explicit non_movable_value_sender(int value) : value_(value) {}

  template <class Receiver>
  class operation {
   public:
    operation(int value, Receiver receiver)
        : value_(value), receiver_(std::move(receiver)) {}

    operation(const operation&) = delete;
    operation& operator=(const operation&) = delete;
    operation(operation&&) = delete;
    operation& operator=(operation&&) = delete;

    void start() noexcept { bexec::set_value(std::move(receiver_), value_); }

   private:
    int value_;
    Receiver receiver_;
  };

  template <class Receiver>
  auto connect(Receiver receiver) && {
    return operation<Receiver>{value_, std::move(receiver)};
  }

 private:
  int value_;
};

}  // namespace

TEST(basic, let_replacement_paths) {
  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::let_value(
        bexec::just(2), [](int value) { return bexec::just(value + 3); });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 5);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender =
        bexec::just(1, 2) | bexec::let_value([](int first, int second) {
          return bexec::just(first + second);
        });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 3);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just_error(7) | bexec::let_value([](int value) {
                    return bexec::just(value + 1);
                  });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::error);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender =
        bexec::just_stopped() | bexec::let_value([] { return bexec::just(1); });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::stopped);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just_error(std::string{"failed"}) |
                  bexec::let_error([](std::string value) {
                    return bexec::just(static_cast<int>(value.size()));
                  });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 6);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just(11) | bexec::let_error([](std::exception_ptr) {
                    return bexec::just(0);
                  });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 11);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just_stopped() |
                  bexec::let_stopped([] { return bexec::just(23); });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 23);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just_error(5) |
                  bexec::let_stopped([] { return bexec::just(0); });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::error);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just(1) | bexec::let_value([](int) {
                    throw std::runtime_error("boom");
                    return bexec::just(2);
                  });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::error);
    EXPECT_TRUE(static_cast<bool>(state->exception));
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just(std::make_unique<int>(41)) |
                  bexec::let_value([](std::unique_ptr<int> value) {
                    ++*value;
                    return bexec::just(std::move(value));
                  });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 42);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just(std::make_unique<int>(20), 2) |
                  bexec::let_value([](std::unique_ptr<int> value, int extra) {
                    *value += extra;
                    return bexec::just(std::move(value));
                  });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 22);
  }

  {
    auto state = std::make_shared<shared_state>();
    auto sender = non_movable_value_sender{9} | bexec::let_value([](int value) {
                    return non_movable_value_sender{value + 1};
                  });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 10);
  }

  {
    bexec::run_loop loop;
    auto state = std::make_shared<shared_state>();
    auto sender = bexec::just(4) | bexec::let_value([&](int value) {
                    return bexec::schedule(loop.get_scheduler()) |
                           bexec::then([value] { return value + 6; });
                  });
    auto operation = bexec::connect(std::move(sender), any_receiver{state});

    bexec::start(operation);
    EXPECT_EQ(state->signal, signal_kind::none);
    loop.finish();
    loop.run();
    EXPECT_EQ(state->signal, signal_kind::value);
    EXPECT_EQ(state->int_value, 10);
  }
}

TEST(basic, let_value_fn_noexcept) {
  auto state = std::make_shared<shared_state>();
  auto sender = bexec::just(1) | bexec::let_value([](int v) noexcept {
                  return bexec::just(v + 1);
                });
  auto op = bexec::connect(std::move(sender), any_receiver{state});
  bexec::start(op);
  EXPECT_EQ(state->signal, signal_kind::value);
  EXPECT_EQ(state->int_value, 2);
}

TEST(basic, let_value_fn_throws) {
  auto state = std::make_shared<shared_state>();
  auto sender =
      bexec::just(1) | bexec::let_value([](int) -> bexec::just_sender<int> {
        throw std::runtime_error("let fn");
      });
  auto op = bexec::connect(std::move(sender), any_receiver{state});
  bexec::start(op);
  EXPECT_EQ(state->signal, signal_kind::error);
  EXPECT_TRUE(static_cast<bool>(state->exception));
}

TEST(basic, let_value_selects_the_child_operation_for_the_receiver_env) {
  const auto work =
      bexec::let_value(env_value_sender{},
                       [](auto value) noexcept { return bexec::just(value); });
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

}  // namespace bexec_tests
