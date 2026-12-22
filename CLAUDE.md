# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project overview

Vulkyrie is a C++26 game engine (work in progress) with its own ECS, a custom rigid-body physics engine, and a
Vulkan renderer (in progress). The engine is a set of static libraries, one per folder under `engine/`
(`docs/architecture.md`), and the repo builds several targets on top of them: `editor` (ImGui-based),
`examples/sandbox`, `vulky-cli`, `tests` (Catch2), and `benchmarks` (Catch2 microbenchmarks).

## Build commands

This repo ships slash-command skills that wrap the workflows below — prefer them: `/build [preset]` (configure +
build, default `clang-all-debug`), `/test [preset] [name-or-tag]` (build + run the Catch2 suite), and
`/format-check [base-ref]` (clang-format + clang-tidy on files changed from `main`, read-only). The details below
apply when running the underlying commands directly.

Building requires **CMake 4.5** (the first release with non-experimental `import std;` support), a C++26 compiler (GCC/Clang/MSVC), **Ninja**, and **vcpkg** with `VCPKG_ROOT` set
(presets reference `$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake`). Dependencies (glfw3, glad, glm, imgui,
assimp, openal-soft, stb, catch2) are resolved via `vcpkg.json`/`cmake/Dependencies.cmake`. The code is C++20 modules
(see Architecture); it is verified with Clang 23 and GCC 16, and the MSVC/MinGW presets are unbuilt.

Every target globs its sources and module files (`CONFIGURE_DEPENDS`), so a new `.cpp` or `.cppm` needs no CMake
edit. In each engine library (`engine/<lib>/`, built by `vulkyrie_add_library` in `cmake/VulkyrieLibrary.cmake`), the
`.cppm` files under `internal/` are private modules and every other `.cppm` is public.

clangd needs `--experimental-modules-support` (VS Code: `clangd.arguments`; Neovim: add it to clangd's `cmd`), and a
clangd from the same LLVM build as the compiler: a mismatched one (e.g. Mason's against Fedora's Clang) refuses the
build's compiled modules.

### Presets (recommended)

```bash
cmake --preset <preset-name>
cmake --build --preset <preset-name>
```

Preset names follow `[<compiler>-]<target-set>-<config>[-win]`:
- Compiler prefix: none (system default), `gcc-`, `clang-`, `msvc-` (MSVC presets must be run from an x64 Developer
  shell; `-win` variants are GCC/MinGW on Windows).
- Target set: `all` (engine + editor + examples + CLI + tests + benchmarks), `examples`, `cli`, `tests`,
  `benchmarks`.
- Config: `debug`, `release`.

Day-to-day local development normally uses **`clang-all-debug`** (this is the default VS Code build task).

### Without presets

```bash
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
      -DVCPKG_MANIFEST_FEATURES=tests
cmake --build build
```

Catch2 sits behind the `tests` vcpkg manifest feature, so `VCPKG_MANIFEST_FEATURES=tests` is required for any
configuration that builds `tests` or `benchmarks` (every preset that does already sets it).

### Build options (`cmake -D<OPTION>=OFF/ON`)

`VULKYRIE_BUILD_EXAMPLES`, `VULKYRIE_BUILD_EDITOR`, `VULKYRIE_BUILD_CLI`, `VULKYRIE_BUILD_TESTS` (all default ON),
`VULKYRIE_BUILD_BENCHMARKS` (default OFF; enabled by the `benchmarks-*` and `all-*` presets),
`VULKYRIE_EXPORT_COMPILE_COMMANDS` (default ON; copies `compile_commands.json` to the repo root for clangd/clang-tidy).

### Running built binaries

Executables land under `build/<preset-name>/...` (add `.exe` on Windows):
- `build/<preset>/editor/editor`
- `build/<preset>/examples/sandbox/sandbox`
- `build/<preset>/tests/tests`

### Tests

Tests use Catch2 and are integrated with CTest (`catch_discover_tests`).

```bash
ctest --test-dir build/<preset>/tests             # run all tests via CTest
build/<preset>/tests/tests                        # run the Catch2 binary directly
build/<preset>/tests/tests "Test case name"        # run a single test case by name
build/<preset>/tests/tests "[tag]"                 # run tests by tag
build/<preset>/tests/tests --list-tests            # list all available test cases
```

Test sources live under `tests/src/`, mirroring the engine's library folders (`core/`, `jobs/`, `physics/`, `renderer/`,
...).

