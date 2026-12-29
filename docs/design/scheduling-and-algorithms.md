# Scheduling And Algorithms

[← Storage And Adaptors](storage-and-adaptors.md) · [Design Index](index.md) · [Next: Stop Tokens →](stop-token.md)

This chapter covers `run_loop`, `starts_on`/`on`, `sync_wait`, `repeat_until`,
and `when_all`.

## `run_loop` Model

`run_loop` is a stack-owned FIFO scheduler intended for local execution,
`sync_wait`, and tests. Scheduled operations derive from a small intrusive
operation node. Starting a schedule operation links that operation into the
loop queue; no `std::function` or heap allocation is needed for the scheduling
path.

`run()` blocks until `finish()` is requested and queued work has drained.
All enqueues must happen before the single finish call. Three mechanisms
cover different parts of the protocol.

1. **Detecting a waiter.** A producer publishes work or the finishing state,
   then checks `waiting_`. The single consumer registers, then checks both
   predicates. These operations share a sequentially consistent order. If
   the producer misses registration, its publication precedes the consumer's
   check. Both sides cannot miss each other.
2. **Entering sleep.** The consumer holds the wait mutex from registration
   until the condition variable atomically releases it and waits. A producer
   that sees a waiter locks that mutex before notifying. This closes the gap
   between a false predicate and sleep.
3. **Returning safely.** A consumer can observe a publication while a producer
   still needs the mutex or condition variable. The producer remains counted
   through notification. Before closing the queue the consumer waits for
   `producers_` to reach zero and checks for a final batch.

`sync_wait` uses a local `run_loop` and a receiver environment that answers both
`get_scheduler` and `get_delegation_scheduler` with that loop's scheduler.

## Scheduling Adaptors And `sync_wait`

The `scheduler` concept permits any schedule sender. The shared
[scheduling step](../usage/scheduling.md#starts_on-and-on) in `starts_on`, `on`
and deferred scope joins checks that every value completion has zero
arguments. The step takes its scheduler error types from the sender's
`set_error` signatures. A value's type or contents never select an error
channel. This leaves interpretation of status values to the application.

`starts_on(scheduler, sender)` first starts `schedule(scheduler)`. On
`set_value()` it connects and starts the child sender. It forwards schedule
errors and stopped signals to the downstream receiver.

`on(scheduler, sender)` starts the child through `starts_on`, stores the child
completion in-place, then schedules final delivery through
`get_scheduler(get_env(receiver))`. Connecting an `on` sender is ill-formed
when that scheduler query is unavailable.

The function objects `this_thread::sync_wait` and
`this_thread::sync_wait_with_variant` can be passed to generic code directly.
`bexec::this_thread::sync_wait(sender)` connects the sender to a receiver backed
by a local `run_loop`. Value completion returns
`std::optional<std::tuple<...>>`, stopped returns `std::nullopt`, and errors are
thrown. `sync_wait_with_variant` applies `into_variant` and returns
`std::optional<std::variant<std::tuple<...>, ...>>`.

## `repeat_until` State Machine

`repeat_until(factory, predicate)` uses a sender-producing factory. Each
iteration creates a fresh sender and connects it to an internal receiver.

This avoids restarting the same operation state, which would be invalid for
many senders.

The implementation handles synchronous and asynchronous completion with an epoch
counter:

- Before starting a child operation, the drain loop records the current epoch.
- The child receiver stores the child completion, including value arguments, in
  operation-owned storage.
- The child receiver and the drain loop race to advance the epoch after
  completion or `start()` return.
- The thread whose compare-exchange fails processes the stored completion: it
  runs the predicate, completes the receiver, or starts the next iteration.
- If the child completed before `start()` returned, the drain loop processes the
  stored completion and can continue directly.
- If `start()` returned before the child completed, the later asynchronous
  callback processes the stored completion and re-enters the drain loop when the
  predicate asks for another iteration.

Child values from the most recent successful iteration are forwarded when the
predicate returns true. Errors and stopped signals are propagated.
Cancellation is checked through the receiver environment before each iteration.

## `when_all` Operation State

`when_all` stores operation-owned state containing:

- the final receiver,
- an atomic count of pending children and active external stop forwarding,
- an internal `inplace_stop_source`,
- the first terminal error/stopped state,
- an optional error `std::variant`,
- in-place optional storage for each child value tuple.

The operation owns the state. Child receivers borrow it, and downstream
delivery may destroy it immediately. Two separate atomic decisions govern
that lifetime.

**Selecting the result.** The first child to report an error or stopped wins
the terminal flag and requests stop for its siblings. Each child writes its
own value slot. Only the winner can write the shared error slot. The flag
alone does not publish the error, since the write happens after the claim.

**Authorizing delivery.** Each child holds one count until its final
`arrive()`, including any request to stop siblings. The external callback
must acquire an additional count before invoking the internal stop source.
It can do so only while the count is positive. If the last arrival wins
the race, callback removal waits for the external callback to return.

The thread that decrements the count to zero acquires the preceding slot
writes and removes the callback before delivering. This includes the case
where the internal stop request finishes every child synchronously. The
group can deliver inside the outer stop callback once the internal request
has returned.

If the first terminal state was an error, the receiver gets the stored error as
its original error type. If it was stopped, the receiver gets `set_stopped()`.
If all children succeed, the stored value tuples are concatenated and delivered
as `set_value(args...)` in child order.
The final thread constructs the combined tuple under exception handling if
moving an element can throw. A failed move delivers `set_error(exception_ptr)`.
The original error is forwarded directly from its slot without another move.

**Deriving the error signatures.** The internal `std::variant` holds the
first error until all children finish. Each owned child error type appears
as a separate public error signature. The group adds `std::exception_ptr`
once if it needs to report an exception from its own operations.

Without an environment, the group checks only construction of the value
and error slots and movement of stored values. Given a receiver environment
`Env`, the group also checks construction of the downstream callback from
the token in `Env`. It uses the same construction test for every token
type. The operation stores the callback in place without allocating
memory for cancellation propagation.

The children see `env_with_stop_token<Env>`. In that environment, the group
checks storage and probes each child's `connect` with a receiver that exposes
the child environment. A potentially throwing connection contributes
`std::exception_ptr` even when registration is nonthrowing. If the resulting
signatures omit that error, the actual indexed child connections must also
be nonthrowing.
