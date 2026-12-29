# Counting Scopes

[← Environments](environments.md) · [Usage Guide](index.md) · [Next: Coroutines →](coroutines.md)

Static algorithms like `when_all` work great when you know all child senders up
front. When work is launched dynamically and you still need structured lifetime
guarantees — wait until everything finishes, and optionally cancel it — use a
counting scope.

`simple_counting_scope` tracks an association count; `counting_scope` adds
cooperative cancellation via `request_stop()`.

## A Typical Scope Workflow

Using a scope follows four steps: create the scope, get a token to attach work,
close the scope when no more work should enter, and wait on `scope.join()`
before the scope is destroyed:

```cpp
bexec::counting_scope scope;
auto token = scope.get_token();

// Launch fire-and-forget work tracked by the scope
bexec::spawn(bexec::just() | bexec::then([]() noexcept {
    // ...
}), token);

// Or launch work whose result you want later
auto future = bexec::spawn_future(bexec::just(42), token);
auto result = bexec::this_thread::sync_wait(std::move(future));

// Stop accepting new work and wait for everything in flight to finish
scope.close();
(void)bexec::this_thread::sync_wait(scope.join());
```

## Scope State Machine

```mermaid
stateDiagram-v2
    [*] --> open

    open --> open_joining: join() started and count > 0
    open --> joined: join() started and count == 0
    open --> closed: close()
    open_joining --> closed_joining: close()
    open_joining --> joined: count == 0
    closed --> closed_joining: join() started and count > 0
    closed --> joined: join() started and count == 0
    closed_joining --> joined: count == 0

    note right of open: Can accept work
    note right of open_joining: Can accept work while join waits
    note right of closed: New work rejected<br/>Existing work still valid
    note right of joined: Count is zero. Scheduled join callbacks may still be pending.

    joined --> [*]
```

## `associate`

`associate(sender, token)` is a pipeable sender adaptor that ties a sender's
lifetime to a scope without heap allocation:

```cpp
auto associated = bexec::just(42) | bexec::associate(token);
auto result = bexec::this_thread::sync_wait(std::move(associated));
// result contains 42 when the scope accepted the association
```

When `associate` runs, it wraps the child with `token` and tries to acquire an
association. If the scope accepts it, the association stays alive until the
connected operation state is destroyed. If the scope rejects it (e.g., after
`close()`), starting the operation completes with `set_stopped()` without
connecting or starting the child.

Ownership and connection details:

- Both built-in scope tokens copy an lvalue child into the adaptor. Connecting
  as an rvalue consumes that child directly; connecting a copyable adaptor as a
  const lvalue copies it and acquires a separate association.
- Moving the adaptor can throw if moving its child can throw. If connecting the
  child throws, the consumed child is destroyed before the association is
  released, and the exception propagates from `connect`.
- A signature query needs only the wrapped sender's metadata; `sender_to` also
  checks that the wrapped child can connect in the receiver's environment.

## `spawn`

`spawn(sender, token)` is a consumer CPO, not a sender member operation. It
wraps and connects the child into heap-backed state, then attempts association.
If association succeeds, it starts that already-connected operation. If the
scope rejects the association, the child is destroyed without being started.
Detached work can only deliver `set_value()` or `set_stopped()`. The check
uses the environment seen by the wrapped sender. With `counting_scope`, that
includes a token combining the scope and receiver stop requests. A future
whose callback registration can throw in that environment needs a consumer
that handles errors, such as `sync_wait` with a suitable sender.

```mermaid
sequenceDiagram
    participant U as User
    participant SC as Scope
    participant SP as spawn
    participant H as Heap (spawn_operation)
    participant CH as Child Sender

    U->>SP: spawn(sender, token)
    SP->>H: allocate (via get_allocator)
    H->>CH: wrap + connect
    H->>SC: try_associate()

    alt Association accepted
        H->>CH: start
        CH-->>H: set_value() / set_stopped()
        Note over H,CH: Wait for both terminal delivery and start returning, in either order
        H->>H: destroy + deallocate
        H->>SC: release saved association
    else Association rejected
        H->>H: destroy + deallocate
    end
```

```cpp
bexec::spawn(bexec::just() | bexec::then([]() noexcept {
    // Fire-and-forget work
}), token);
```

## `spawn_future`

`spawn_future(sender, token)` is likewise an independent consumer CPO. It
connects the wrapped child inside heap-backed future state before attempting
association. It starts the child only when association succeeds, and returns a
move-only sender that later consumes the stored result:

