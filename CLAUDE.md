# CLAUDE.md

Vulkyrie is a C++26 game engine (work in progress): its own ECS, a custom rigid-body physics engine, and a Vulkan
renderer that so far draws one triangle. The engine is a set of static libraries, one per folder under `engine/`. On top
of them the repo builds `editor`, `examples/sandbox`, `vulky-cli`, `tests` and `benchmarks`.

## Where to look

| For | Read |
|---|---|
| Libraries and their dependencies, module naming, checklists for adding a module, library or dependency | `docs/architecture.md` |
| Renderer work: phases, status, target design, known bugs | `.claude/plans/renderer-engine-integration/README.md`, then that phase's document |
| The frame graph | `docs/renderer/frame_graph/frame_graph.md` |
| The job system | `docs/jobs/job_system.md` |
| The profiler: measuring your own code, the log's table of times, a timeline | `docs/core/profiler.md` |
| Writing benchmarks | `benchmarks/README.md` |
| GCC 16 module bugs and workarounds | "Open risks" in `.claude/plans/cpp-modules-migration-plan.md` |

`.claude/rules/` holds the rules for one area each: `modules.md`, `physics.md`, `renderer.md` and `testing.md`. Each loads
when you read, write or edit a file in its area. A shell edit (`sed -i`, a script) doesn't load it, so read a file there
first.

## Hard rules

1. **Never expose an internal API publicly,** in any library or build, tests and benchmarks included. Clients could then
   depend on code that may change at any time. A private file is an `:internal.` partition that exports nothing, and its
   tests join its module; `modules.md` and `testing.md` have the details. If a task seems to need private code from
   outside its module, stop and ask.
2. **Nothing compiles twice.** Code that both tests and benchmarks need goes in `tests/support/`, a library both link.
3. **A library imports only the engine libraries it lists** in its `engine/<lib>/CMakeLists.txt`. An unlisted import still
   compiles if a listed library brings it in, so check the list yourself. Add a dependency only where the graph in
   `docs/architecture.md` allows it.

## Build, test, run

```bash
cmake --preset <preset>                      # configure
cmake --build --preset <preset>              # build
build/<preset>/tests/tests                   # all tests
build/<preset>/tests/tests "[physics]"       # by tag, or by name: "Test case name"
```

- **Presets** are `[<compiler>-]<target-set>-<config>`: compiler `clang-`, `gcc-`, `msvc-` or none (system default);
  target set `all`, `examples`, `cli`, `tests` or `benchmarks`; config `debug`, `release` or `release-profiling`.
  Only `release` leaves the profiler out (`VE_PROFILING` is 0). Use **`clang-all-debug`** unless told otherwise. Clang 23
  and GCC 16 are verified; the MSVC and MinGW (`-win`) presets have never been built.
- **Commands:** `/build`, `/test` and `/format-check` for one step, `/verify` before calling engine work done, and
  `/compare-benchmarks` when a change might affect speed.
- **Warnings fail the build:** `-Wall -Wextra -Wconversion -Wsign-conversion -Wpedantic -Werror`.
- **Files are globbed.** A new `.cpp` or `.cppm` needs no CMake edit.
- **The apps** are `build/<preset>/editor/editor` and `build/<preset>/examples/sandbox/sandbox`. They find their shaders from any
  working directory.
- Building needs CMake 4.5, Ninja, and vcpkg with `VCPKG_ROOT` set. `README.md` covers building without presets and
  editor setup.

## Code conventions

**Naming**
- Types and public methods are `PascalCase`; private methods are `camelCase`.
- Private and protected members are `mMemberName`, in every new member, whatever the file around it uses. Many files still have
  `_memberName`; Raj is renaming those separately, so don't rename them as part of other work.
- Everything is in namespace `Vulkyrie`.

**Types** (`engine/core/types.cppm`): use `u8`–`u64`, `i8`–`i64`, `f32` and `f64` instead of the built-in types, and
`Scope<T>`/`CreateScope<T>()` and `Ref<T>`/`CreateRef<T>()` for `unique_ptr` and `shared_ptr`.

**Macros** (`engine/core/vulkyrie_macros.hpp`)

| Macro | Use |
|---|---|
| `VE_INLINE` | Force-inline. Trivial accessors are `[[nodiscard]] VE_INLINE` |
| `VE_DELETE_MOVE_AND_COPY(Type)`, `VE_DELETE_COPY`, `VE_DELETE_MOVE` | Any class that holds references or shouldn't be copied, instead of deleting each member by hand |
| `VE_RETURN_ON_FAILURE(expr)` | Return early when a `StatusCode` isn't `Successful` |
| `VFATAL`, `VERROR`, `VWARN`, `VINFO`, `VDEBUG`, `VTRACE` | Logging, `std::format` style. `VE_LOG_LEVEL` decides which are compiled in; the first two always are |
| `VASSERT`, `VASSERT_EXPR` | Log and trap in Debug builds, nothing in Release |
| `VE_PROFILE_SCOPE("Physics - Broadphase")` | Measure to the end of the block while the profiler is on. The name must be a string literal |
| `VE_PROFILE_WAIT("Renderer - Wait")` | The same, for a block that only waits |
| `VE_PROFILE_END_FRAME()`, `VE_PROFILE_SKIP_FRAME()` | End a frame, or one that wasn't drawn. `Engine` calls them, so an app doesn't |

**Comments:** every public type and method has a `/** @brief ... */` comment, with `@param` and `@returns`, even when the
name seems clear.

**Formatting** is `.clang-format` (160 columns), for `.cppm` files too. `.clang-tidy` turns some checks off, so read it
before assuming one applies.

## Plan files

Plan Mode names each new file in `.claude/plans/` before it has any content. **Before calling `ExitPlanMode`, rename it** to
a kebab-case name that says what it plans, such as `memory-subsystem-phase-0-implementation-plan.md`, in the same folder.
