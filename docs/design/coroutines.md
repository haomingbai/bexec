# Coroutines

[← Counting Scopes](counting-scope.md) · [Design Index](index.md)

This chapter explains how bexec bridges senders and C++20 coroutines without
extra operation allocations.

## Design Overview

`as_awaitable(value, promise)` preserves native awaitables and converts
single-value senders into `sender_awaitable<Sender, Promise>`.
`with_awaitable_senders<Promise>` supplies the promise `await_transform`,
continuation storage, and stopped propagation hook.

The continuation API is intentionally the one specified by
[P2300R10's `execution::with_awaitable_senders`](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2024/p2300r10.html#exec.with.awaitable.senders);
it is not extra state introduced solely for `bexec::task`.
`set_continuation` records both the caller handle and a type-erased function
that invokes the caller promise's `unhandled_stopped`.
Consequently, a stopped sender transfers directly through the coroutine call
chain without resuming coroutine bodies or becoming catchable by
`catch (...)`. `task` adds only its root policy: recording a stopped result when
there is no calling coroutine. For a non-task promise with no caller-side
stopped handler, bexec uses its project-wide assert/unreachable failure
convention where P2300 specifies termination.

## Awaitable Storage

The awaitable receiver stores one pointer back to its owning awaitable. The
awaiter stores the result slot, error, continuation, promise pointer, and child
operation. The operation is initialized directly from
`connect(sender, receiver{*this})`, which supports non-movable operation states
without `manual_lifetime` or a separate allocation. Guaranteed copy elision
constructs the non-movable awaitable directly in the coroutine frame.

Successful sender completion supports no value, `set_value()`, or one
`set_value(T)`. Multiple value alternatives and multi-argument value
completions are rejected. Error values are converted to `exception_ptr`;
stopped completion invokes `promise.unhandled_stopped()` and transfers to the
stored continuation.

## `task<T>` And `generator<T>`

`task<T>` remains lazy and retains `start()`, `done()`, and `result()`. Its
promise inherits the sender-awaiting mixin. Awaiting an rvalue task uses
the sender bridge. The connected task delivers a value or error at final
suspend. If a child stops, the task reports stopped while suspended at the
await point. A task waiting for an asynchronous operation must remain alive
and must not be manually resumed. Its promise does not inherit the connecting
receiver's stop token.

`generator<T>` is a separate synchronous coroutine type. It is a move-only,
single-pass input range using `default_sentinel_t`; each `co_yield` stores one
`T` in the promise. It deliberately rejects `co_await`, avoiding an asynchronous
readiness state that a normal input iterator cannot represent.

No operation-specific allocation is performed by these helpers. Coroutine
frame allocation remains controlled by the compiler and coroutine ABI.