```mermaid
sequenceDiagram
    participant U as User
    participant SF as spawn_future
    participant ST as Future State (heap)
    participant CH as Child Sender

    U->>SF: spawn_future(sender, token)
    SF->>ST: allocate
    ST->>CH: wrap + connect
    ST->>ST: try_associate()

    alt Association OK
        ST->>CH: start(child operation)
        SF-->>U: future_sender
        alt Consume
            U->>ST: connect + start
            CH-->>ST: terminal signal (may already be stored)
            ST-->>U: result or cancellation
        else Abandon before completion
            U->>ST: destroy future_sender
            ST->>CH: request_stop()
            Note over ST,CH: Keep state until stop returns and the child completes
        end
        Note over ST: Last user frees storage, then releases the association
    else Scope closed/joined
        ST->>ST: store set_stopped()
        SF-->>U: future_sender
        U->>ST: sync_wait / connect + start
        ST-->>U: nullopt (stopped)
    end

```

```cpp
auto future = bexec::spawn_future(bexec::just(42), token);
auto result = bexec::this_thread::sync_wait(std::move(future));

if (result) {
    auto [value] = *result;
}
```

### spawn_future Behavior Details

- If the scope is already closed or joined, `spawn_future` does not start the
  input sender and the returned sender completes with `set_stopped()`. The
  child operation was nevertheless connected before association was attempted,
  as required by the C++26 execution wording.
- Destroying a pending future **abandons the future and requests stop**.
  The association remains live until the stop request has returned and the
  child has finished, in either order. Discarding a ready future releases
  its stored result immediately.
- A receiver stop request wins if the child has not committed its result.
  The future commits `set_stopped()` before forwarding stop, even if the child
  recovers synchronously. An already committed result wins over cancellation.
  After a stopped delivery, `join()` can still be waiting for the child.
- If callback registration throws, the future abandons the child and reports
  the exception. Environments with potentially throwing registration add
  `set_error_t(std::exception_ptr)` to the completion signatures.

## Scope Lifecycle

### `close()`

Prevents new associations. Existing work remains valid.

### `join()`

Returns a sender that completes when the association count reaches zero. Starting
a join does **not** immediately close a non-empty open scope to new work; the
scope still accepts associations while it is `open_joining`. Once the count
reaches zero, the join path closes the scope before completing.

```cpp
scope.close();
auto result = bexec::this_thread::sync_wait(scope.join());
```

Connecting `join()` requires a receiver environment whose `get_scheduler`
provides a scheduler that follows the
[scheduling step protocol](scheduling.md#starts_on-and-on).
This constraint applies even when the scope is empty and the join completes
inline. `this_thread::sync_wait(scope.join())` supplies a suitable scheduler.

For a deferred join, releasing the last association starts the receiver's
schedule sender. The join completes on `set_value()` and forwards
`set_error(E)` or `set_stopped()`. If creating or connecting the schedule
sender throws, the join reports `set_error(std::exception_ptr)`.

Every association needs a release path independent of the join. In
`when_all(std::move(work), scope.join())`, an associated operation can keep
its association until the group is destroyed, while the group waits for
that same association. A retained future can also keep a scope open.
Finish the group and destroy its operations before waiting for the scope.

```cpp
bexec::simple_counting_scope s;
auto work = bexec::associate(bexec::just(), s.get_token());
s.close();
(void)bexec::this_thread::sync_wait(std::move(work));
(void)bexec::this_thread::sync_wait(s.join());
```

### Destruction

For portable use, close a used scope and wait for its started joins to
complete. Keep the scope alive through all calls and token uses. Tokens and
associations borrow the scope.

For compatibility, bexec also permits destruction when the count has drained
and no join is in progress, even if no join was started. An outstanding
association or a set join-running bit triggers `std::terminate()`.

## `simple_counting_scope` vs `counting_scope`

- `simple_counting_scope` only tracks the association count (`close()`, `join()`).
- `counting_scope` additionally owns an `inplace_stop_source`; its token wraps
  child senders so scope stop requests are visible through `get_stop_token` to
  children. Call `request_stop()` to trigger cooperative cancellation.
  See [task cancellation](coroutines.md#cancellation-inside-a-task) for the boundary at an awaited sender.

```cpp
bexec::counting_scope scope;        // with cancellation support
bexec::simple_counting_scope scope; // count only
```

---

**Next:** [Coroutines](coroutines.md) shows how to write sender-based workflows
in natural sequential style with `co_await`.
