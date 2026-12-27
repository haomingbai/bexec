# bexec

bexec is a small C++20 sender/receiver concurrency library inspired by P2300.
It is intended as a temporary, practical bridge while standardized C++26
execution support becomes widely available in mainstream stable toolchains.

This is not a full P2300 implementation. The current code is a C++26-aligned
subset with a member-customization API, environment-aware P2300-style
completion signatures, small schedulers, in-place stop tokens, simple
environment queries, sender factories/adaptors, and focused tests.

## Upgrading to 0.3

Recompile consumers with the new headers. Let the RAII association release
its own scope count. The token no longer exposes `disassociate()`. Environment
queries and `get_env()` must satisfy the nonthrowing contract, including any
required copy. The two `this_thread` wait algorithms are function objects.
Ordinary calls keep the same syntax.

## What It Is

- A header-only C++20 library with an umbrella header at
  `include/bexec/bexec.hpp` and feature headers under `include/bexec/`.
- Role-oriented public headers for operation states, receivers, senders,
  schedulers, queries, and completion signatures.
- A minimal sender/receiver vocabulary:
  - `start`
  - `connect`
  - `schedule`
  - `set_value`
  - `set_error`
  - `set_stopped`
- Member-based customization. For example, `connect(sender, receiver)` calls
  `sender.connect(receiver)`.
- Basic sender factories and adaptors:
  - `just`
  - `just_error`
  - `just_stopped`
  - `then`
  - `upon_error`
  - `upon_stopped`
  - `let_value`
  - `let_error`
  - `let_stopped`
  - `into_variant`
  - pipe syntax: `sender | then(fn)`
- A stack-owned `run_loop` scheduler for `this_thread::sync_wait`, tests, and
  small local scheduling scenarios.
- Minimal `inplace_stop_source`, `inplace_stop_token`, and
  `inplace_stop_callback`.
- Minimal environment/query support with `get_env`, `query`,
  `get_stop_token`, `get_allocator`, `get_scheduler`, and
  `get_delegation_scheduler` tags.
- `repeat_until` for sequential repetition using a sender factory.
- `when_all` for structured startup, value aggregation, raw error delivery,
  first-terminal stop propagation, and downstream cancellation propagation.
- `when_all_with_variant` for child senders with multiple value alternatives.
- `starts_on(scheduler, sender)` and `on(scheduler, sender)`.
- Standard-style `simple_counting_scope`, `counting_scope`, public
  `associate`, detached `spawn`, and `spawn_future` for scope-tracked eager
  work.
- `bexec::this_thread::sync_wait(sender)` and
  `bexec::this_thread::sync_wait_with_variant(sender)`.
- Coroutine integration:
  - lazy, awaitable `task<T>` / `task<void>`;
  - sender awaiting through `as_awaitable` and
    `with_awaitable_senders<Promise>`;
  - synchronous single-pass `generator<T>`.

## Upgrading to 0.3

Recompile consumers with the new headers. Let the RAII association release
its own scope count. The token no longer exposes `disassociate()`. Environment
queries and `get_env()` must satisfy the nonthrowing contract, including any
required copy. The two `this_thread` wait algorithms are function objects.
Ordinary calls keep the same syntax.

## What It Is Not

- It is not a complete implementation of P2300.
- It does not use `tag_invoke`.
- It does not depend on `stdexec`.
- It does not provide domains, bulk execution, `let_async_scope`, advanced
  scheduler properties, or ABI-stable boundaries.
- It does not provide the nonstandard `bexec::sync_wait` alias or
  `on(sender, scheduler)` overload.

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Tests are built as feature targets rather than one monolithic executable.
CTest registers `basic`, `integration`, and `stress` runs inside every feature:
the corresponding sources live under `tests/basic/`, `tests/integration/`,
and `tests/stress/`. The test build uses an installed GoogleTest package when
available and otherwise downloads a pinned release. GoogleTest is neither
located nor downloaded when `BEXEC_BUILD_TESTS=OFF`.

```sh
# Build all feature tests and independent-header compile checks.
cmake --build build --target bexec_tests

# Run all cases for one feature.
ctest --test-dir build -L run_loop --output-on-failure

# Run the bounded stress cases for every feature.
ctest --test-dir build -L stress --output-on-failure

# Increase stress iterations by a factor from 1 through 100.
BEXEC_STRESS_MULTIPLIER=10 \
  ctest --test-dir build -L stress --output-on-failure
```

The project builds tests and examples by default. Disable them with:

```sh
cmake -S . -B build -DBEXEC_BUILD_TESTS=OFF -DBEXEC_BUILD_EXAMPLES=OFF
```

## Benchmarks

