# Core Model

[← Design Index](index.md) · [Next: Storage And Adaptors →](storage-and-adaptors.md)

This chapter covers the vocabulary layer that every sender, adaptor, scheduler,
and consumer in bexec builds on.

## Concepts

The public concepts are intentionally small:

- `operation_state`: `start(op)` is valid.
- `sender`: the type is move-constructible and exposes P2300-style
  `completion_signatures` metadata.
- `sender_to`: `connect(sender, receiver)` returns an operation state.
- `scheduler`: `schedule(scheduler)` returns a sender.
- `stop_token`: supports `stop_requested()` and callback registration.
- `stop_source`: supports `request_stop()`, `stop_requested()`, and
  `get_token()`.

The concepts are compatibility checks for this library, not complete P2300
semantic contracts.

## CPOs And Member Customization

bexec uses CPO-style function objects, but the customization path is explicitly
member-based:

- `start(op)` calls `op.start()` on a non-rvalue operation state. The member
  must be `noexcept` and return `void`.
- `connect(sender, receiver)` calls `sender.connect(receiver)`.
- `schedule(scheduler)` calls `scheduler.schedule()`.
- `set_value(receiver, args...)` calls `receiver.set_value(args...)` on a
  non-const rvalue receiver. The member must be `noexcept` and return `void`.
- `set_error(receiver, error)` and `set_stopped(receiver)` follow the same
  terminal-receiver rule.
- `get_env(receiver)` calls a const `receiver.get_env()` when available.
- `query(env, tag)` invokes the query object, so `query(env, get_stop_token)`
  and `get_stop_token(env)` use the same path. `get_allocator` follows the
  same query path and falls back to `std::allocator<std::byte>`.
- `associate(sender, token)` is a pipeable scope sender adaptor. `spawn` and
  `spawn_future` are scope consumer CPOs; neither is a sender member
  customization point.

There is no `tag_invoke` support. This keeps overload resolution easy to reason
about, produces clearer diagnostics, and avoids exposing unstable customization
hooks.

### CPO Dispatch Model

```mermaid
flowchart LR
    subgraph "User Code"
        CALL["bexec::start(op)"]
    end

    subgraph "CPO Layer"
        CPO["start_t::operator()"]
    end

    subgraph "Member Function"
        MEMBER["op.start()"]
    end

    CALL --> CPO
    CPO -->|"requires { op.start() }<br/>non-rvalue, noexcept, void"| MEMBER
    MEMBER -->|"no tag_invoke<br/>no ADL two-step<br/>member only"| RESULT["void"]
```

## Completion Metadata

`completion_signatures<Sigs...>` uses P2300-style function types:

```cpp
using completions = bexec::completion_signatures<
    bexec::set_value_t(int),
    bexec::set_error_t(std::exception_ptr),
    bexec::set_stopped_t()>;
```

The public helpers `completion_signatures_of_t`, `value_types_of_t`,
`error_types_of_t`, and `sends_stopped` inspect this signature pack. For example:

```cpp
using sigs = bexec::completion_signatures_of_t<MySender>;
using values = bexec::value_types_of_t<MySender>;
// variant_or_empty<std::tuple<int>, std::tuple<std::string>>

using errors = bexec::error_types_of_t<MySender>;
// variant_or_empty<std::exception_ptr, std::error_code>

constexpr bool can_stop = bexec::sends_stopped<MySender>;
```

`completion_signatures_of_t<S, Env>` first tries the static query
`get_completion_signatures<S, Env>()`, then the nested
`completion_signatures` type. If neither is available, it tries
`get_completion_signatures<S>()` with the original cvref qualifiers.
This allows a sender with only that last query to satisfy
`sender_in<S, Env>`. A query without an environment still tries
`get_completion_signatures<S>()` before the nested type.
`sender_to<S, Receiver>` checks the signatures for the receiver's environment.

`then`, `upon_error`, and `upon_stopped` transform the selected completion kind
into a value completion. A potentially throwing callable adds an error of type
`std::exception_ptr`.
`let_value`, `let_error`, and `let_stopped` replace the selected upstream
completion signatures with the completion signatures of the sender returned by
the user callable, preserve non-selected completions, and add
`std::exception_ptr` for callable/connect exceptions.

`into_variant` maps value signatures to one
`set_value_t(std::variant<std::tuple<...>, ...>)` signature, with duplicate
tuple alternatives removed. Plain `when_all` requires each child sender to have
at most one value completion and declares concatenated successful values plus
raw child error alternatives. `when_all_with_variant` applies `into_variant` to
each child before `when_all`.

## Ownership Model

Senders are lightweight values. `connect` consumes or copies a sender into an
operation state, depending on value category and copyability.

Receivers are moved into operation states. A receiver must remain valid until it
receives one terminal signal. The library does not retain references to a
receiver after terminal completion except where a user-provided receiver type
itself stores shared state.

Operation states are single-start objects. Starting an operation more than once
is outside the supported contract.

Operation states are not required to be copyable or movable. Implementations
that contain queued callbacks or child receivers pointing into their own state
delete copy and move operations.

For asynchronous senders, the operation state is expected to remain alive until
the terminal signal is delivered. Internal queued callbacks may therefore keep
pointers into their operation state; they must not move receivers into detached
shared ownership to extend lifetime beyond the operation.

## Environment Model

The environment model is deliberately simple. A receiver may provide:

```cpp
auto get_env() const;
```

The returned environment answers queries through member functions:

```cpp
auto query(bexec::get_stop_token_t) const noexcept;
auto query(bexec::get_allocator_t) const noexcept;
auto query(bexec::get_scheduler_t) const noexcept;
auto query(bexec::get_delegation_scheduler_t) const noexcept;
```

Parallel children can query the same receiver concurrently. See the
[environment contract](../usage/environments.md#concurrent-queries).

If a receiver has no `get_env()`, `empty_env` is used. `empty_env` answers
`get_stop_token` with `never_stop_token` and `get_allocator` with
`std::allocator<std::byte>`.

`env_with_stop_token<BaseEnv>` overrides `get_stop_token` and delegates other
queries to the wrapped environment. `when_all` uses this to give children a
shared cancellation token.

`env_with_scheduler<Scheduler, BaseEnv>` overrides `get_scheduler` and
`get_delegation_scheduler` while delegating other queries. Scheduling adaptors
use scheduler-aware environments so child operations can observe the execution
resource they are running on.

### Query Delegation

```mermaid
flowchart TD
    R["receiver.get_env()"] --> Q["env.query(tag)"]

    Q -->|"get_stop_token"| ST{env has<br/>get_stop_token?}
    ST -->|yes| ST_VAL["return token"]
    ST -->|no| ST_FALLBACK["never_stop_token"]

    Q -->|"get_allocator"| AL{env has<br/>get_allocator?}
    AL -->|yes| AL_VAL["return allocator"]
    AL -->|no| AL_FALLBACK["std::allocator&lt;std::byte&gt;"]

    Q -->|"get_scheduler"| SC{env has<br/>get_scheduler?}
    SC -->|yes| SC_VAL["return scheduler"]
    SC -->|no| SC_ERR["ill-formed (required)"]

    subgraph "env_with_stop_token"
        E_ST["override: get_stop_token → token"]
        E_ST_OTHER["delegate: all others → BaseEnv"]
    end

    subgraph "env_with_scheduler"
        E_SC["override: get_scheduler → sched"]
        E_SC_DEL["override: get_delegation_scheduler → sched"]
        E_SC_OTHER["delegate: all others → BaseEnv"]
    end
```
