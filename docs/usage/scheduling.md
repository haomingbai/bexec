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

`bexec::schedule(scheduler)` is a standalone sender factory that calls
`scheduler.schedule()` to create a sender that completes on the scheduler's
execution context.

The `bexec::scheduler` concept leaves the sender's completion channels open.
As with any sender, its author chooses which arguments travel through
`set_value` and which errors travel through `set_error`. For example, a
`set_value(std::error_code)` completion passes the code to a downstream
`then` even when the code is nonzero. Calling `schedule` directly preserves
that contract.

```cpp
bexec::run_loop loop;
auto sched = loop.get_scheduler();

auto s = bexec::schedule(sched) | bexec::then([] {
    // This work runs when loop.run() drains the queue
    return 1;
});

auto op = bexec::connect(std::move(s), receiver{});
bexec::start(op);
loop.finish();
loop.run();
```

Multiple `schedule` operations can be enqueued on the same `run_loop`:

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

The queue links the operation objects themselves. Keep both objects alive
until their receivers complete. In this example, their lifetimes extend
through the call to `run()`.

## `starts_on` and `on`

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

`starts_on`, `on` and a deferred [scope join](counting-scopes.md#join)
consume the schedule sender internally. Each scheduling step follows the
P2300 completion protocol. Only `set_value()` lets the step proceed.
`set_error(E)` reports an error and `set_stopped()` reports cancellation.
The sender may omit any channel it never uses.

The constraints reject any value signature with arguments, including
`set_value(std::error_code)`. This applies to the target scheduler and
to the receiver's return scheduler. If your scheduler sends a status as
data, wrap it in a scheduler whose `schedule()` adapts the sender according
to your application's policy. For instance, the wrapper can send
`set_value()` for a zero code, `set_error(ec)` for other codes and forward
`set_stopped()`. The child sender remains free to send values of its own.

`sender_in` checks the signatures of the scheduling step and the child in
their respective environments. For `on` and a counting scope's `join()`,
a signature query can omit the return scheduler. If the environment
provides one, its schedule sender must also follow this protocol.
`sender_to` additionally requires every step to connect to its actual
receiver. A sender with signatures alone can participate in a signature
query but cannot start a scheduling step.

Scheduler handles and environments must be safe to copy and move without
throwing when answering `get_env` and scheduler queries. These queries are
`noexcept`. Creating or connecting a schedule sender may throw. The active
step reports that failure through `set_error(std::exception_ptr)`.

### `starts_on`

`starts_on(scheduler, sender)` starts the child on the target execution
resource when `schedule(scheduler)` sends `set_value()`.

```cpp
auto s = bexec::starts_on(loop.get_scheduler(), bexec::just(7));
```

The schedule sender sees the downstream environment. The child sees the target
scheduler and inherits other queries, including the stop token. If scheduling
fails or stops, the receiver gets that signal and the child never starts.

### `on`

`on(scheduler, sender)` starts the child through the target scheduler and
schedules final delivery back through
`get_scheduler(get_env(receiver))`.
The stored result includes all completions available in the target environment.
For instance, a future's registration error can enable an `upon_error` handler
whose value type differs from the original success type.

`starts_on` forwards child arguments directly. `on` stores values and errors
until return scheduling completes. A borrowed `const T&` is copied directly
into the operation's result slot. The receiver gets an rvalue reference to
that copy. No intermediate move is needed, even if moving `T` could throw.

Failures during source setup or value/error storage travel back as
`std::exception_ptr`. If creating or connecting the return schedule throws,
the current thread delivers that exception. A return schedule that completes
with error or stopped replaces the stored result. The completion signatures
for the receiver's environment include the return scheduler's error types.
The receiver gets these errors directly, including any references.

```cpp
bexec::run_loop target;
bexec::run_loop caller;

// The receiver's environment must answer get_scheduler with caller's scheduler
auto s = bexec::on(target.get_scheduler(), bexec::just(1));
```

Connecting an `on` sender is ill-formed when the receiver environment has no
`get_scheduler` query.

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
