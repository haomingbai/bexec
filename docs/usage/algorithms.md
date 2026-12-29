# Algorithms

[← Scheduling](scheduling.md) · [Usage Guide](index.md) · [Next: Stop Tokens →](stop-tokens.md)

With individual senders and schedulers in hand, you can combine them into
higher-level control flow: `when_all` runs multiple senders together and joins
their results, while `repeat_until` loops sequentially until a predicate is
satisfied.

## `when_all`

`when_all(a, b, ...)` starts all child senders and completes after all started
children have finished.

### Execution Model

For example, cancellation can complete the last child inline. The group
keeps the internal stop source alive until that request returns.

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
The group stores the winning error in its operation state until the last
arrival. A borrowed `const E&` therefore becomes an owned `E` and is
delivered as an rvalue. If storage throws, the group delivers the exception
through `set_error(std::exception_ptr)`. A `std::monostate` error is a
regular error and still triggers exactly one call to `set_error`.

The receiver only needs the completion functions advertised for its
environment. For example, `when_all(just(1))` with an empty environment
only calls `set_value(int)`.

If registering the downstream stop callback throws, no children start and the
receiver gets `set_error(std::exception_ptr)`. A failed child connection
counts as one arrival. The remaining children still start and can observe
the group's stop request.

Children may [query the same receiver concurrently](environments.md#concurrent-queries).

### When the group can report an exception

`when_all` preserves each child's error types in owned form. For a group
`G`, `completion_signatures_of_t<G>` also includes
`set_error_t(std::exception_ptr)` if the group can throw while storing
child results or moving the stored values into the final tuple.

`completion_signatures_of_t<G, Env>` additionally checks callback
registration against the downstream stop token in `Env`. Each child sees
the group's own stop token in `env_with_stop_token<Env>`. The group checks
the child's signatures, storage and connection in that environment.
Potentially throwing registration or connection adds the exception channel.
The same rules apply to `inplace_stop_token`, a scope's combined token and
custom tokens.

```cpp
using group = decltype(bexec::when_all(bexec::just()));
using env = bexec::env_with_stop_token<>;
static_assert(std::same_as<bexec::error_types_of_t<group, env>,
                           bexec::type_list<>>);
```

Here the callback and the child connection are both nonthrowing. Replacing
`just()` with a child whose `connect` can throw adds `std::exception_ptr`
even if the child itself only declares `set_value()`.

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

The single-value restriction also applies in the child environment. If the
environment introduces extra alternatives, `sender_in` is false for the
plain group. Use `when_all_with_variant` for those children.

A child whose `connect` depends on the exact receiver type must still
connect without throwing if the group's error set omits `std::exception_ptr`.
The downstream receiver must be nothrow move-constructible. A receiver with
a potentially throwing move fails the `sender_to` check.

## `repeat_until`

`repeat_until(factory, predicate)` connects a fresh child operation on each
iteration. Both callables are stored by value and invoked as lvalues without
arguments. The factory must return a sender. A reference result goes directly
to `connect` with its original value category. Keep a borrowed sender alive for
as long as its operations require it.

After each successful child completion the loop evaluates the predicate.
Its result must support conversion to `bool`, including explicit conversion.
When true, the loop forwards the most recent value with `set_value(args...)`.
A throwing predicate or conversion uses `set_error(std::exception_ptr)`.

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
skip the predicate. The loop constructs values and errors directly in the
operation's result slot. A borrowed object needs one copy into the slot.
Delivery passes an rvalue reference to that object without an intermediate
move. This also applies to errors that depend on the environment, such as a
future failing to register a stop callback.
The loop also checks cancellation before each iteration.

Constructing the sender and connecting the outer loop only store the
factory, predicate and receiver. Their constructors determine whether these
steps are `noexcept`. Connecting a const loop copies the factory and predicate
directly into the operation.

Each iteration creates and connects its child after `start()`. A potentially
throwing child connection adds `set_error(std::exception_ptr)` even when
the factory itself is `noexcept`. The loop reuses that channel if the child
already declares it. Metadata uses the downstream environment. A child
whose actual receiver makes `connect` potentially throwing must have an
exception channel in that environment, or compilation fails.

---

**Next:** To cancel running work cooperatively across branches, read
[Stop Tokens](stop-tokens.md).
