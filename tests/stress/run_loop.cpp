/**
 * @file tests/stress/run_loop.cpp
 * @brief Multi-producer run-loop stress tests.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-06-18
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 */

#include <atomic>
#include <barrier>
#include <bexec/run_loop.hpp>
#include <bexec/scheduler.hpp>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <semaphore>
#include <thread>
#include <vector>

#include "test_support.hpp"

namespace bexec_tests {
namespace {

struct atomic_count_receiver {
  std::atomic<int>* count{};

  void set_value() noexcept { count->fetch_add(1, std::memory_order_relaxed); }
  template <class Error>
  void set_error(Error&&) noexcept {}
  void set_stopped() noexcept {}
};

}  // namespace

TEST(stress, run_loop_multi_producer_queue) {
  bexec::run_loop loop;
  std::atomic<int> completed{0};
  auto sender = bexec::schedule(loop.get_scheduler());
  using operation_type =
      decltype(bexec::connect(sender, atomic_count_receiver{&completed}));

  const int thread_count = 8;
  const int operations_per_thread = stress_iterations(1000);
  std::mutex operations_mutex;
  std::vector<std::unique_ptr<operation_type>> operations;
  operations.reserve(
      static_cast<std::size_t>(thread_count * operations_per_thread));

  std::thread runner([&] { loop.run(); });
  std::vector<std::thread> producers;
  for (int thread_index = 0; thread_index != thread_count; ++thread_index) {
    producers.emplace_back([&] {
      for (int index = 0; index != operations_per_thread; ++index) {
        auto operation = std::make_unique<operation_type>(
            loop, atomic_count_receiver{&completed});
        operation_type* raw_operation = operation.get();
        {
          std::lock_guard lock(operations_mutex);
          operations.push_back(std::move(operation));
        }
        bexec::start(*raw_operation);
      }
    });
  }

  for (auto& producer : producers) {
    producer.join();
  }
  loop.finish();
  runner.join();
  EXPECT_EQ(completed.load(std::memory_order_relaxed),
            thread_count * operations_per_thread);
}

// Release both threads at the end of the last callback. The consumer may
// still be draining or may reach its next wait before finish() publishes.
// This does not force a particular interleaving inside the wait protocol.
TEST(stress, run_loop_finish_races_last_item) {
  struct rendezvous {
    std::barrier<>* gate;
    void set_value() noexcept { gate->arrive_and_wait(); }
    void set_stopped() noexcept { ADD_FAILURE(); }
  };
  for (int i = 0; i < stress_iterations(128); ++i) {
    bexec::run_loop loop;
    std::barrier gate(2);
    auto op = bexec::connect(bexec::schedule(loop.get_scheduler()),
                             rendezvous{&gate});
    bexec::start(op);
    std::thread runner([&] { loop.run(); });
    gate.arrive_and_wait();
    loop.finish();
    runner.join();
  }
}

TEST(stress, run_loop_empty_queue_wakes_for_each_single_enqueue) {
  struct receiver {
    std::binary_semaphore& completed;
    void set_value() noexcept { completed.release(); }
    void set_stopped() noexcept { ADD_FAILURE(); }
  };

  bexec::run_loop loop;
  std::binary_semaphore completed{0};
  auto work = bexec::schedule(loop.get_scheduler());
  using operation = decltype(bexec::connect(work, receiver{completed}));
  std::deque<operation> operations;
  std::thread runner([&] { loop.run(); });

  // Keep exactly one item outstanding. A second publication or finish()
  // could otherwise hide a lost wakeup. Retain every node until run exits.
  const int rounds = stress_iterations(512);
  for (int i = 0; i < rounds; ++i) {
    auto& op = operations.emplace_back(loop, receiver{completed});
    bexec::start(op);
    if (!completed.try_acquire_for(std::chrono::seconds(5))) {
      ADD_FAILURE() << "single enqueue did not wake the consumer in round "
                    << i;
      break;
    }
  }
  loop.finish();
  runner.join();
}

}  // namespace bexec_tests
