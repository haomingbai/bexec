# Concepts And Metadata

[← Coroutines](coroutines.md) · [Usage Guide](index.md)

When you start writing your own generic adaptors, factories, or helper
functions, you will want to constrain template parameters and inspect what
values, errors, or stop signals a sender can produce. bexec provides C++20
concepts and completion-signature introspection utilities for exactly that.

## Concepts

All concepts are available through `#include <bexec/concepts.hpp>`.

### Core Role Concepts

```cpp
#include <bexec/concepts.hpp>

// Constrain a function to accept only sender types
template <bexec::sender Sender>
void my_algorithm(Sender&& sender) {
    auto op = bexec::connect(std::forward<Sender>(sender), my_receiver{});
    bexec::start(op);
}
```

Available concepts:

| Concept | Header | Checks |
|---------|--------|--------|
| `bexec::sender<S>` | `include/bexec/sender.hpp` | Move-constructible, exposes completion_signatures metadata |
| `bexec::sender_in<S, Env>` | `include/bexec/sender.hpp` | sender + environment-aware completion signatures are valid |
| `bexec::sender_to<S, R>` | `include/bexec/sender.hpp` | `connect(sender, receiver)` returns an operation_state |
| `bexec::receiver<R>` | `include/bexec/receiver.hpp` | Move-constructible |
| `bexec::receiver_of<R, Completions>` | `include/bexec/receiver.hpp` | receiver accepts the given completion signature set |
| `bexec::operation_state<Op>` | `include/bexec/operation_state.hpp` | `start(op)` is valid |
| `bexec::scheduler<S>` | `include/bexec/scheduler.hpp` | Copyable, equality-comparable, `schedule()` returns a sender |
| `bexec::stop_token<T>` | `include/bexec/stop_token.hpp` | Copyable, `stop_requested()`, callback type |
| `bexec::stop_source<S>` | `include/bexec/stop_token.hpp` | Movable, `request_stop()`, `stop_requested()`, `get_token()` |
| `bexec::completion_signature<S>` | `include/bexec/completion_signatures.hpp` | A valid completion signature function type |
| `bexec::valid_completion_signatures<C>` | `include/bexec/completion_signatures.hpp` | Type is a valid `completion_signatures` instantiation |

### Using Concepts to Constrain Templates

```cpp
#include <bexec/on.hpp>
#include <concepts>
#include <utility>

// Constrain: T must be a sender whose value completion yields int
template <bexec::sender Sender>
  requires std::same_as<
      bexec::value_types_of_t<Sender>,
      bexec::variant_or_empty<std::tuple<int>>>
void consume_int(Sender&& sender) {
    // ...
}

// Check that the factory accepts the target and child.
template <bexec::scheduler Sched, bexec::sender Work>
  requires std::invocable<bexec::starts_on_t, Sched&, Work>
void run_on(Sched scheduler, Work work) {
    auto s = bexec::starts_on(scheduler, std::move(work));
    // ...
}
```