Benchmarks live under `benchmarks/`, one executable per feature. Every case
comes in two flavors running the same logic — `.bexec` against this library
and `.stdexec` against the [stdexec](https://github.com/NVIDIA/stdexec)
reference implementation — so per-feature overheads can be compared side by
side. stdexec is fetched with FetchContent and is only downloaded when the
benchmarks are built.

```sh
# Configure with benchmarks enabled.
cmake -S . -B build -DBEXEC_BUILD_BENCHMARKS=ON

# Build every benchmark executable.
cmake --build build --target bexec_benchmarks

# Full timings; run from a Release build for meaningful numbers.
./build/benchmarks/bexec_bench_just

# All executables at once.
cmake --build build --target bexec_benchmarks && \
  ctest --test-dir build -L benchmark --output-on-failure
```

CTest registers each executable once in smoke mode (`--smoke` bounds the
per-case work, so the run only proves the benchmarks still execute). Useful
options accepted by every benchmark executable: `--filter=substr`,
`--min-time-ms=N`, `--rounds=N`, `--list`.

Where stdexec lacks a directly equivalent facility, the closest stdexec
mechanism is used and the difference is noted in the benchmark source
(`benchmarks/*.cpp`).

## Use as a Dependency

The exported target is always `bexec::bexec`. To use an installed copy with
CMake:

```cmake
find_package(bexec CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE bexec::bexec)
```

The installed `bexec.pc` also supports pkg-config, either directly or through
CMake:

```cmake
find_package(PkgConfig REQUIRED)
pkg_check_modules(BEXEC REQUIRED IMPORTED_TARGET bexec)
target_link_libraries(your_target PRIVATE PkgConfig::BEXEC)
```

Source-based inclusion remains supported. Tests and examples default to off
when bexec is a subproject:

```cmake
include(FetchContent)
FetchContent_Declare(
    bexec
    GIT_REPOSITORY https://github.com/haomingbai/bexec.git
    GIT_TAG v0.3.0
)
FetchContent_MakeAvailable(bexec)
target_link_libraries(your_target PRIVATE bexec::bexec)
```

For a local checkout, `add_subdirectory(path/to/bexec)` provides the same
target. Maintainers can generate both native packages with:

```sh
cmake -S . -B build/package \
  -DBEXEC_BUILD_TESTS=OFF -DBEXEC_BUILD_EXAMPLES=OFF
cpack --config build/package/CPackConfig.cmake -G DEB
cpack --config build/package/CPackConfig.cmake -G RPM
```

## Formatting

```sh
scripts/format.sh
```

The formatter auto-detects existing source directories and applies Google C++
style with `clang-format`.

Naming intentionally follows the C++ standard library rather than Google C++
names: use `snake_case` throughout, with trailing underscores for private data
members.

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

## Current Limitations

- Receiver customization is member-only and terminal receiver members must be
  `noexcept`: `r.set_value(...)`, `r.set_error(error)`, and
  `r.set_stopped()`.
- Sender customization is member-only: `sender.connect(receiver)`.
- Scheduler customization is member-only: `scheduler.schedule()`.
  `starts_on`, `on` and deferred scope joins require
  [scheduling steps](docs/usage/scheduling.md#starts_on-and-on) to send
  `set_value()` without arguments on success. Direct `schedule` calls preserve
  the sender's own payloads.
- `repeat_until(factory, predicate)` uses a sender-producing factory. Reusing
  the same operation state across iterations is intentionally not supported.
- `repeat_until` stores the most recent child value and forwards it when the
  predicate returns true.
- `when_all()` and `when_all_with_variant()` require at least one child sender.
- Plain `when_all` requires each child to have at most one value completion
  alternative. Use `when_all_with_variant` when a child has multiple possible
  value shapes.
- `associate(sender, token)` is a pipeable sender adaptor that adds a possible
  `set_stopped()` completion when association is rejected.
  `spawn(sender, token, env)` and `spawn_future(sender, token, env)` are
  independent scope consumers: each connects its wrapped child before trying
  to associate it, but starts that child only after association succeeds.
  `spawn` accepts detached senders that complete only with `set_value()` and/or
  `set_stopped()`.
  `spawn_future` returns a move-only sender that consumes the stored result.
  Destroying that returned sender before the child completes requests stop for
  the child. Join receivers must expose `get_scheduler` through their
  environment.
- Exception handling is decided entirely at compile time from the `noexcept`
  properties of template arguments (`if constexpr`). Receiver set_x members are
  `noexcept` contracts; value-construction and user-callable paths are wrapped
  in `try`/`catch` only when the involved types are not statically `noexcept`,
  translating a thrown exception into `set_error(std::exception_ptr)`.
  Adaptors that wrap a child `connect`/`start` capture exceptions the same way.
  The library does not track whether exceptions are enabled at compile time;
  building with exceptions disabled is the user's responsibility and is not
  guaranteed to compile.

See `docs/usage/`, `docs/design.md`, and `docs/maintenance.md` for details.
