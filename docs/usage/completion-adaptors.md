# Completion Adaptors

[← Sender Factories](sender-factories.md) · [Usage Guide](index.md) · [Next: Let Adaptors →](let-adaptors.md)

Once you have a sender, you usually want to transform its result, turn an error
into a fallback value, or recover from cancellation. `then`, `upon_error`, and
`upon_stopped` each intercept one completion channel and map it to a
`set_value` completion, while letting the other channels pass through
unchanged. `into_variant` normalizes senders with multiple value shapes into a
single `std::variant`.

All adaptors work with pipe syntax (`sender | bexec::then(fn)`) or as direct
calls (`bexec::then(sender, fn)`).

## Pipeline Transformation

```mermaid
flowchart LR
    subgraph Upstream
        J["just(1)"]
    end

    subgraph "then(fn)"
        T_IN["set_value(int)"]
        T_FN["fn(int) → result"]
        T_OUT["set_value(result)"]
        T_ERR["set_error(exception_ptr)"]
        T_IN --> T_FN
        T_FN --> T_OUT
        T_FN -.->|throw| T_ERR
    end

    subgraph Downstream
        R["receiver"]
    end

    J -->|"set_value(1)"| T_IN
    T_OUT -->|"set_value(...)"| R
    T_ERR -->|"set_error(...)"| R

    J -.->|"set_error / set_stopped<br/>(forwarded unchanged)"| R
```

## `then`

`then(fn)` transforms `set_value`. Upstream `set_value(args...)` is mapped to
`set_value(fn(args...))`.

```cpp
auto s = bexec::just(1) | bexec::then([](int x) {
    return x + 1;
});
// receiver receives set_value(2)
```

- **Void return:** If `fn` returns `void`, the downstream receiver gets
  `set_value()` with no arguments.
- **Exceptions:** When exceptions are enabled, exceptions thrown by `fn` are
  caught and delivered as `set_error(std::exception_ptr)`.
- **Forwarding:** `set_error` and `set_stopped` bypass `fn` and go straight to
  the downstream receiver.

## `upon_error`

`upon_error(fn)` intercepts `set_error(error)` and turns it into
`set_value(fn(error))` — useful for mapping errors to default or fallback
values.

```cpp
auto recovered = bexec::just_error(5) | bexec::upon_error([](int code) {
    return code + 1;
});
// receiver receives set_value(6)
```

## `upon_stopped`

`upon_stopped(fn)` intercepts `set_stopped()` and turns it into
`set_value(fn())`.

```cpp
auto fallback = bexec::just_stopped() | bexec::upon_stopped([] {
    return 42;
});
// receiver receives set_value(42)
```

## Composing Adaptors

Because each adaptor only touches its own channel, you can chain them together
to handle all three outcomes in one pipeline:

```mermaid
flowchart LR
    J["just(1)"] --> T["then(x → x+1)"]
    T --> U["upon_error(e → 0)"]
    U --> S["upon_stopped(() → -1)"]
    S --> R["receiver"]

    T -.->|"set_error / set_stopped<br/>forwarded through"| U
    U -.->|"set_stopped<br/>forwarded through"| S
```

```cpp
auto pipeline = bexec::just(1)
              | bexec::then([](int x) { return x + 1; })
              | bexec::upon_error([](auto&&) { return 0; })
              | bexec::upon_stopped([] { return -1; });
```

Direct call syntax is also available when you prefer not to pipe:

```cpp
auto s = bexec::then(bexec::just(1), [](int x) { return x + 1; });
```

## `into_variant`

Some senders can succeed with more than one value shape — for example,
`set_value(int)` on one path and `set_value(std::string)` on another.
`into_variant(sender)` collapses every value completion into a single
`std::variant<std::tuple<...>, ...>` value, removing duplicate tuple
alternatives. Errors and stopped completions pass through unchanged.

```cpp
auto s = bexec::into_variant(maybe_int_or_string());
// set_value(std::variant<std::tuple<int>, std::tuple<std::string>>)
```

Each tuple is constructed directly inside the variant from the incoming
arguments; only a potentially throwing tuple construction introduces a
`set_error(std::exception_ptr)` channel. The variant's alternatives are
computed in the receiver's environment, so environment-dependent recovery
handlers (such as an `upon_error` that returns a `double` when stop callback
registration can throw) are included automatically.

`when_all_with_variant` applies `into_variant` to each child sender before
passing them to `when_all`, so every input to `when_all_with_variant` must have
at least one value signature.

## Callable Rules and Signatures

- **Lvalue invocation:** The stored callable runs as an lvalue and must accept
  every signature of the selected completion kind. An incompatible default
  signature is rejected for both direct and piped calls; if only a receiver
  environment makes the arguments incompatible, `sender_in<Sender, Env>` is
  `false`.
- **Move-only callables:** Piping a named closure copies its callable into the
  sender. For a move-only callable, pipe a temporary closure or write
  `sender | std::move(closure)`.
- **Return types and errors:** The callable's return value is forwarded
  directly (returning `T&` produces `set_value_t(T&)`, so keep the referent
  alive through delivery; `void` produces `set_value_t()`). A potentially
  throwing invocation adds `set_error_t(std::exception_ptr)`. Non-selected
  signatures are preserved, and a failed upstream `connect` throws before the
  operation starts.

---

**Next:** When a continuation needs to launch another *sender* (instead of
returning a plain value), reach for [Let Adaptors](let-adaptors.md).
