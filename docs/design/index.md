# Design

bexec is a compact, header-only C++20 sender/receiver library focused on
readable member customization, predictable lifetimes, and low-overhead
intrusive primitives. Rather than reproducing the full size of P2300, it
implements the core vocabulary and algorithms that everyday concurrency code
relies on, with explicit contracts where behavior is intentionally narrowed.

## Component Map

```mermaid
graph TB
    subgraph "Public API"
        CPO["CPOs<br/>start / connect / schedule<br/>set_value / set_error / set_stopped<br/>get_env / query"]
        SENDERS["Sender Factories<br/>just / just_error / just_stopped"]
        ADAPTORS["Adaptors<br/>then / upon_* / let_*<br/>into_variant / when_all<br/>repeat_until / starts_on / on"]
        SCHED["Scheduling<br/>run_loop / sync_wait"]
        SCOPES["Scopes<br/>counting_scope / associate<br/>spawn / spawn_future"]
        TASK["Coroutines<br/>task&lt;T&gt; / generator&lt;T&gt;<br/>sender awaitables"]
    end

    subgraph "Internal Detail"
        STORAGE["Type-Erasure Storage<br/>manual_lifetime<br/>manual_variant"]
        META["Metadata<br/>type_list / completion_signatures<br/>signature transforms"]
    end

    CPO --> SENDERS
    CPO --> ADAPTORS
    CPO --> SCHED
    CPO --> SCOPES
    ADAPTORS --> STORAGE
    SCHED --> STORAGE
    SCOPES --> STORAGE
    ADAPTORS --> META
    SENDERS --> META
```

## Chapters

| Chapter | Contents |
|---------|----------|
| [core-model.md](core-model.md) | Concepts, member-based CPOs, completion signatures, ownership, and environments |
| [storage-and-adaptors.md](storage-and-adaptors.md) | `manual_lifetime` / `manual_variant`, `then`/`upon_*`, `into_variant`, and `let_*` operation states |
| [scheduling-and-algorithms.md](scheduling-and-algorithms.md) | `run_loop`, `starts_on`/`on`, `sync_wait`, `repeat_until`, and `when_all` |
| [stop-token.md](stop-token.md) | Lock-free-read, mutex-free `inplace_stop_*` protocol specification |
| [counting-scope.md](counting-scope.md) | Packed-atomic `counting_scope`, joiner stack, `associate`, `spawn`, and `spawn_future` |
| [coroutines.md](coroutines.md) | `as_awaitable`, `with_awaitable_senders`, `task<T>`, and `generator<T>` |
