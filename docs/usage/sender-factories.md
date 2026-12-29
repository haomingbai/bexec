# Sender Factories

[← Basic Sender/Receiver](basic-sender-receiver.md) · [Usage Guide](index.md) · [Next: Completion Adaptors →](completion-adaptors.md)

Before building async pipelines, you need a way to start them. Sender factories
create senders that complete immediately with predefined results — great for
feeding initial inputs into a pipeline, returning fallback values, or testing.

`just` and `just_error` own decayed copies of their arguments.
An lvalue argument is copied directly into the sender. Connecting a copyable
sender as a const lvalue copies its payload directly into the operation,
so a potentially throwing move is never needed for that copy. Connecting
an rvalue moves its payload. Passing another sender as an argument stores
that sender as a value or error.

## `just`

`just(values...)` completes synchronously with `set_value(values...)`.

```cpp
auto op = bexec::connect(bexec::just(1, std::string{"hello"}), receiver{});
bexec::start(op);
// receiver receives set_value(1, std::string{"hello"})
```

Move-only values are supported when the sender is connected as an rvalue:

```cpp
auto op = bexec::connect(
    bexec::just(std::make_unique<int>(42)),
    receiver{});
bexec::start(op);
// receiver receives set_value(std::unique_ptr<int>)
```

## `just_error`

`just_error(error)` completes with `set_error(error)`.

```cpp
auto error_op = bexec::connect(
    bexec::just_error(std::string{"failed"}),
    receiver{});
bexec::start(error_op);
// receiver receives set_error(std::string{"failed"})
```

## `just_stopped`

`just_stopped()` completes with `set_stopped()`.

```cpp
auto stopped_op = bexec::connect(
    bexec::just_stopped(),
    receiver{});
bexec::start(stopped_op);
// receiver receives set_stopped()
```

---

**Next:** [Completion Adaptors](completion-adaptors.md) explains how to
transform results with `then`, `upon_error`, `upon_stopped`, and
`into_variant`.
