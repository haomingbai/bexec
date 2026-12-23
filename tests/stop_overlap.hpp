/**
 * @file tests/stop_overlap.hpp
 * @brief Coordinate child completion with an active internal stop callback.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <bexec/sender.hpp>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <semaphore>
#include <thread>
#include <utility>

#include "test_support.hpp"

namespace bexec_tests {

// This state outlives both operations. The test thread completes the child
// while a second thread is partway through forwarding the downstream stop.
struct stop_window {
  std::binary_semaphore entered{0};
  std::binary_semaphore resume{0};
  std::function<void()> complete_child;
  std::function<void()> destroy_parent;
  std::atomic<bool> child_destroyed{false};
  std::atomic<int> deliveries{0};
  std::atomic<signal_kind> result{signal_kind::none};
};

struct paused_stop_child {
  stop_window& window;
  using completion_signatures =
      bexec::completion_signatures<bexec::set_stopped_t()>;

  struct pause {
    stop_window& window;
    void operator()() const noexcept {
      window.entered.release();
      // Bound a regression that tries to unregister this callback while
      // complete_child() is still running on the test thread.
      EXPECT_TRUE(window.resume.try_acquire_for(std::chrono::seconds(5)));
    }
  };

  template <class Receiver>
  struct operation {
    stop_window& window;
    Receiver receiver;
    using token = decltype(bexec::get_stop_token(bexec::get_env(receiver)));
    std::optional<typename token::template callback_type<pause>> registration;

    void start() noexcept {
      window.complete_child = [this] {
        bexec::set_stopped(std::move(receiver));
      };
      registration.emplace(bexec::get_stop_token(bexec::get_env(receiver)),
                           pause{window});
    }
    ~operation() { window.child_destroyed = true; }
  };

  template <class Receiver>
  auto connect(Receiver r) && noexcept {
    return operation<Receiver>{window, std::move(r), {}};
  }
};

struct destroying_receiver {
  stop_window& window;
  bexec::inplace_stop_token token;
  auto get_env() const noexcept { return bexec::env_with_stop_token{token}; }

  void finish(signal_kind result) noexcept {
    window.result = result;
    if (++window.deliveries == 1) window.destroy_parent();
  }
  void set_value() noexcept { finish(signal_kind::value); }
  template <class Error>
  void set_error(Error&&) noexcept {
    finish(signal_kind::error);
  }
  void set_stopped() noexcept { finish(signal_kind::stopped); }
};

template <class Sender, class Trigger>
void check_destroy_on_stop(Sender work, stop_window& window, Trigger trigger) {
  bexec::inplace_stop_source outer;
  destroying_receiver out{window, outer.get_token()};
  using operation = decltype(bexec::connect(std::move(work), out));
  std::unique_ptr<operation> parent(
      new operation(bexec::connect(std::move(work), out)));
  window.destroy_parent = [&] { parent.reset(); };
  bexec::start(*parent);

  trigger(outer);
  EXPECT_EQ(window.deliveries.load(), 1);
  EXPECT_EQ(window.result.load(), signal_kind::stopped);
  EXPECT_FALSE(parent);
}

// Both abandoning a future and requesting stop can synchronously enter
// the child's callback. Keep it on the stack until completion returns.
template <class Request>
void complete_during_stop(stop_window& window, Request request) {
  std::jthread cancel(std::move(request));
  const bool entered = window.entered.try_acquire_for(std::chrono::seconds(5));
  if (!entered) {
    // Drain even on failure so a pending child cannot hold up scope.join().
    window.resume.release();
    cancel.join();
    if (!window.child_destroyed.load()) window.complete_child();
    FAIL() << "internal stop callback did not run";
  }
  window.complete_child();
  EXPECT_EQ(window.deliveries.load(), 0);
  EXPECT_FALSE(window.child_destroyed.load());
  window.resume.release();
}

template <class Sender>
void check_stop_overlap(Sender work, stop_window& window) {
  check_destroy_on_stop(std::move(work), window, [&](auto& outer) {
    complete_during_stop(window, [&] { outer.request_stop(); });
  });
  EXPECT_TRUE(window.child_destroyed.load());
}

}  // namespace bexec_tests
