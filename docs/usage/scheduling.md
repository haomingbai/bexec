# Scheduling

[← Let Adaptors](let-adaptors.md) · [Usage Guide](index.md) · [Next: Algorithms →](algorithms.md)

Senders themselves do not dictate *where* work runs — schedulers do. This
chapter walks through bexec's local `run_loop`, how to schedule work onto it
with `schedule`, `starts_on`, and `on`, and how to block for a result with
`this_thread::sync_wait`.

## `run_loop`

`run_loop` is a stack-owned FIFO scheduler whose queue stores operation pointers
intrusively. It is useful for local tests, hand-written blocking waits, and
`this_thread::sync_wait`.

### Execution Model

```mermaid
sequenceDiagram
    participant U as User
    participant RL as run_loop
    participant Q as Queue (atomic LIFO)
    participant O1 as Operation 1
    participant O2 as Operation 2

    U->>RL: start(op1) → enqueue
    O1->>Q: CAS-insert at head
    U->>RL: start(op2) → enqueue
    O2->>Q: CAS-insert at head

    U->>RL: finish()
    Note over RL: state → finishing

    U->>RL: run()
    RL->>Q: pop all, reverse → FIFO order
    RL->>O1: op1.execute() (scheduled first)
    O1-->>RL: complete
    RL->>O2: op2.execute() (scheduled second)
    O2-->>RL: complete
    Note over RL: queue drained, state → finished
```

```cpp
bexec::run_loop loop;

auto op = bexec::connect(
    bexec::starts_on(loop.get_scheduler(), bexec::just(7)),
    receiver{});

bexec::start(op);
loop.finish();   // request drain
loop.run();      // block until queue is empty
```

Typical lifecycle:
1. Create a `run_loop`
2. Obtain the scheduler via `loop.get_scheduler()`
3. Connect and start senders
4. Call `loop.finish()` to signal drain
5. Call `loop.run()` to block and execute queued work until completion

## `schedule(scheduler)`

`bexec::schedule(scheduler)` creates a sender that completes on the scheduler's
execution context by calling `scheduler.schedule()`.

```cpp
bexec::run_loop loop;
auto sched = loop.get_scheduler();

auto s = bexec::schedule(sched) | bexec::then([] {
    // Runs when loop.run() drains the queue
    return 1;
});

auto op = bexec::connect(std::move(s), receiver{});
bexec::start(op);
loop.finish();
loop.run();
```

You can enqueue multiple operations onto the same `run_loop`:

```cpp
auto first = bexec::schedule(sched) | bexec::then([] { return 1; });
auto second = bexec::schedule(sched) | bexec::then([] { return 2; });

auto first_op = bexec::connect(std::move(first), receiver_a{});
auto second_op = bexec::connect(std::move(second), receiver_b{});
bexec::start(first_op);
bexec::start(second_op);
loop.finish();
loop.run();
```

Because `run_loop`'s queue links the operation objects intrusively, keep both
operation states alive until their receivers complete (here, through the end of
`loop.run()`).

The `bexec::scheduler` concept leaves a direct `schedule(sched)` sender's
completion channels open: its author decides what arguments travel through
`set_value` and `set_error`. For example, a custom scheduler that completes
with `set_value(std::error_code)` passes that code straight to a downstream
`then` even when the code is nonzero.

## `starts_on` and `on`

When you already have a sender and want to control *where* it starts — or where
its result is delivered — use `starts_on` and `on`.

```mermaid
flowchart LR
    subgraph "starts_on"
        SS_SCHED["schedule(target_sched)"] -->|"set_value()"| SS_CHILD["child_sender"]
        SS_SCHED -->|error or stopped| SS_R["receiver"]
        SS_CHILD --> SS_R
    end

    subgraph "on"
        ON_SOURCE["starts_on(target, child)"] --> STORE["Store result or exception"]
        STORE --> RETURN["schedule(caller)"]
        RETURN -->|"set_value()"| DELIVER["Deliver stored result"]
        RETURN -->|error or stopped| FAIL["Deliver return failure"]
        RETURN -->|setup throws| DIRECT["Deliver exception on current thread"]
    end
```

### `starts_on`

`starts_on(scheduler, sender)` schedules onto `scheduler` first, and starts
`sender` once `schedule(scheduler)` completes with `set_value()`.

```cpp
auto s = bexec::starts_on(loop.get_scheduler(), bexec::just(7));
```

