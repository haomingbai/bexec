# Usage Guide

Welcome to bexec, a small header-only C++20 sender/receiver concurrency
library inspired by P2300. Everything you need is available from a single
umbrella header: `#include <bexec/bexec.hpp>`.

This guide is arranged as a progressive tutorial. If you are new to the
sender/receiver model, start at the top and work your way down — each chapter
builds naturally on the previous one.

## Your First Pipeline

In bexec, asynchronous work is described as a **sender**, transformed with
**adaptors**, connected to a **receiver**, and kicked off with `start()`:

```cpp
#include <bexec/bexec.hpp>
#include <iostream>

struct print_receiver {
    void set_value(int value) noexcept {
        std::cout << "result: " << value << '\n';
    }
    void set_error(std::exception_ptr) noexcept {
        std::cout << "error\n";
    }
    void set_stopped() noexcept {
        std::cout << "stopped\n";
    }
};

int main() {
    auto work = bexec::just(20)
              | bexec::then([](int x) { return x * 2 + 2; });

    auto op = bexec::connect(std::move(work), print_receiver{});
    bexec::start(op);  // prints: result: 42
}
```

When you just want the result back on the calling thread, `sync_wait` saves
you from writing a receiver by hand:

```cpp
auto result = bexec::this_thread::sync_wait(
    bexec::just(20) | bexec::then([](int x) { return x * 2 + 2; }));

if (result) {
    auto [value] = *result;  // 42
}
```

## Overview

```mermaid
graph TB
    subgraph "Sender Factories"
        JUST["just(values...)"]
        JUST_E["just_error(error)"]
        JUST_S["just_stopped()"]
        SCHED["schedule(scheduler)"]
    end

    subgraph "Completion Adaptors"
        THEN["then(fn)"]
        UPON_E["upon_error(fn)"]
        UPON_S["upon_stopped(fn)"]
        INTO_V["into_variant()"]
    end

    subgraph "Continuation Adaptors"
        LET_V["let_value(fn)"]
        LET_E["let_error(fn)"]
        LET_S["let_stopped(fn)"]
    end

    subgraph "Algorithms"
        WHEN_ALL["when_all(...)"]
        REPEAT["repeat_until(factory, pred)"]
    end

    subgraph "Scheduling"
        RUN_LOOP["run_loop"]
        STARTS_ON["starts_on(sched, sender)"]
        ON["on(sched, sender)"]
        SYNC_WAIT["sync_wait(sender)"]
    end

    subgraph "Scopes"
        SCOPE["counting_scope"]
        ASSOCIATE["associate(sender, token)"]
        SPAWN["spawn(sender, token)"]
        SPAWN_F["spawn_future(sender, token)"]
    end

    subgraph "Infrastructure"
        CONNECT["connect(sender, receiver)"]
        START["start(op)"]
        ENV["get_env / query"]
        STOP["inplace_stop_*"]
    end

    subgraph "Coroutines"
        TASK["task<T> / generator<T><br/>co_await sender"]
    end

    JUST --> THEN
    JUST --> LET_V
    SCHED --> STARTS_ON
    SCHED --> ON
    THEN --> WHEN_ALL
    LET_V --> WHEN_ALL
    STARTS_ON --> SYNC_WAIT
    SCOPE --> ASSOCIATE
    SCOPE --> SPAWN
    SCOPE --> SPAWN_F
    CONNECT --> START
    ENV --> THEN
    ENV --> WHEN_ALL
    STOP --> ENV
    STOP --> WHEN_ALL
    STOP --> SCOPE
```

## Tutorial Path

### Part 1: Core Building Blocks

1. [Basic Sender/Receiver](basic-sender-receiver.md) — Understand the
   connect/start lifecycle, write a custom receiver, and learn the lifetime
   rules.
2. [Sender Factories](sender-factories.md) — Create immediate senders with
   `just`, `just_error`, and `just_stopped`.
3. [Completion Adaptors](completion-adaptors.md) — Transform values, recover
   from errors, handle cancellation, and normalize multiple value shapes with
   `then`, `upon_error`, `upon_stopped`, and `into_variant`.
4. [Let Adaptors](let-adaptors.md) — Chain dynamic senders, handle async
   recovery, and fan out work with `let_value`, `let_error`, and `let_stopped`.

### Part 2: Execution And Concurrency

5. [Scheduling](scheduling.md) — Run work on a `run_loop`, move between
   schedulers with `starts_on` and `on`, and wait synchronously with
   `sync_wait`.
6. [Algorithms](algorithms.md) — Run work concurrently with `when_all` /
   `when_all_with_variant`, and loop sequentially with `repeat_until`.
7. [Stop Tokens](stop-tokens.md) — Wire cooperative cancellation with
   `inplace_stop_source`, `inplace_stop_token`, and `inplace_stop_callback`.
8. [Environments](environments.md) — Pass stop tokens, allocators, and
   schedulers down a sender graph with `get_env` and `query`.
9. [Counting Scopes](counting-scopes.md) — Track dynamic lifetime with
   `simple_counting_scope`, `counting_scope`, `associate`, `spawn`, and
   `spawn_future`.

### Part 3: Coroutines And Generic Code

10. [Coroutines](coroutines.md) — Await senders inside `task<T>`, build custom
    promises with `with_awaitable_senders`, and iterate lazily with
    `generator<T>`.
11. [Concepts And Metadata](concepts-and-metadata.md) — Constrain generic
    templates and inspect completion signatures at compile time.

## Other Documentation

- [README.md](../../README.md) — Project overview, build instructions, and scope
- [design/](../design/index.md) — Architecture, protocol specs, and design rationale
- [maintenance.md](../maintenance.md) — Code layout, naming conventions, and contributor guide
