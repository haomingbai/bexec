# Completion Adaptors

[← Sender Factories](sender-factories.md) · [Usage Guide](index.md) · [Next: Let Adaptors →](let-adaptors.md)

Once you have a sender, you usually want to transform its result, turn an error
into a fallback value, or recover from cancellation. That is what `then`,
`upon_error`, and `upon_stopped` are for — each intercepts one completion kind
and maps it to a `set_value` completion. `into_variant` collapses multiple
value shapes into a single `std::variant`.

All adaptors can be used as free functions or through pipe syntax.

For `then` and `upon_*`, the stored callable runs as an lvalue. It must
accept every signature of the selected kind. Other completion kinds pass
through unchanged. An incompatible default signature rules out both
direct and piped calls. If only a receiver environment changes the
arguments to an incompatible set, `sender_in<Sender, Env>` is false.

Piping a named closure copies its callable directly into the sender.
For a move-only callable use `sender | std::move(closure)` or pipe a
temporary closure.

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

### Void Return

If `fn` returns `void`, the downstream receiver gets `set_value()` with no values.

### Exceptions

When exceptions are enabled, exceptions thrown by `fn` are delivered as
`set_error(std::exception_ptr)`. With exceptions disabled, throwing callables are
not supported.

### Forwarding

Non-selected completions (`set_error`, `set_stopped`) are forwarded unchanged to
the downstream receiver.

## `upon_error`

`upon_error(fn)` transforms `set_error`. Upstream `set_error(error)` is mapped
to `set_value(fn(error))`.

```cpp
auto recovered = bexec::just_error(5) | bexec::upon_error([](int code) {
    return code + 1;
});
// receiver receives set_value(6)
```

## `upon_stopped`

`upon_stopped(fn)` transforms `set_stopped`. Upstream `set_stopped()` is mapped
to `set_value(fn())`.

```cpp
auto fallback = bexec::just_stopped() | bexec::upon_stopped([] {
    return 42;
});
// receiver receives set_value(42)
```

## Adaptor Composition

```mermaid
flowchart LR
    J["just(1)"] --> T["then(x → x+1)"]
    T --> U["upon_error(e → 0)"]
    U --> S["upon_stopped(() → -1)"]
    S --> R["receiver"]

    T -.->|"set_error / set_stopped<br/>forwarded through"| U
    U -.->|"set_stopped<br/>forwarded through"| S
```

## Direct Call Syntax

In addition to pipe syntax, adaptors can be called directly:

```cpp
auto s = bexec::then(bexec::just(1), [](int x) { return x + 1; });
```

## Completion Signature Transformation

`then`, `upon_error`, and `upon_stopped` forward the callable result directly.
A callable returning `T&` produces `set_value_t(T&)`. The caller must keep the
referent alive through delivery. A void result produces `set_value_t()`.
A potentially throwing invocation adds `set_error_t(std::exception_ptr)`.
Non-selected signatures are preserved. A failed upstream connection throws
from `connect` before the operation starts.

## `into_variant`

`into_variant(sender)` maps every successful value completion into a single
`std::variant<std::tuple<...>, ...>` value. Duplicate tuple alternatives are
removed from the variant type. Errors and stopped completion are forwarded
unchanged.

Each tuple is constructed directly inside the variant from the incoming
arguments. Only a potentially throwing tuple construction introduces an
exception error channel. Each input to `when_all_with_variant` must have
a value signature, as required by `into_variant`.

The alternatives come from the upstream signatures in the receiver's
environment. For example, a future that normally delivers an `int` may have
an `upon_error` handler returning a `double`. If stop registration can fail,
the variant includes both `std::tuple<int>` and `std::tuple<double>`. The
recovery value keeps its original type.

```cpp
auto s = bexec::into_variant(maybe_int_or_string());
// If maybe_int_or_string can complete as set_value(int) or set_value(std::string)
// the result is set_value(std::variant<std::tuple<int>, std::tuple<std::string>>)
```

`when_all_with_variant` internally applies `into_variant` to each child sender
before passing them to `when_all`.

---

**Next:** When a continuation needs to launch another *sender* (instead of
returning a plain value), reach for [Let Adaptors](let-adaptors.md).