The schedule step sees the downstream environment, while the child sees the
target scheduler and inherits other queries (including the stop token). If
scheduling fails or stops, the child never starts and the receiver receives
that error or stopped signal directly.

### `on`

`on(scheduler, sender)` runs the child on `scheduler` (like `starts_on`), then
transfers the result *back* onto the caller's scheduler via
`get_scheduler(get_env(receiver))`.

```cpp
bexec::run_loop target;
bexec::run_loop caller;

// The receiver's environment must answer get_scheduler with caller's scheduler
auto s = bexec::on(target.get_scheduler(), bexec::just(1));
```

Connecting an `on` sender is ill-formed when the receiver's environment does
not provide `get_scheduler`.

Unlike `starts_on` (which forwards child arguments directly), `on` stores
values and errors in its operation state until return scheduling completes:

- A borrowed `const T&` is copied directly into the result slot and delivered
  as an rvalue reference, without an intermediate move.
- Failures during source setup or result storage travel back as
  `std::exception_ptr`.
- If creating or connecting the return schedule throws, the current thread
  delivers that exception. A return schedule that completes with error or
  stopped replaces the stored result, and its error types are included in the
  receiver's completion signatures.
- The stored result covers all completions possible in the target environment
  (for example, a recovery handler enabled by a target-side error).

### Scheduling Step Protocol

`starts_on`, `on`, and deferred [scope joins](counting-scopes.md#join) consume
schedule senders internally and require the standard P2300 completion contract:
only `set_value()` lets the step proceed, `set_error(E)` reports failure, and
`set_stopped()` reports cancellation.

- Any value signature with arguments (such as `set_value(std::error_code)`) is
  rejected for both the target scheduler and the return scheduler. If your
  scheduler reports status as data, wrap it in a scheduler whose `schedule()`
  maps success to `set_value()` and failure to `set_error(ec)`. Child senders
  remain free to send any value types.
- `sender_in` checks the scheduling step and child in their respective
  environments (`on` and `scope.join()` allow omitting the return scheduler in
  a signature query, but check it if provided). `sender_to` additionally
  verifies that every step can connect.
- `get_env` and scheduler queries are `noexcept`, so scheduler handles and
  environments must copy/move without throwing. Creating or connecting a
  schedule sender may throw and is reported via `set_error(std::exception_ptr)`.

## `sync_wait`

`bexec::this_thread::sync_wait(sender)` runs a local `run_loop` on the calling
thread. It returns `std::optional<std::tuple<...>>` on success and
`std::nullopt` on stopped. It throws errors and rethrows `std::exception_ptr`.
If the sender passes an error by reference, the wait receiver stores its own
copy before the sender's completion call returns. If storing a value or
error throws, both wait functions finish the loop and rethrow that exception
on the waiting thread.

Both wait functions compute their value and error types using the local
scheduler and stop token. These can enable signals absent from a sender's
default signatures. Ordinary `sync_wait` accepts at most one value signature
in this environment. If an error handler can produce a second value type,
use `sync_wait_with_variant` to preserve both alternatives.

```cpp
auto value = bexec::this_thread::sync_wait(bexec::just(1));
// value has type std::optional<std::tuple<int>>
// on value: *value == std::tuple{1}
// on stopped: value == std::nullopt
// on error: exception is thrown
```

```cpp
auto result = bexec::this_thread::sync_wait(
    bexec::when_all(bexec::just(1, 2), bexec::just(std::string{"ok"})));

// result has type std::optional<std::tuple<int, int, std::string>>
if (result) {
    auto& [a, b, c] = *result;
}
```

### `sync_wait_with_variant`

`sync_wait_with_variant(sender)` is the variant-returning form for senders with
multiple value alternatives. It returns
`std::optional<std::variant<std::tuple<...>, ...>>`.

A recovery handler contributes a value alternative only if the upstream
sender can report the corresponding error in the wait environment. For
example, [`when_all(just(1))`](algorithms.md#when-the-group-can-report-an-exception)
has no exception channel there. Adding an `upon_error` handler returning a
`double` leaves only `std::tuple<int>` in the variant. A potentially throwing
child connection would enable the handler and add `std::tuple<double>`.

```cpp
auto result = bexec::this_thread::sync_wait_with_variant(multi_value_sender());
if (result) {
    std::visit([](const auto& tuple) { /* ... */ }, *result);
}
```

---

**Next:** [Algorithms](algorithms.md) covers running work concurrently with
`when_all` and looping sequentially with `repeat_until`.