`bexec::scheduler` alone leaves the schedule sender's value types open.
`starts_on` requires [empty value completions](scheduling.md#starts_on-and-on)
from that sender. The factory checks this before a receiver is known.
Use `sender_in` and `sender_to` for the environment and connection checks.

Scope-related concepts:

```cpp
#include <bexec/counting_scope.hpp>

template <bexec::scope_token Token>
void launch_work(Token token, bexec::sender auto work) {
    bexec::spawn(std::move(work), token);
}
```

The concepts are compatibility checks for this library, not complete P2300
semantic contracts.

## Completion Signature Introspection

```cpp
#include <bexec/completion_signatures.hpp>
#include <bexec/sender.hpp>
```

### Querying a Sender's Completion Signatures

```cpp
using my_sigs = bexec::completion_signatures_of_t<MySender>;
// my_sigs is completion_signatures<set_value_t(int), set_error_t(std::exception_ptr), ...>
```

Environment-aware form (accounts for receiver environment influence on
signatures):

```cpp
using env_sigs = bexec::completion_signatures_of_t<MySender, MyEnv>;
```

For an environment query, the first available declaration wins.

1. `MySender::get_completion_signatures<MySender, MyEnv>()`
2. `MySender::completion_signatures`
3. `MySender::get_completion_signatures<MySender>()`

The last form keeps older senders usable with `into_variant` and both
`sync_wait` functions. Its signals must describe every environment where
the fallback is used. If a scheduler or stop token changes the signals,
provide the first form for that environment.

Use the same sender type and reference qualifiers as the call to `connect`.
For instance, query `completion_signatures_of_t<const S&, Env>` when reusing
a const sender. The `then`, `let_*` and `into_variant` adaptors connect their
upstream as a const reference in this case. Consuming a non-const rvalue can
select a different set of signals. If the upstream can only stop or fail in
that environment, `into_variant` has no value completion.

### Extracting Value Completion Types

```cpp
using values = bexec::value_types_of_t<MySender>;
// values is variant_or_empty<std::tuple<int>, std::tuple<std::string>>
// multiple alternatives → variant; one alternative → may be single tuple; zero → type_list<>
```

Environment-aware:

```cpp
using values = bexec::value_types_of_t<MySender, MyEnv>;
```

### Extracting Error Types

```cpp
using errors = bexec::error_types_of_t<MySender>;
// errors is variant_or_empty<std::exception_ptr, std::error_code>
// error types are extracted as individual types (not wrapped in tuples)
```

Environment-aware:

```cpp
using errors = bexec::error_types_of_t<MySender, MyEnv>;
```

### Checking for Stopped

```cpp
constexpr bool can_stop = bexec::sends_stopped<MySender>;
// or environment-aware:
constexpr bool can_stop_env = bexec::sends_stopped<MySender, MyEnv>;
```

### Compile-Time `noexcept` Extraction

Adaptors include `set_error_t(std::exception_ptr)` when an operation
can throw during storage, invocation or child setup. The checks follow
the expressions that each adaptor uses. For example, `into_variant`
constructs the selected tuple in place. A nonthrowing tuple constructor
is sufficient even if moving the completed tuple could throw.

`completion_signatures_of_t<S>` describes a sender before a receiver
environment is known. At that point `let_*`, `repeat_until` and `when_all`
can check factory calls and storage. They defer checking the child
connection because the child may need a scheduler supplied by `sync_wait`.

`completion_signatures_of_t<S, empty_env>` explicitly supplies an environment.
So do `error_types_of_t<S>` and `sender_in<S>` through their default argument.
In these queries a potentially throwing child connection contributes an
exception channel. The actual connection must also be nonthrowing whenever
the declared signatures omit that channel.

For [`when_all`](algorithms.md#when-the-group-can-report-an-exception),
the downstream environment determines whether registering the stop
callback can throw. Child storage and connection checks use the environment
with the group's stop token. A stoppable token alone adds no error type.

A sender with only metadata can participate in signature queries.
`when_all` checks each child's indexed receiver when testing `sender_to`,
so a metadata-only child keeps the group queryable and prevents connection.
If an upstream sender has no valid signatures in an environment,
`sender_in` is false for `into_variant` and `when_all_with_variant` in
that environment too.
See [algorithms.md](algorithms.md) for group and loop requirements.

### The `completion_signatures` Type

```cpp
using sigs = bexec::completion_signatures<
    bexec::set_value_t(int),
    bexec::set_value_t(std::string),
    bexec::set_error_t(std::exception_ptr),
    bexec::set_stopped_t()>;
```

`completion_signatures` provides compile-time introspection:

```cpp
// Count occurrences of a specific completion kind
constexpr std::size_t value_count = sigs::count_of<bexec::set_value_t>();  // 2
constexpr std::size_t error_count = sigs::count_of<bexec::set_error_t>();  // 1

// Iterate over all signatures (useful for testing or debugging)
sigs::for_each([]<class Sig>(Sig*) {
    // Sig is set_value_t(int), set_value_t(std::string), ...
});
```

### Utility Type Aliases

| Type | Purpose |
|------|---------|
| `bexec::variant_or_empty<Ts...>` | `std::variant<Ts...>` when non-empty, otherwise `type_list<>` |
| `bexec::single_type<T>` | Extracts identity from a single type (used for error type extraction) |

---

You have reached the end of the usage guide. For internals and protocol
specifications, see the [Design Documentation](../design/index.md).
