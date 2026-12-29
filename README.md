# bexec

bexec is a small, header-only C++20 sender/receiver concurrency library
inspired by P2300. It gives you a clean, practical subset of execution
primitives today while keeping the API simple, readable, and easy to build on.

It focuses on a member-based customization API, environment-aware completion
signatures, local scheduling, cooperative cancellation, structured concurrency,
counting scopes, and coroutine integration — without the compile-time weight or
complexity of a full P2300 implementation.

## Features

- **Header-only C++20** with an umbrella header at
  [`include/bexec/bexec.hpp`](include/bexec/bexec.hpp) and focused,
  self-contained headers under `include/bexec/`.
- **Minimal sender/receiver vocabulary**: `start`, `connect`, `schedule`,
  `set_value`, `set_error`, and `set_stopped`, customized directly through
  member functions (no `tag_invoke`).
- **Sender factories and adaptors** with pipe syntax (`sender | then(fn)`):
  - Factories: `just`, `just_error`, `just_stopped`
  - Completion adaptors: `then`, `upon_error`, `upon_stopped`, `into_variant`
  - Continuation adaptors: `let_value`, `let_error`, `let_stopped`
- **Structured algorithms**:
  - `when_all` and `when_all_with_variant`
  - `repeat_until(factory, predicate)`
- **Scheduling and blocking waits**:
  - Stack-owned, intrusive FIFO `run_loop`
  - `starts_on(scheduler, sender)` and `on(scheduler, sender)`
  - `bexec::this_thread::sync_wait` and
    `bexec::this_thread::sync_wait_with_variant`
- **Cancellation and environments**:
  - `inplace_stop_source`, `inplace_stop_token`, `inplace_stop_callback`, and
    `never_stop_token`
  - `get_env`, `query`, `get_stop_token`, `get_allocator`, `get_scheduler`, and
    `get_delegation_scheduler`
- **Async scopes**:
  - `simple_counting_scope` and `counting_scope`
  - `associate`, detached `spawn`, and `spawn_future`
- **Coroutines**:
  - Lazy, awaitable `task<T>` / `task<void>`
  - Sender awaiting through `as_awaitable` and
    `with_awaitable_senders<Promise>`
  - Synchronous single-pass `generator<T>`

## Quick Examples

```cpp
#include <bexec/bexec.hpp>

struct receiver {
    void set_value(int) noexcept {}
    void set_error(std::exception_ptr) noexcept {}
    void set_stopped() noexcept {}
};

auto s = bexec::just(1) | bexec::then([](int x) { return x + 1; });
auto op = bexec::connect(std::move(s), receiver{});
bexec::start(op);
```

```cpp
auto result = bexec::this_thread::sync_wait(
    bexec::when_all(bexec::just(1), bexec::just(std::string{"ok"})));

if (result) {
    auto& [number, text] = *result;
}
```

```cpp
bexec::run_loop loop;
auto sched = loop.get_scheduler();

auto s = bexec::schedule(sched) | bexec::then([] {
    // Runs when loop.run() drains queued work.
});

auto op = bexec::connect(std::move(s), receiver{});
bexec::start(op);
loop.finish();
loop.run();
```

## Build And Test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Tests are organized by feature target, with `basic`, `integration`, and
`stress` suites under `tests/basic/`, `tests/integration/`, and
`tests/stress/`. The build uses an installed GoogleTest package when available
and otherwise downloads a pinned release (skipped when `BEXEC_BUILD_TESTS=OFF`).

```sh
# Build all feature tests and self-contained header compile checks.
cmake --build build --target bexec_tests

# Run all cases for one feature.
ctest --test-dir build -L run_loop --output-on-failure

# Run bounded stress cases across every feature.
ctest --test-dir build -L stress --output-on-failure

# Scale stress iterations (1..100).
BEXEC_STRESS_MULTIPLIER=10 \
  ctest --test-dir build -L stress --output-on-failure
```

Tests and examples are built by default. To disable them:

