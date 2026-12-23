# Algorithms

## `when_all`

`when_all(a, b, ...)` starts all child senders and completes after all started
children have finished.

### Execution Model

```mermaid
sequenceDiagram
    participant WA as when_all_state
    participant SS as Shared Stop Source
    participant C1 as Child 1
    participant C2 as Child 2
    participant C3 as Child 3
    participant DR as Downstream Receiver

    WA->>SS: create shared stop source
    WA->>C1: start(child_1)
    WA->>C2: start(child_2)
    WA->>C3: start(child_3)

    C1-->>WA: set_value(v1...) ✓
    C2-->>WA: set_value(v2...) ✓
    C3-->>WA: set_error(e) ❌ (first error)

    WA->>SS: request_stop()
    Note over C1,C2: Already completed, no effect
    Note over C3: Already completed, no effect

    WA->>DR: set_error(e)
```

```mermaid
stateDiagram-v2
    [*] --> Starting: start()
    Starting --> Waiting: all children started
    state Waiting {
        [*] --> Collecting
        Collecting --> FirstError: child set_error(e)
        Collecting --> FirstStopped: child set_stopped()
        Collecting --> AllSuccess: all set_value(...)

        FirstError --> Draining: request_stop()
        FirstStopped --> Draining: request_stop()

        Draining --> DrainDone: all children finished
    }
    AllSuccess --> Done: set_value(concat...)
    DrainDone --> Done: set_error(e) / set_stopped()
    Done --> [*]
```

### Basic Usage

```cpp
bexec::run_loop loop;
auto sched = loop.get_scheduler();

auto a = bexec::schedule(sched) | bexec::then([] {});
auto b = bexec::schedule(sched) | bexec::then([] {});

auto op = bexec::connect(bexec::when_all(std::move(a), std::move(b)), receiver{});
bexec::start(op);
loop.finish();
loop.run();
```

### All-Success Completion

All-success completion sends concatenated child values in argument order:

```cpp
auto result = bexec::this_thread::sync_wait(
    bexec::when_all(bexec::just(1, 2), bexec::just(std::string{"ok"})));

// result has type std::optional<std::tuple<int, int, std::string>>
// result contains tuple{1, 2, "ok"}
```

### Error and Stopped Handling

The first child to report an error or stopped decides the result. It requests
stop through the group's internal stop source. The group waits for all
children and any in-progress forwarding of an external stop before delivery.
The winning error keeps its original type.

If registering the downstream stop callback throws, no children start and the
receiver gets `set_error(std::exception_ptr)`. With `inplace_stop_token` or a
scope's combined token, the group retains that error channel for child
`connect` failures even when callback registration is nonthrowing. In
particular, this lets `sync_wait` run nested groups and third-party senders
whose `connect` can throw.

Children may [query the same receiver concurrently](environments.md#concurrent-queries).

### `when_all` vs `when_all_with_variant`

Plain `when_all` requires each child sender to have at most one value completion
alternative. Use `when_all_with_variant` for senders with multiple value
alternatives:

```cpp
auto s = bexec::when_all_with_variant(maybe_int_or_string(), bexec::just(3));
```

`when_all_with_variant` applies `into_variant` to each child before passing to
`when_all`.

### Limitations

`when_all()` and `when_all_with_variant()` with zero senders are ill-formed.

When the group's error set in the receiver environment omits
`std::exception_ptr`, each child's `connect` must be `noexcept` (see
[concepts-and-metadata.md](concepts-and-metadata.md) for the compile-time
noexcept extraction rules). A child that violates this is rejected by a
`static_assert` at connect time; either declare the child's `connect`
(conditionally) `noexcept`, or give the child an explicit
`set_error_t(std::exception_ptr)` signature. The downstream receiver must
also be nothrow move-constructible, which is enforced by a `static_assert` on
the operation state.

## `repeat_until`

`repeat_until(factory, predicate)` repeatedly creates and starts a fresh child
sender. After each successful child completion, `predicate()` is called. When the
predicate returns `true`, the repeat sender forwards the most recent child value
with `set_value(args...)`.

### Execution Model

```mermaid
flowchart TD
    START([start]) --> CHECK_STOP{"stop requested?"}
    CHECK_STOP -->|yes| STOPPED["set_stopped() 🛑"]
    CHECK_STOP -->|no| FACTORY["factory() → new sender"]
    FACTORY --> CONNECT["connect(sender, child_receiver)"]
    CONNECT --> START_CHILD["start(child_op)"]

    START_CHILD --> SYNC{"synchronous completion?"}
    SYNC -->|yes| PRED["predicate()"]
    SYNC -->|no| WAIT["wait for async callback"]
    WAIT --> PRED

    PRED -->|true| DONE["set_value(args...) ✨"]
    PRED -->|false| CHECK_STOP

    START_CHILD -.->|error| ERROR["set_error(e) ❌"]
    START_CHILD -.->|stopped| STOPPED
```

```cpp
int count = 0;

auto repeated = bexec::repeat_until(
    [&] {
        return bexec::just(++count);
    },
    [&] { return count == 10; });

auto op = bexec::connect(std::move(repeated), receiver{});
bexec::start(op);
// After 10 iterations, receiver receives set_value(10)
```

### Design Notes

Child values are stored until the predicate decides whether the loop is done. If
the predicate returns `true`, the stored value from that iteration is forwarded
to the downstream receiver. The factory form is intentional: it avoids
restarting the same operation state (which would be invalid for many senders),
and works for move-only senders.

Each iteration waits for two events. The call to `start(child_op)` must return
and the child must store its completion. The first arrival advances the epoch.
The second processes the result. An inline callback therefore leaves the next
iteration to the existing loop, keeping stack use bounded. If `start` returns
first, the later callback can continue the loop on its own thread.

### Error and Stop Propagation

The child sees the downstream environment. Its error and stopped completions
skip the predicate. The loop owns stored values and errors, so it delivers
borrowed payloads as movable objects. This includes errors that
depend on the environment, such as a future failing to register a stop callback.
The loop also checks cancellation before each iteration.

If the child's `connect` throws, the loop can report that exception through
any declared `std::exception_ptr` channel, including one supplied by the child.
Without that channel, the connection must succeed without throwing.