### Benchmarks

Catch2 microbenchmarks in a separate `benchmarks` target, deliberately **not** registered with CTest (they are a
measuring tool, not a pass/fail gate). Sources live under `benchmarks/src/`, mirroring the same module layout, with
shared scaffolding in `benchmarks/src/support/` (`BusyWork`, `JobSystemScope`, `ScalingWorkerCounts`).

```bash
cmake --preset clang-benchmarks-release && cmake --build --preset clang-benchmarks-release
build/clang-benchmarks-release/benchmarks/benchmarks            # all benchmarks
build/clang-benchmarks-release/benchmarks/benchmarks "[jobs]"   # one subsystem
```

Always measure a Release build; `all-debug` builds the target only so it cannot rot. See `benchmarks/README.md`
for the conventions when adding benchmarks for another subsystem.

### Formatting and static analysis

- `.clang-format` (Google-based, 4-space indent, 160-column limit, `BinPackArguments/Parameters: false`), applied to
  `.cppm` files too.
- `.clang-tidy` is heavily configured (bugprone, cert, clang-analyzer, concurrency, cppcoreguidelines, hicpp, misc,
  modernize, performance) with specific checks disabled — consult it before assuming a check applies. It relies on
  `compile_commands.json` at the repo root (kept up to date automatically when `VULKYRIE_EXPORT_COMPILE_COMMANDS=ON`).
- Clang/GCC builds compile with `-Wall -Wextra -Wconversion -Wsign-conversion -Wpedantic -Werror`; MSVC uses `/W4 /WX`.
  Warnings are build failures, not suggestions.

## Plan mode files

