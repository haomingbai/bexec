# Algorithms

[← Scheduling](scheduling.md) · [Usage Guide](index.md) · [Next: Stop Tokens →](stop-tokens.md)

With individual senders and schedulers in hand, you can combine them into
higher-level control flow: `when_all` runs multiple senders together and joins
their results, while `repeat_until` loops sequentially until a predicate is
satisfied.

## `when_all`

`when_all(a, b, ...)` starts all child senders together and completes once
every started child has finished. When all children succeed, their values are
concatenated in argument order:

```cpp
auto result = bexec::this_thread::sync_wait(
    bexec::when_all(bexec::just(1, 2), bexec::just(std::string{"ok"})));

// result has type std::optional<std::tuple<int, int, std::string>>
// *result == std::tuple{1, 2, "ok"}
```

With a scheduler such as `run_loop`:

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

### `when_all` vs `when_all_with_variant`

Plain `when_all` requires each child sender to have at most one value
completion alternative. If any child can succeed with more than one value
shape, use `when_all_with_variant`, which wraps each child in `into_variant`
before joining:

```cpp
auto s = bexec::when_all_with_variant(maybe_int_or_string(), bexec::just(3));
```

### Error and Stopped Handling

The first child to report an error or stopped decides the group's outcome and
requests stop on the group's internal stop source so sibling branches can
cancel cooperatively. The group waits for all children — and any in-progress
external stop forwarding — before delivering the final signal:

```mermaid
sequenceDiagram
    participant Outer as Downstream stop source
    participant Group as when_all
    participant Inner as Internal stop source
    participant Child as Last child
    participant Out as Receiver
    Outer->>Group: Forward stop
    Group->>Group: Count the forwarder (1 to 2)
    Group->>Inner: request_stop()
    Inner->>Child: Invoke callback
    Child-->>Group: set_stopped()
    Group->>Group: Child arrives (2 to 1)
    Child-->>Inner: Callback returns
    Inner-->>Group: Request returns
    Group->>Group: Forwarder arrives (1 to 0)
    Group->>Outer: Remove callback
    Group->>Out: set_stopped()
    Note over Out: May destroy the operation now
```

Key details:

- The winning error is stored in the operation state until the last arrival
  (a borrowed `const E&` becomes an owned `E` delivered as an rvalue; a
  `std::monostate` error is still a regular error). If storing it throws, the
  group delivers `set_error(std::exception_ptr)`.
- If registering the downstream stop callback throws, no children start and
  the receiver gets `set_error(std::exception_ptr)`. A failed child connection
  counts as one arrival; remaining children still start and observe the stop
  request.
- The receiver only needs completion handlers advertised for its environment
  (e.g., `when_all(just(1))` with an empty environment only calls
  `set_value(int)`).
- Children may [query the same receiver concurrently](environments.md#concurrent-queries).

### When the group can report an exception

`when_all` preserves each child's error types in owned form. For a group `G`,
`completion_signatures_of_t<G>` also includes `set_error_t(std::exception_ptr)`
if the group can throw while storing child results or moving stored values into
the final tuple.

`completion_signatures_of_t<G, Env>` additionally checks stop-callback
registration against the downstream stop token in `Env`, and checks each child's
signatures, storage, and connection in `env_with_stop_token<Env>`. Potentially
throwing registration or connection adds the exception channel — uniformly for
`inplace_stop_token`, a scope's combined token, and custom tokens.

```cpp
using group = decltype(bexec::when_all(bexec::just()));
using env = bexec::env_with_stop_token<>;
static_assert(std::same_as<bexec::error_types_of_t<group, env>,
                           bexec::type_list<>>);
```

Here both callback registration and child connection are nonthrowing. Replacing
`just()` with a child whose `connect` can throw adds `std::exception_ptr` even
if the child itself only declares `set_value()`.

### Limitations

- `when_all()` and `when_all_with_variant()` with zero senders are ill-formed.
- The single-value restriction also applies in the child environment; if the
  environment introduces extra value alternatives, `sender_in` is `false` for
  plain `when_all` (use `when_all_with_variant`).
- A child whose `connect` depends on the exact receiver type must still connect
  without throwing if the group's error set omits `std::exception_ptr`.
- The downstream receiver must be nothrow move-constructible (otherwise
  `sender_to` is `false`).

## `repeat_until`

`repeat_until(factory, predicate)` runs a sender repeatedly until `predicate()`
returns `true`, forwarding the last iteration's value to the downstream
receiver:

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

Passing a **factory** rather than a single sender is intentional: each
iteration connects a fresh operation state, which works for move-only senders
and avoids restarting an already-used operation state.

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

Each iteration waits for both `start(child_op)` to return and the child to
store its completion before deciding what comes next. That way, synchronous
completions continue iteratively in the existing loop with bounded stack depth,
while asynchronous completions resume on whichever thread completes the child.

### Callables, Errors, and Cancellation

- Both `factory` and `predicate` are stored by value and invoked as lvalues
  with no arguments. If `factory` returns a reference to a sender, keep that
  sender alive while its operation runs.
- `predicate()` must be convertible to `bool` (including explicit conversion).
  A throwing predicate or conversion delivers `set_error(std::exception_ptr)`.
- The child sees the downstream environment. Child error and stopped
  completions skip the predicate and propagate immediately; cancellation is
  also checked before each iteration.
- Values and errors are constructed directly in the operation's result slot
  (one copy for borrowed values, delivered as an rvalue without an extra move).
- Constructing the outer sender and connecting it only store `factory`,
  `predicate`, and the receiver (connecting a const loop copies `factory` and
  `predicate` directly). Each child is created and connected after `start()`,
  so a potentially throwing child connection adds
  `set_error(std::exception_ptr)` even when `factory` is `noexcept`. If the
  child's actual receiver makes `connect` potentially throwing, that exception
  channel must be present in the downstream environment.

---

**Next:** To cancel running work cooperatively across branches, read
[Stop Tokens](stop-tokens.md).