```sh
cmake -S . -B build -DBEXEC_BUILD_TESTS=OFF -DBEXEC_BUILD_EXAMPLES=OFF
```

## Use as a Dependency

The exported CMake target is always `bexec::bexec`.

With an installed package:

```cmake
find_package(bexec CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE bexec::bexec)
```

With pkg-config:

```cmake
find_package(PkgConfig REQUIRED)
pkg_check_modules(BEXEC REQUIRED IMPORTED_TARGET bexec)
target_link_libraries(your_target PRIVATE PkgConfig::BEXEC)
```

With `FetchContent` (tests and examples default to off when used as a
subproject):

```cmake
include(FetchContent)
FetchContent_Declare(
    bexec
    GIT_REPOSITORY https://github.com/haomingbai/bexec.git
    GIT_TAG v0.4.0
)
FetchContent_MakeAvailable(bexec)
target_link_libraries(your_target PRIVATE bexec::bexec)
```

For a local checkout, `add_subdirectory(path/to/bexec)` exports the same
target. Native packages can be generated with:

```sh
cmake -S . -B build/package \
  -DBEXEC_BUILD_TESTS=OFF -DBEXEC_BUILD_EXAMPLES=OFF
cpack --config build/package/CPackConfig.cmake -G DEB
cpack --config build/package/CPackConfig.cmake -G RPM
```

## Benchmarks

Benchmarks live under `benchmarks/`, one executable per feature. Each case runs
two implementations of the same logic — `.bexec` and `.stdexec` against
[stdexec](https://github.com/NVIDIA/stdexec) — so per-feature overheads can be
compared side by side. `stdexec` is fetched via `FetchContent` only when
benchmarks are enabled.

```sh
cmake -S . -B build -DBEXEC_BUILD_BENCHMARKS=ON
cmake --build build --target bexec_benchmarks

# Full timings (prefer a Release build for meaningful numbers).
./build/benchmarks/bexec_bench_just

# Smoke run across all benchmark executables.
ctest --test-dir build -L benchmark --output-on-failure
```

Every benchmark executable accepts `--filter=substr`, `--min-time-ms=N`,
`--rounds=N`, and `--list`.

## Scope And Design Choices

bexec intentionally stays compact:

- It does not use `tag_invoke` and does not depend on `stdexec`.
- Customization is member-only: `sender.connect(receiver)`,
  `scheduler.schedule()`, `op.start()`, and `noexcept` terminal members on
  receivers (`set_value`, `set_error`, `set_stopped`).
- It omits domains, bulk execution, `let_async_scope`, advanced scheduler
  properties, ABI-stable boundaries, the nonstandard `bexec::sync_wait` alias,
  and the `on(sender, scheduler)` overload.
- `starts_on`, `on`, and deferred scope joins follow the standard empty-value
  completion contract (`set_value()`) for scheduling steps. Direct
  `schedule(sched)` calls preserve whatever payload the scheduler sends.
- `when_all()` and `when_all_with_variant()` require at least one child sender.
  Plain `when_all` allows at most one value alternative per child; use
  `when_all_with_variant` otherwise.
- `repeat_until(factory, predicate)` takes a sender-producing factory rather
  than restarting a single operation state, and forwards the last child value
  when the predicate returns `true`.
- Exception handling is driven statically by `noexcept` properties using
  `if constexpr`; throwing paths are wrapped to deliver
  `set_error(std::exception_ptr)` only when the involved operations can throw.
  Building with exceptions disabled is not guaranteed to compile.

## Formatting

```sh
scripts/format.sh
```

The formatter applies Google C++ layout rules with `clang-format`. Naming
follows standard-library style: `snake_case` throughout, with trailing
underscores for private data members.

## Documentation

- [Usage Tutorial](docs/usage/index.md) — step-by-step guide from basic
  sender/receiver usage to scheduling, scopes, and coroutines.
- [Design Documentation](docs/design/index.md) — architecture, protocol
  specifications, and implementation rationale.
- [Maintenance Guide](docs/maintenance.md) — code layout, conventions, testing,
  and release hygiene.
