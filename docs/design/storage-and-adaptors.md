# Storage And Adaptors

[← Core Model](core-model.md) · [Design Index](index.md) · [Next: Scheduling And Algorithms →](scheduling-and-algorithms.md)

This chapter explains the in-place storage helpers under `include/bexec/detail/`
and the operation-state layouts of `then`/`upon_*`, `into_variant`, and `let_*`.

## Type-Erasure Strategy

Several operation states need to store one of several possible child operation
types without heap allocation, `std::function`, or `std::optional`. The library
uses two internal types for this, both defined in `include/bexec/detail/` and
not part of the public API contract.

**`detail::manual_lifetime<T>`** — Optional-like storage that can construct
non-movable types directly from a factory result. Unlike `std::optional<T>`,
it does not require `T` to be move-constructible. Used when an operation state
stores exactly one child operation whose concrete type is known. An operation
state that conditionally stores a child (e.g., only when a specific completion
kind is selected) uses `manual_lifetime` with `emplace`/`emplace_from` to
deferred-construct the child and `reset()` to destroy it before switching to
a different child.

**`detail::manual_variant<type_list<Alternatives...>>`** — Variant-like storage
where the set of alternatives is fixed at compile time. Each alternative is
constructed directly from a factory via `emplace_from<T>(factory)` without hidden
moves. The active alternative is tracked by a function pointer `destroy_` that
knows how to destroy the stored object. Copy and move are deleted. This is used
when one of several possible types must be stored — for example, the child
operation types implied by the selected upstream completion signatures in
`let_*`. The selected child type is known at the call to `start`, so
`let_*` starts the stored object directly.

These types share a common design rationale:

- **No heap allocation** — storage is a fixed-size aligned buffer shared among
  alternatives (sized to the maximum `sizeof(Alternative)`).
- **No move requirement** — operation states constructed by `emplace_from` are
  never moved, so child operation states can contain internal pointers to
  themselves and delete copy/move operations.
- **Explicit construction** — construction is always explicit through a factory,
  never implicit or copy-based.
- **Not public API** — these are implementation details; the public API surface
  remains sender/receiver concepts and concrete sender/adaptor types.

## Then/Upon Completion Adaptors

`then`, `upon_error`, and `upon_stopped` follow a simpler pattern than `let_*`:
the selected completion is transformed into a value completion via a callable,
while non-selected completions pass through unchanged.

The `completion_adaptor_sender` (defined in `then.hpp`) wraps the upstream
sender. When connected, it wraps the downstream receiver in a
`completion_adaptor_receiver` that intercepts the selected completion kind:

- `then` intercepts `set_value(args...)`, calls `fn(args...)`, produces
  `set_value(fn_result)` or `set_value()` for void returns.
- `upon_error` intercepts `set_error(error)`, calls `fn(error)`, produces
  `set_value(fn_result)`.
- `upon_stopped` intercepts `set_stopped()`, calls `fn()`, produces
  `set_value(fn_result)`.

Non-selected completions are forwarded directly by the internal receiver without
invoking the callable.

The selected completion arguments are forwarded to `fn`. Its return type
becomes `set_value_t(Result)` with references preserved, or `set_value_t()`
for a void return. A potentially throwing invocation contributes
`set_error_t(std::exception_ptr)`.

The adaptor connects its stored upstream sender directly to the wrapped
receiver. The upstream operation already provides all the storage and
the `start()` entry point.

The pipeable `completion_adaptor_closure` follows the same pattern as
`let_closure`. Adaptor closure objects are cheap value types that store the
callable and produce an adaptor sender when applied via `operator|`.

## `into_variant` Design Rationale

`into_variant` maps multiple `set_value_t(Args...)` alternatives into a single
`set_value_t(std::variant<std::tuple<Args...>, ...>)` signature. This
normalization is required by `when_all_with_variant` so that child senders with
multiple value shapes can participate in structured concurrency without forcing
`when_all` to handle heterogeneous value alternatives per child.

Duplicate tuple alternatives are removed at compile time via the internal
`unique_type_list_t` utility. For example, a sender that can complete as
`set_value_t(int)` or `set_value_t(int)` through two different paths produces
`variant<std::tuple<int>>` rather than `variant<std::tuple<int>,
std::tuple<int>>`.

The `into_variant_receiver` constructs the selected tuple directly in the
variant. This needs one copy for a borrowed argument, even if moving a
copy would throw. The upstream operation owns the wrapped receiver.

`when_all_with_variant` is defined as the composition
`when_all(into_variant(sender)...)`, applying `into_variant` to each child
before constructing the `when_all` sender.

## `let_*` Operation State

`let_value(sender, fn)`, `let_error(sender, fn)`, and
`let_stopped(sender, fn)` are continuation adaptors. They replace only one
upstream completion kind:

- `let_value` calls `fn(args...)` when the upstream sends `set_value(args...)`.
- `let_error` calls `fn(error)` when the upstream sends `set_error(error)`.
- `let_stopped` calls `fn()` when the upstream sends `set_stopped()`.

The callable must return a sender. That child sender is connected to an
internal child receiver and started immediately. The final downstream receiver
gets the child sender's terminal signal. Non-selected upstream completions are
forwarded directly to the downstream receiver without invoking the callable.

The operation state stores:

- the user callable,
- the downstream receiver,
- the upstream operation as a direct member,
- storage for one selected child operation.

The child operation storage is a small in-place type switch over the operation
types implied by the selected upstream completion signatures. It does not use
heap allocation, `std::function`, or `std::optional`, and it does not require
child operation states to be movable.

The upstream receiver points to the parent operation. The selected child
uses the same receiver reference as `associate`, pointing to the downstream
receiver in the parent. To keep both addresses stable, the operation
deletes copy and move operations. This follows the library-wide operation
lifetime rule: the operation state must remain alive until the terminal signal
is delivered.

When exceptions are enabled, exceptions thrown while invoking the callable or
connecting the child sender are delivered as `set_error(std::exception_ptr)`.
With exceptions disabled, throwing callables are not supported.

### `let_*` Operation State Layout

```mermaid
flowchart TB
    subgraph "let_operation&lt;Tag, Sender, Fn, Receiver&gt;"
        FN_STORE["fn_ (callable)"]
        RECV_STORE["receiver_ (downstream)"]
        UPSTREAM["UpstreamOp<br/>upstream operation"]
        CHILD["manual_variant&lt;ChildOpA, ChildOpB, ...&gt;<br/>selected child operation"]
    end

    UPSTREAM_RECV["let_receiver<br/>(intercepts selected completion)"] -->|"pointer"| LET_OP["let_operation"]
    CHILD_RECV["receiver_ref"] -->|"pointer"| RECV_STORE

    UPSTREAM -.->|"started first"| UPSTREAM_RECV
    UPSTREAM_RECV -->|"set_value/set_error/set_stopped<br/>→ calls fn → returns child sender"| CHILD
    CHILD -.->|"started after fn"| CHILD_RECV
    CHILD_RECV -->|"terminal signal"| RECV_STORE

    style LET_OP fill:#f9f,stroke:#333
    style UPSTREAM fill:#bbf,stroke:#333
    style CHILD fill:#bfb,stroke:#333
```
