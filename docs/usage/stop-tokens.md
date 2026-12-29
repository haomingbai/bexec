# Stop Tokens

[← Algorithms](algorithms.md) · [Usage Guide](index.md) · [Next: Environments →](environments.md)

Real concurrency code needs a clean way to ask in-flight work to stop.
bexec provides `inplace_stop_source`, `inplace_stop_token`, and
`inplace_stop_callback` for lightweight, allocation-free cooperative
cancellation following the C++26 `std::inplace_stop_*` model.

## Basic Usage

```cpp
bexec::inplace_stop_source source;
auto token = source.get_token();

bexec::inplace_stop_callback cb{token, [] {
    // Called when stop is requested. Invoked at most once.
}};

source.request_stop();
```

## Lifetime Rules

`inplace_stop_source` is the sole owner of the stop state. Associated
`inplace_stop_token` and `inplace_stop_callback` objects do not extend that
state's lifetime. All uses of those associated objects, including callback
deregistration during `inplace_stop_callback` destruction, must occur before the
associated `inplace_stop_source` is destroyed.

This means:

- Destroy `inplace_stop_callback` objects before `inplace_stop_source`.
- Do not use a token after its `inplace_stop_source` has been destroyed.

## Thread Safety Guarantees

- `request_stop()` is thread-safe.
- `stop_requested()` is thread-safe.
- Callback registration is thread-safe relative to `request_stop()`.
- If stop has already been requested, registration invokes the callback
  immediately. It observes writes sequenced before the winning request.
  Other callbacks may still be running.
- Callback invocation is one-shot.
- Destroying a callback registration prevents future invocation if the callback
  has not already been selected for invocation.

## Callback Behavior

Constructing the stored callback can throw before the registration is linked.
The caller can catch that exception. Once invoked, the callback must return
without throwing. An exception escaping its body calls `std::terminate()`.

## `never_stop_token`

`never_stop_token` is a token that never requests stop. Receivers without a
receiver environment use it through the `empty_env` fallback. See
[environments.md](environments.md).

## Forwarding cancellation

Custom tokens used with parallel groups and futures must support one-shot
invocation and reentrant unregistration on the notifying thread. Unregistration
on another thread must wait for an active callback to finish. If registration
throws, no invocation may remain active or pending.

When an external request reaches `when_all`, the group counts the forwarder
until its internal stop request returns. The last participant delivers the
result, possibly on the cancelling thread before the outer request returns.
Keep the external source alive through that call.

---

**Next:** [Environments](environments.md) shows how stop tokens, allocators,
and schedulers are threaded through a sender graph.