Plan Mode assigns each new plan file under `.claude/plans/` an auto-generated, content-blind slug at the moment
planning starts (before the plan has any content) — this cannot be configured via CLAUDE.md or `settings.json`
(tracked upstream as [anthropics/claude-code#32118](https://github.com/anthropics/claude-code/issues/32118)).
**As the last step before calling `ExitPlanMode`, rename the plan file** (it's just a normal tracked file by then)
to a descriptive kebab-case name reflecting its actual content, e.g. `memory-subsystem-phase-0-implementation-plan.md`,
keeping it in `.claude/plans/`.

## Architecture

### Modules

`docs/architecture.md` is the reference for the engine's structure: its libraries and their dependency graph,
module naming, third-party code, and checklists for adding a module, a library or a dependency.

Engine code is C++20 named modules, one per `.cppm`, named `vulkyrie.` plus its path under `engine/`:
`engine/physics/body/rigid_body.cppm` is `vulkyrie.physics.body.rigid_body`. Modules under a library's `internal/`
folder are private to that library. Files that forward-declare each other's classes share one module as partitions
(`export module X:part;`, imported as `import :part;`), and the module's main file re-exports every partition:
`vulkyrie.physics.world` (`physics/world.cppm`: the world, bodies, colliders and joints),
`vulkyrie.application.application`, `vulkyrie.renderer.frame_graph.frame_graph`,
`vulkyrie.renderer.frame_graph.frame_graph_core` and `vulkyrie.vulkan.internal.vulkan_context`. App and test modules
are named `<target>.<path under the target's src/>` (e.g. `tests.renderer.support.mock_backend`).

- **A library imports only the engine libraries it lists** in its `engine/<lib>/CMakeLists.txt`; any other import
  fails to build. Add a dependency only where the graph in `docs/architecture.md` allows it.
- **Engine code imports the specific module.** The umbrellas, `vulkyrie` (`engine/vulkyrie.cppm`) and
  `vulkyrie.<lib>` (`engine/<lib>.cppm`), belong to `Vulkyrie::Engine`, which no engine library links, so engine
  code can't import them. They list every public module by hand: add a new public module to its umbrella.
- **A module file includes everything it uses.** Its global module fragment (`module;` … before `export module`)
  includes `vulkyrie_macros.h` if it uses a macro and every third-party header (volk, VMA, GLFW, glad):
  neither macros nor included headers come through an import. glm comes from `import glm;` (glm's own module,
  built by `cmake/Dependencies.cmake`); never include a glm header, as a module that includes glm while importing one
  that does merges the two copies, which costs 15–30 s per file. The standard library comes from `import std;`,
  which exports no macros and no unqualified C names, so a file using `SIZE_MAX`, `stdout` or a bare `size_t`
  still includes `<cstdint>`, `<cstdio>` or `<cstddef>`. Imports aren't transitive either: import each module
  whose names the file uses.
- **Plain files** (apps, tests, `main.cpp`) include third-party headers before any `import`, `import std;` too: Clang
  re-enters a `#pragma once` header that an imported module already included and fails with redefinitions.
- **A member function defined in its class isn't implicitly `inline` in a module**, and Clang won't inline it
  into another file. Mark hot ones `VE_INLINE`; the Release benchmarks decide which.
- `inline`/`VE_INLINE` on a declaration with no body is an error. Namespace-scope constants are `inline
  constexpr`, not `static`. `std::` specializations sit outside the `export` block.
- A function declared in a module but defined outside it is `extern "C++"`: `CreateApplication`, which each app
  defines, and `detail::ForceLinkGlobalNewDelete`. `global_new_delete.cpp`, `stb_image.cpp` and
  `vulkan_memory_allocator_impl.cpp` stay plain files.
- GCC 16 module bugs and their workarounds are listed under Open risks in
  `.claude/plans/cpp-modules-migration-plan.md`.

### Core engine conventions

- `vulkyrie.core.types` (`engine/core/types.cppm`) holds the vocabulary used throughout the codebase: sized aliases
  `u8/u16/u32/u64`, `i8/i16/i32/i64`, `f32/f64`, used everywhere instead of the built-in types, and
  `Scope<T>` / `CreateScope<T>()` and `Ref<T>` / `CreateRef<T>()` as the `unique_ptr`/`shared_ptr` aliases.
- The engine's macros live in `engine/core/vulkyrie_macros.h`, since modules can't export macros: `VE_INLINE`
  (force-inline), `VE_API` (DLL import/export), the `VE_DELETE_COPY`/`VE_DELETE_MOVE`/
  `VE_DELETE_MOVE_AND_COPY(Type)` macros used on nearly every non-value class, and the logging, assertion,
  profiling and memory-scope macros below. The Vulkan `VE_VK_*` macros are in
  `engine/vulkan/internal/vulkan_macros.h`, on the Vulkan library's private include path.
- All engine code lives in namespace `Vulkyrie`.

Logging (`vulkyrie.core.logger`) uses `VFATAL/VERROR/VWARN/VINFO/VDEBUG/VTRACE(fmt, ...)` macros (std::format-style),
compiled out below the `VE_LOG_LEVEL` definition. Assertions use `VASSERT`/`VASSERT_EXPR`, which log via `VERROR`
and trap (`VDEBUGBREAK`); both are no-ops unless `VE_DEBUG` is defined (Debug builds only).

### Custom ECS

`ecs/entity.cppm` / `ecs/entity_manager.cppm` implement a minimal entity system rather than a full registry: an `Entity`
packs a 48-bit index and 16-bit generation into a single `u64` (generation guards against stale handles after an
index is recycled). `EntityManager` only creates/destroys/recycles entity IDs — there is no generic component
registry. Instead, each component type has its own `*ComponentStore` (e.g. `RigidBodyComponentStore`,
`TransformComponentStore`, `ColliderComponentStore`, `JointComponentStore`, `FixedJointComponentStore`, ...) that
stores its data densely (SoA-style) and maps `Entity -> index` internally. Systems hold references to the stores
they need and iterate "active" components by index rather than querying by entity. The physics stores hold data only:
`PhysicsWorld::GetRigidBody/GetCollider/GetJoint(Entity)` find the object, and collision callbacks report entities.

### Physics engine (`engine/physics/`)

`PhysicsWorld` owns every component store and system and drives the simulation from `Update(Timestep)`. The pipeline
per step is: collision detection (`CollisionSystem`, using a dynamic AABB tree broadphase in
`collision/broadphase/dynamic_aabb_tree.cpp` and narrowphase pair algorithms — GJK/SAT and dedicated
sphere/capsule/convex-polyhedron routines under `collision/narrowphase/`) → island creation (`Islands`) → constraint
solving → integration → sleeping-body updates.

Constraint solving follows a sequential-impulse pattern shared by contacts (`ContactSolverSystem`) and every joint
type (`constraint/` has `BallAndSocketJoint`, `FixedJoint`, `HingeJoint`, `SliderJoint`, each with a matching
`*SolverSystem` under `systems/`): `InitializeBeforeSolving()` precomputes per-step data (lever arms, mass matrices,
bias terms) once, `WarmStart()` re-applies the previous step's accumulated impulses, `SolveVelocityConstraint()` is
iterated (Gauss-Seidel) to drive relative velocities to zero, and `SolvePositionConstraint()` performs Non-Linear
Gauss-Seidel position correction for residual drift. Position correction can be configured per-world as Baumgarte
stabilization vs. split-impulse (contacts) or Baumgarte vs. NLGS (joints) — see `ContactsPositionCorrectionTechnique`
and `JointsPositionCorrectionTechnique`.

### Renderer (`engine/{rhi,renderer,vulkan,open_gl}/`)

**The renderer draws one triangle, on Vulkan.** `VulkanContext::test()` runs that whole frame: `RendererImpl<B>::Render()`
compiles and executes a frame graph with no passes in it, then calls `test()`. Many of the classes meant to do the work are
stubs. A green build proves the templates instantiate, not that anything renders. `renderer/backup/` holds the old
OpenGL renderer as `.hbak`/`.cppbak` files, out of the build. The editor draws ImGui through OpenGL.

The RHI is **compile-time polymorphic**. `Renderer` (`renderer/renderer.cppm`) is the only virtual
dispatch boundary, chosen once at startup from `GraphicsAPI` by `CreateRenderer` in `application/application.cpp`,
which calls the backend library's factory (`CreateVulkanRenderer`, `CreateOpenGLRenderer`). Below it,
`RendererImpl<B>` (`renderer/renderer_impl.cppm`) and `Device<B>` (`renderer/common/device.cppm`) are
templates over a backend trait struct, constrained by the `RendererBackend` concept
(`rhi/backend_concepts.cppm`). The two trait structs — `VulkanBackend` and `OpenGLBackend`,
under `{vulkan,open_gl}/internal/` — are each `static_assert`ed against the concept next to the
explicit `template class RendererImpl<…>;` instantiation in their `*_renderer.cpp`. Vulkan is the target
backend; OpenGL is a conformance stub that phase 1 of the renderer plan deletes. `vcpkg.json` pulls in `volk`,
`vulkan-memory-allocator`, `vulkan-validationlayers` and `spirv-reflect`. Shaders are written in Slang.

Two mature, independent subsystems the renderer reuses rather than rebuilds, each with its own document that is
the source of truth for its area (`docs/renderer/frame_graph/frame_graph.md`, `docs/jobs/job_system.md`): the **frame graph** (`renderer/frame_graph/`, resource types under
`frame_graph/resources/`) and the **job system** (`jobs/`). The frame graph is templated on the
backend trait struct (`FrameGraph<B>`); its backend-agnostic half — culling, ordering, lifetimes, the aliasing
plan, barriers — lives in a non-template `detail::FrameGraphCore` compiled once, in
`renderer/frame_graph/frame_graph_core.cpp`. Graph-owned resources are **acquired and released** against
`TransientPool<B>`, never created and destroyed, and pass execute functions **must not capture** (they have to
convert to a plain function pointer).

**The renderer's plan is `.claude/plans/renderer-engine-integration/`; start with its `README.md`.** It has the phase order and
status, the target architecture and public API, and `known-bugs.md`, which lists bugs in the current code. Read the phase
document before working on that phase.

### Code style

Public API surfaces use Doxygen-style `/** @brief ... */` comments (including `@param`/`@returns`), even when the
behavior seems self-explanatory from the name — match this when adding or changing public methods. Methods and
types are `PascalCase`; private/protected members use the standard naming convention i.e. `mMemberName`. Trivial
accessors are typically `[[nodiscard]] VE_INLINE`. Classes that hold references or are otherwise non-copyable use
`VE_DELETE_MOVE_AND_COPY(TypeName);` rather than manually deleting each special member.
