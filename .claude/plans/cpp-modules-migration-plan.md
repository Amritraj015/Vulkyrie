# C++ Modules Migration

## Context

Move the whole project from `#include` headers to C++20 named modules, one module per header, with the
standard library brought in by `import std;`. Each step leaves the build green and tests passing.

The toolchain is ready: Clang 23.1.8, GCC 16.2, CMake 4.3, Ninja 1.13. CMake 4.3 ships module and
`import std` support for Clang with libstdc++ (`/usr/share/cmake/Modules/Compiler/Clang-CXX-CXXImportStd.cmake`).
`import std` is still behind CMake's `CMAKE_EXPERIMENTAL_CXX_IMPORT_STD` flag
(`/usr/share/cmake/Help/prop_tgt/CXX_MODULE_STD.rst`). glm 1.0.3 ships its own module, `glm/glm.cppm`. It
exports the `gtc` and `gtx` extensions (`length2`, `to_string`) as `glm::` when `GLM_GTC_INLINE_NAMESPACE`
and `GLM_GTX_INLINE_NAMESPACE` are defined, and as `glm::gtc::`/`glm::gtx::` otherwise. Step 11 moves the
project to it.

Scale: about 390 files and 74k lines. Out of scope: `renderer/backup/` (outside the build) and Windows
verification (MSVC/MinGW presets stay, but nobody builds them here).

---

## Locked decisions

1. **One module per header, named after its path.**
   `engine/include/physics/body/rigid_body.h` → `vulkyrie.physics.body.rigid_body`. Today's include
   graph has no cycles, so every `#include "x/y.h"` becomes `import vulkyrie.x.y;`, one for one.
   Imports don't pass on what they import, so a file also imports each module whose names it reached
   through another header's includes (step 4: `parallel_for` names `JobHandle`, which it reached through
   `job_system.h`). Those modules were already in the file's include tree, so no new dependency appears.

2. **Five clusters must each be one module.** A forward declaration (`class PhysicsWorld;`) of a class
   that lives in another module is illegal, and 26 of today's 31 are in headers that the defining header
   itself includes. Those headers can't import each other either: that would be a cycle. Each cluster
   becomes one module named after its central header, with the other headers as partitions (forward
   declarations are legal between partitions of one module). Physics is the exception: `body.h`
   includes `physics_world.h`, and a module's main file must re-export every partition, so
   `physics_world` can't be the main file. Its main file is a new `engine/include/physics/world.cppm`
   that only re-exports, and all 51 headers are partitions, `physics_world.h` included
   (`vulkyrie.physics.world:physics_world`):

   | Cluster module | Headers |
   |---|---|
   | `vulkyrie.physics.world` | **51 of 76** physics headers: body, rigid_body, collider, shapes, components, constraints, systems, `types/` |
   | `vulkyrie.renderer.frame_graph.frame_graph` | frame_graph, _concepts, _context, _resources, resource_entry |
   | `vulkyrie.renderer.frame_graph.frame_graph_core` | frame_graph_core, pass_node, resource_node |
   | `vulkyrie.renderer.vulkan.vulkan_context` | vulkan_context, _command_list, _pipeline_builder, _queue, _swapchain |
   | `vulkyrie.core.application` | application, layer, layer_stack |

   For Debug builds: editing any of the 51 physics headers recompiles everything that imports the
   physics cluster. Everywhere else, recompiles stay as narrow as today.

3. **Umbrella modules for consumers only.** `vulkyrie.physics`, `vulkyrie.renderer` and so on re-export
   their subsystem, and `vulkyrie` re-exports everything (it replaces `vulkyrie.h`). Engine code always
   imports the specific module, never an umbrella, or recompiles widen to the whole subsystem.

4. **Macros live in one header, `engine/include/vulkyrie_macros.h`**, because modules can't export
   macros. It holds the macro parts of `vlkypch.h`, `logger.h`, `asserts.h`, `status_codes.h`,
   `profiler.h`, `memory_scope.h`, plus the `VE_MEMORY_TAGS`/`VE_RENDERER_QUEUE_TYPES` X-macros. The
   `VE_VK_*` macros move to a private `src/renderer/vulkan/vulkan_macros.h`. Every module file includes
   the macro header in its preamble (the global module fragment, the part before `export module`), and
   so does any consumer that uses the macros. The aliases in `vlkypch.h` (`u8`…`f64`, `usize`,
   `Scope`/`Ref`) become the module `vulkyrie.types`.

5. **Two functions must be marked `extern "C++"` or the link breaks.** A module-owned declaration gets
   a different symbol name, so a declaration that code outside the module defines must opt out of the
   module:
   - `CreateApplication`, defined by each app (`vulkyrie.h:91`).
   - `detail::ForceLinkGlobalNewDelete` (`memory_scope.h`), defined in `global_new_delete.cpp`.

   `global_new_delete.cpp`, `vendor/stb_image.cpp` and `vulkan_memory_allocator_impl.cpp` stay plain
   `.cpp` files, not module files.

   From step 5 to step 8, the three functions in `vulkyrie.input.inputs` are `extern "C++"` too.
   `renderer/camera.h` (step 7) calls `IsKeyPressed`, so `input/` must be a module first. But
   `inputs.cpp` calls `Application::GetSingleton()`, and `Application` is a module only from step 8. So
   `inputs.cpp` stays a plain file until then.

6. **`import std;` arrives in the last step, not the first.** While shims (decision 9) exist,
   not-yet-converted headers would `#include <vector>` after a shim's import has already brought in
   `std`. Clang's docs flag that order: "Clang has some optimizations for the case of
   import-before-include but also the pattern import-before-include may trigger compiler internal
   issues" ([StandardCPlusPlusModules](https://clang.llvm.org/docs/StandardCPlusPlusModules.html),
   "Preload the std module"). So module files list their `#include <…>` std headers in the preamble
   during the migration, and step 11 replaces them all with `import std;`. Step 1 proves `import std`
   works before any repo change.

7. **Third-party headers (volk, VMA, GLFW, glad, ImGui, Catch2, assimp, OpenAL) stay `#include`s**,
   in each module's preamble and, in consumers, before any `import`. glm does too until step 11, which
   imports glm's own module instead. In a plain file this order is
   required, not style: after an import, Clang treats a `#pragma once` header that the imported
   module's preamble included as not yet included, so a later `#include` re-enters it and fails with
   redefinitions. glm guards itself with `#pragma once` (step 3 hit this in `collision_system.cpp`).
   Before any import, the same `#include` is skipped, because the precompiled prelude already holds it.

8. **Private `src/` headers become modules in a `PRIVATE` file set**, so other targets can't import them.
   The two that tests read directly go in the `PUBLIC` set:
   - `core/jobs/job_queue.h`
   - `core/log_formatting.h`

9. **Files keep their place, and steps stay small through shims.** `git mv x.h x.cppm`, then the old
   `x.h` becomes a shim, so files not yet converted keep compiling. Step 10 deletes every shim. A shim
   is `#pragma once`, `#include "vulkyrie_macros.h"`, the original header's engine `#include`s
   (themselves shims or plain headers), then `import <its module>;`. The engine includes stay because a
   module's `import` doesn't pass its own imports on, while unconverted files rely on everything a
   header pulled in. Git records `x.h` as modified and `x.cppm` as added (the shim keeps the path);
   `git blame -C x.cppm` follows the lines back into the header.

10. **Every plain file starts with a prelude header** (`engine/include/vulkyrie_prelude.h`): every
    standard header the project uses, glm, and the third-party headers that engine headers include (volk,
    VMA, glad, GLFW). Nothing from the engine. ImGui stays out (the engine doesn't link it), as do OpenAL
    and the platform headers (only `.cpp` files include them). A shim's `import` followed by a real `#include <vector>` fails on
    GCC 16 with redefinition errors (step 1). Behind the prelude, any later `#include` of those headers
    is skipped by its include guard, and both compilers pass. The existing precompiled header becomes
    that prelude, applied to **every** target (`tests`, `benchmarks`, `editor`, `sandbox`, `vulky-cli`,
    `runtime` too). Module files skip it (`SKIP_PRECOMPILE_HEADERS`). A header missing from the prelude
    shows up as a GCC error in the file that includes it: add it to the prelude.
    `vulkan_memory_allocator_impl.cpp` skips the prelude: its `#define VMA_IMPLEMENTATION` has to reach
    the VMA header before anything else includes it.

---

## Conversion recipe (applied to every header and source file)

Header → module interface:

```cpp
module;
#include "vulkyrie_macros.h"
#include <glm/glm.hpp>                       // third-party + std headers the file used
#include <vector>
export module vulkyrie.physics.broadphase.dynamic_aabb_tree;
import vulkyrie.types;
import vulkyrie.core.logger;                 // was #include "core/logger.h"
export namespace Vulkyrie { … }              // drop #pragma once
```

- **Cluster member:**
  - `export module vulkyrie.physics.world:body.rigid_body;` (partition named after the path below the
    cluster's directory)
  - other cluster members are imported as `import :body.body;`
  - the main file adds `export import :<each partition>;`
  - a cluster member's source file becomes `module vulkyrie.physics.world;`. It sees the whole cluster
    through the main file, and imports only modules from outside the cluster.
  - a cluster member's shim imports the whole cluster module: partitions can't be imported from outside.
- **Export everything a header declared, `detail` included.** Other modules name those helpers today.
- **Source file → implementation file:** same preamble, then
  `module vulkyrie.physics.broadphase.dynamic_aabb_tree;`. A source file with no matching header stays
  a plain `.cpp` that imports what it uses.
- **Source files lose the hidden precompiled header,** so they need explicit imports for whatever
  `vlkypch.h` handed them: logger, profiler, memory scope, glm. The compile errors list them.
- **A member function defined inside a class body is not implicitly `inline` in a module.** Keep
  `VE_INLINE` where it is today, and don't add `inline` everywhere. The Release benchmark check
  (Verification) decides whether any hot function needs it. Clang emits such a function once, in its
  module's object file, and never inlines it into another module unit, including that module's own
  implementation files (step 7: the `PassNode` and `ResourceNode` constructors, now `inline`).
- **Third-party API headers are included by every module file that uses them.** `volk.h`,
  `vk_mem_alloc.h`, `glad/glad.h`, `GLFW/glfw3.h`: their macros (`VK_SUCCESS`, `GL_*`) never come through
  an import, and plain files got them from the prelude.
- **A template's std operators need their header in the template's own preamble.** `nullptr == mContext`
  on a `Scope` in `Device<B>` needs `<memory>` in `device.cppm`, even though `vulkyrie.types` includes it:
  a module's includes don't carry through an import.
- **Logger macros call `Logger::Log` unqualified,** so they still have to expand inside `namespace Vulkyrie`.
- **Namespace-scope `static` becomes `inline`.** A module can't export a name with internal linkage
  ([module.interface]), so `static constexpr X Name` becomes `inline constexpr X Name` (step 4:
  `lighting_props`).
- **`inline` on a declaration with no body is an error.** A module must define every `inline` function
  it declares ([dcl.inline]), so `inline virtual … = 0;` loses its `inline` (step 4: `Event`).
- **Quaternion math needs `#include <glm/gtc/quaternion.hpp>`.** `glm/glm.hpp` doesn't declare
  `quat * vec3` or `glm::inverse(quat)`; plain files get them through the prelude's `gtc/type_ptr` and
  `gtx/string_cast` (step 6 added it by hand to 11 physics files).
- **`std::` specializations stay outside the exported namespace** (`std::hash<Entity>`,
  `std::formatter<StaticString>`), with their std header in the preamble.

---

## CMake changes

- `engine/CMakeLists.txt`:
  - `target_sources(engine PUBLIC FILE_SET CXX_MODULES BASE_DIRS include src FILES <glob include/*.cppm + the two test-visible ones>)`;
  - a `PRIVATE FILE_SET CXX_MODULES` for the other `src/*.cppm`;
  - keep the `.cpp` glob.
- The prelude (decision 10) is the precompiled header of every target, through
  `vulkyrie_use_prelude(<target>)` in the root `Prelude.cmake`, called after the target's last
  `target_sources()`. It sets `SKIP_PRECOMPILE_HEADERS` on every file in the target's module file sets
  and on every `.cpp` holding a module declaration. That `.cpp` scan runs at configure time: after
  converting a `.cpp`, run `cmake --preset <preset>` before building, or it compiles with the prelude. CMake does not skip module files on its
  own: it force-includes the precompiled header into them too. Step 10 deletes `Prelude.cmake`.
- **The engine adds each module file set only when it has files.** A library with any module set,
  even an empty private one, gets a copy built per importing target, and CMake fails generation when
  that copy has no sources ("No SOURCES given to target: engine@synth_…"). Executables don't get
  copies, so their empty sets are fine.
- Add `-Wno-unused-command-line-argument` to the engine's Clang flags. CMake compiles each module
  interface a second time for every consuming target with different flags (a "synthetic target",
  cmake-cxxmodules manual). That compile passes Clang an unused `-c`, which the engine's `-Werror` turns
  into an error (step 1).
- `tests`, `benchmarks`, `editor`, `examples/sandbox`, `vulky-cli`: their own `CXX_MODULES` file sets.
  `tests/src/renderer/support/mock_backend` goes into both the tests and benchmarks sets, as it's shared
  today.
- Step 11:
  - set `CMAKE_EXPERIMENTAL_CXX_IMPORT_STD` to `451f2fe2-a8a2-47c3-bc32-94786d8fc91b` (CMake 4.3's ID,
    found in step 1) before `project()` in the root `CMakeLists.txt`;
  - set `CMAKE_CXX_MODULE_STD ON`;
  - build `glm/glm.cppm` as a `glm_module` library in `Dependencies.cmake` (public definitions
    `GLM_ENABLE_EXPERIMENTAL`, `GLM_GTC_INLINE_NAMESPACE`, `GLM_GTX_INLINE_NAMESPACE`), linked by the
    engine in place of `glm::glm`.

  The ID changes with each CMake release, so a CMake upgrade breaks configure until it's updated.

---

## Steps

Each step ends with `clang-all-debug` and `gcc-all-debug` building and their tests passing. Then Raj
reviews the change, and it is committed only once he approves it: one commit per step.

0. **Baseline.** Record:
   - clean and incremental `clang-all-debug` build times (incremental = touch `physics/body/rigid_body.h`,
     then separately `core/logger.h`);
   - test results;
   - `clang-benchmarks-release` numbers;
   - whether `nm -C build/clang-all-debug/tests/tests` shows the engine's `operator new` as defined.

   Write them in the Results table below.

   **Done (2026-12-21).** The benchmarks covered only the job system and the frame graph, so physics
   benchmarks were added first:
   - `benchmarks/src/physics/collision/broadphase/dynamic_aabb_tree_benchmarks.cpp`: build, pair
     query, forced reinsert;
   - `benchmarks/src/physics/collision/narrowphase/narrow_phase_benchmarks.cpp`: sphere-sphere,
     sphere-box, capsule-capsule.

   They cover parts the tests already exercise. A whole-`PhysicsWorld` step can't be benchmarked yet
   (see Open risks).
1. **Toolchain smoke test** in the scratchpad, outside the repo. A small CMake project that reproduces
   this plan's risky patterns:
   - glm in the preamble;
   - a shim header with an `import` followed by `#include <vector>`;
   - a two-partition module with a forward declaration between partitions;
   - an `extern "C++"` function defined outside the module;
   - a Catch2 test that includes, then imports;
   - a variant using `import std;` through the experimental flag.

   Build it with Clang 23 and GCC 16, then check clangd go-to-definition across an `import` with
   `--experimental-modules-support`. **Stop and rethink if shims, `import std` or clangd fail.**

   **Done (2026-12-21).** Every pattern builds and its test passes on Clang 23 and GCC 16, with and
   without `import std;`, and the engine's `operator new` stays linked. The smoke test forced
   decision 10 and the `-Wno-unused-command-line-argument` flag. clangd: 0 errors on module files and
   on plain files that import directly. It fails on a plain file that imports through a shim:
   Mason's clangd (23.1.0) refuses module files built by Fedora's compiler (23.1.8, a different branch).
   Fedora's `clang-tools-extra` 23.1.8 matches the compiler and also brings `clang-tidy`.
2. **Plumbing.**
   - Add `vulkyrie_macros.h` (the old headers include it, so nothing changes yet).
   - Turn the precompiled header into the prelude (decision 10) for every target; engine headers leave
     it.
   - Add the empty file sets, the precompiled-header skip and the Clang flag.

   **Done (2026-12-21).**
   - `vulkyrie_macros.h` holds every engine macro; the headers they came from include it. The `VE_VK_*`
     macros are in `src/renderer/vulkan/vulkan_macros.h`.
   - `vulkyrie_prelude.h` is the precompiled header of all six targets (engine, tests, benchmarks,
     editor, sandbox, vulky). `vlkypch.h` is an ordinary header on top of it, which engine source files
     reach through their own headers. Only `physics/types/contact_point_data.h` lacked it and gained an
     `#include "vlkypch.h"`.
   - `clang-all-debug`: builds, 965 tests pass, `operator new` still `T` in `tests`. Clean build 24.2 s
     (338 steps), against 28.1 s: the tests now get a precompiled header too.
   - `clang-benchmarks-release` builds and runs.
   - `gcc-all-debug` failed, as it had since before step 0, on GCC-only diagnostics. Fixed in its own
     commit after step 2:
     - members named after their own type (`Version Version;`, GCC's `-Wchanges-meaning`) name the type
       with its namespace: `Vulkyrie::Version Version;`, also in constructor parameters before the member;
     - four conversion warnings get casts; a `std::ranges::find` of a string literal compares against a
       `std::string_view`; the device-name `snprintf` in `vulkan_context.cpp` truncates explicitly
       (`"%.*s"`);
     - a `VASSERT` in `collision_system.cpp` compared an unsigned index `>= 0`, which can't fail; it now
       checks the index isn't the not-found value.

     Both compilers now build and pass all 965 tests, and `operator new` is `T` in both test binaries.
3. **Foundation.** `vulkyrie.types`, then `core/` leaf headers (`status_codes`, `logger`, `asserts`
   support, `constants`, `time_step`, `utilities`, `types/`, `utilities/`), `debug/profiler`,
   `memory/memory_tag` + `memory_scope`. `vlkypch.h` becomes a shim. The highest-risk step: almost
   every file depends on these.

   **Done (2026-12-21).**
   - 21 modules. Public: `vulkyrie.types` (`engine/include/types.cppm`, the aliases from `vlkypch.h`),
     `core.{status_codes, logger, constants, graphics_api, time_step, noise_generator, utilities}`,
     `core.types.{application_types, handle, message, pair, static_string}`,
     `core.utilities.{hash_builder, uuid}`, `debug.profiler`, `memory.{memory_tag, memory_scope}`, and
     the test-visible `core.log_formatting`. Private: `core.{console_log_sink, file_log_sink}`, which
     `logger.cpp` needs, so they came with it.
   - Six implementation files: `logger.cpp`, `console_log_sink.cpp`, `file_log_sink.cpp`,
     `noise_generator.cpp`, `utilities.cpp`, `core/types/uuid.cpp` (the `uuid` module's source).
   - `asserts.h` stays a header: it holds only macros, and it already includes the logger shim.
   - `vlkypch.h` is a shim: the prelude, the macro header, the logger, profiler and memory-scope shims,
     then `import vulkyrie.types;`.
   - The `operator new` anchor in `memory_scope` is `extern "C++"` (decision 5); `operator new` stays
     `T` in both test binaries.
   - `static_assert`s and `std::formatter`/`std::hash` specializations stayed where they were, inside
     or next to the exported namespace; both compilers accept them.
   - `collision_system.cpp` moved its `#include <glm/matrix.hpp>` above its engine includes (decision 7).
   - `clang-all-debug` and `gcc-all-debug` build, 965 tests pass on both; `clang-benchmarks-release`
     builds and runs.
   - Clang Debug times: clean 33.7 s (419 steps), touch `logger.cppm` 28.1 s (175 steps), touch
     `rigid_body.h` 17.6 s (86 steps). See Open risks for the clean-build cost.
4. **Leaf directories**, one commit each: `memory/`, `core/jobs/`, `core/ecs/`, `events/`, `audio/`,
   `materials/`, `networking/`.

   **Done (2026-12-21).**
   - 43 modules: `memory/` 12 (the allocators, `callstack`, `memory_record`, `memory_system`,
     `memory_tracker`, and the private `allocation_block`), `core/jobs/` 4 (`job_queue` in the public
     set, decision 8), `core/ecs/` 2, `events/` 19, `audio/` 3, `materials/` 1, `networking/` 2.
   - 14 sources became implementation files. `global_new_delete.cpp` stays plain (decision 5).
   - Source changes beyond the recipe:
     - `lighting_props`: the 25 materials are `inline constexpr`, not `static constexpr`;
     - `Event::GetEventType` and `GetCategoryFlags` lose a meaningless `inline`.
   - `clang-all-debug` and `gcc-all-debug` build, 965 tests pass on both, `operator new` is `T` in both.
   - `[jobs]` benchmarks in `clang-benchmarks-release`: queue operations match the baseline (push + pop
     12.5 ns vs 11.9 ns). A first run had some multi-threaded rows 12–29% slower. A rerun had them all
     at or under baseline (fan-out 256 + join 70 µs vs 80 µs), so it was noise.
5. **`input/`.**

   **Done (2026-12-21).** `inputs.h` is `vulkyrie.input.inputs`. Its functions are
   `extern "C++"`, and `inputs.cpp` stays a plain file (decision 5). Nothing in the repo calls them
   yet, so a probe in the scratchpad confirmed it: a caller's undefined symbols match the ones
   `inputs.cpp` defines in `libengine.a`. Both compilers build, and 965 tests pass on each.
6. **`physics/`.** The 25 standalone headers, then the 51-header cluster. Then **run the Release
   benchmarks against the baseline**: the physics loops are where lost cross-module inlining would show.

   **Done (2026-12-21).**
   - 25 standalone modules, plus `vulkyrie.physics.world`: `world.cppm` re-exporting 51 partitions
     (decision 2). `gjk_algorithm` and `sat_algorithm` stay standalone: they import `vulkyrie.physics.world`,
     and only cluster source files import them, so there's no cycle.
   - All 62 sources became implementation files; the 48 of cluster headers are `module vulkyrie.physics.world;`.
   - `vulkyrie.h` lists the physics headers above the frame graph's, for a GCC bug (Open risks).
   - `clang-all-debug` and `gcc-all-debug` build, 965 tests pass on both, `operator new` is `T` in both.
   - `[physics]` benchmarks, step 5 and step 6 built side by side and run alternately (means of 3 runs):
     sphere vs sphere 5.01 µs vs 4.99 µs, sphere vs box 136 µs vs 139 µs (one 149 µs outlier), the other
     four rows within 3%. The sphere-vs-sphere loop has no calls left in it, so nothing lost inlining.
     Both builds ran about 13% above the morning baseline's sphere vs sphere (4.43 µs): drift in the
     machine, not the change. Compare later steps against a side-by-side build, not the baseline table.
7. **`renderer/`**, including the frame-graph and Vulkan clusters, the private backend modules and the
   explicit `template class RendererImpl<…>;` instantiations.

   **Done (2026-12-21).**
   - 55 headers: 35 public module files and 20 private, as 45 modules. The three clusters keep their
     central header as the main file (no member includes it): `frame_graph` with 4 partitions,
     `frame_graph_core` with 2, `vulkan_context` with 4.
   - 17 sources became implementation files. `vulkan_renderer.cpp` and `open_gl_renderer.cpp` have no
     header of their own; they join `vulkyrie.renderer.renderer`, because they define the
     `CreateVulkanRenderer`/`CreateOpenGLRenderer` that `renderer.cpp` declares (a plain file would need
     `extern "C++"` on both). `vulkan_memory_allocator_impl.cpp` stays plain (decision 10).
   - `vulkan_macros.h` stays a macro header; files that use `VE_VK_*` include it in their preamble.
     `vulkan_barrier.h` and `vulkan_descriptor_heap.cpp` are empty and were left alone.
   - Source changes beyond the recipe:
     - 12 bodiless declarations lose `VE_INLINE` (step 4's rule): `PipelineCache`'s `PreCompile`,
       `LoadFromDisk`, `SaveToDisk`, `Size`, and the eight `ToGL*` helpers in `open_gl_utilities`;
     - `open_gl_utilities` imports `vulkyrie.renderer.rhi.access`: the header used `ResourceState`
       without including `access.h`;
     - `PassNode` and `ResourceNode`'s constructors are `inline` (benchmarks below);
     - `resource_types.cppm` static-asserts `TextureDescriptor{} == TextureDescriptor{}` and the same for
       `BufferDescriptor`, for a GCC crash (Open risks).
   - `clang-all-debug` and `gcc-all-debug` build, 965 tests pass on both, `operator new` is `T` in both.
   - `[framegraph]` benchmarks, step 6 and step 7 side by side, 5 alternating runs each: declaring 41
     passes was 20% slower (2.41 → 2.89 µs warm, 4.00 → 4.77 µs fresh) because the two node
     constructors stopped inlining into `frame_graph_core.cpp`. With them `inline`, every row is within
     noise (warm 2.41 vs 2.42 µs, fresh 4.13 vs 3.98 µs).
8. **`core/application` cluster, `platform`, `main.cpp`, umbrella modules.** `vulkyrie.h` becomes a shim.
   `inputs.cpp` becomes `vulkyrie.input.inputs`'s implementation file, and the `extern "C++"` block
   in `inputs.cppm` goes (decision 5).

   **Done (2026-12-21).**
   - `vulkyrie.core.application`: `application.cppm` is the main file, `layer` and `layer_stack` its
     partitions. `vulkyrie.core.platform` stands alone. `application.cpp`, `platform.cpp` and
     `inputs.cpp` are implementation files. No plain engine header is left besides the macro headers
     (`vulkyrie_macros.h`, `core/asserts.h`, `vulkan_macros.h`), the prelude and the shims.
   - `CreateApplication` is declared in `application.cppm`, after the namespace, as
     `export extern "C++"` (decision 5). The editor still links its definition (`_Z17CreateApplicationv`),
     and `IsKeyPressed` now has a module-attached name in `libengine.a`.
   - `layer_stack`'s `MAX_LAYER_OPERATIONS` and `MAX_LAYERS` are `inline constexpr` (recipe: no
     namespace-scope `static` in an exported namespace).
   - Umbrellas: one per directory under `include/`, as `include/<dir>.cppm` → `vulkyrie.<dir>` (audio,
     core, debug, events, input, materials, memory, networking, physics, renderer), each re-exporting
     every public module under that directory. `include/vulkyrie.cppm` → `vulkyrie` re-exports the ten
     plus `vulkyrie.types`. The two test-visible `src/` modules (`job_queue`, `log_formatting`) are in
     no umbrella. A new public module has to be added to its umbrella by hand.
   - `vulkyrie.h` is `vulkyrie_macros.h` plus `import vulkyrie;`. The umbrella covers every module its
     old includes reached, so the shim doesn't list them, and the step 6 include order is gone with
     them (Open risks).
   - `main.cpp` stays a plain file (it defines `main`), importing the seven modules it uses.
   - `clang-all-debug` and `gcc-all-debug` build, 965 tests pass on both, `operator new` is `T` in both.
9. **Consumers.** `tests`, `benchmarks`, `editor`, `sandbox`, `vulky-cli`, `runtime`:
   - replace includes with imports;
   - convert their own headers into modules of their target.

   **Done (2026-12-21).**
   - 9 headers became modules named `<target>.<path under the target's src/>`, the target being the CMake
     target (`vulky` for `vulky-cli`): `tests.core.jobs.jobs_test_support`,
     `tests.memory.memory_test_support`, `tests.renderer.frame_graph.frame_graph_test_support`,
     `tests.renderer.support.mock_backend` (built into tests and benchmarks),
     `benchmarks.support.benchmark_support`, `editor.vulkyrie_editor`, `editor.vulkyrie_layer_ui`,
     `sandbox.sandbox_application`, `vulky.vulky_cli_arguments`. No shims: each target converted whole.
   - `vulkyrie_editor.cpp` and `vulkyrie_layer_ui.cpp` are implementation files. Every other source
     stays a plain file: `vulkyrie_macros.h` if it uses macros, then its third-party and std includes,
     then its imports (decision 7). The two files that define `CreateApplication` must stay plain
     (decision 5).
   - A file that included `vulkyrie.h` imports `vulkyrie` and no other public engine module. The rest
     import, one for one, the module of each header they included, plus each module in that header's
     include tree whose names they use.
   - Not converted: the 16 sandbox layer demos (`sandbox_layer_*.h`, `sandbox_void_layer.h`). No file
     includes them, and they use the renderer classes parked in `renderer/backup/` (`Shader`,
     `VertexArray`, …), so they don't compile today. They stay plain headers outside the build.
   - `runtime` has no engine include, so nothing changed there.
   - The two files outside the build (`frame_graph_resource_tests.cpp`,
     `pooled_transients_benchmarks.cpp`) were converted the same way, unverified.
   - `tests` and `benchmarks` drop their extra include folders (`engine/src`, `benchmarks/src`,
     `tests/src`): their files include nothing from them.
   - `MockSilentCommandList`'s `Begin`, `End` and `EmitBarriers` are `inline` (benchmarks below).
     `benchmarks/README.md` shows the module import.
   - `clang-all-debug` and `gcc-all-debug` build all six targets, 965 tests pass on both, `operator new`
     is `T` in both.
   - Release benchmarks, step 8 and step 9 side by side: `Record + Submit (serial)` was 15% slower
     (0.57 → 0.66 µs) and `Execute 41 passes (serial, fused)` 5% slower, because the mock command list's
     calls stopped inlining. With them `inline`, every `[framegraph]` row is within noise (0.567 vs
     0.554 µs, 0.544 vs 0.548 µs), as are `[physics]`, `[jobs]`, `[parallel-for]` and `[queue]`.
10. **Cleanup.**
    - Delete all shims, `vlkypch.h` and the precompiled header.
    - Update `CLAUDE.md` (conventions + build sections).
    - Add `*.cppm` to `.claude/commands/format-check.md`'s file filters.
    - Note the clangd flag for Neovim.
    - `include/version.h.in` (generated as `vulkyrie_version.h`, included by `application.cpp` and
      `vulkan_context.cpp`) includes the `static_string` shim: point it at the module before the shim
      goes.

    **Done (2026-12-21).**
    - Deleted: the 200 shims, `vlkypch.h`, `vulkyrie_prelude.h`, `core/asserts.h` (its macros are in
      `vulkyrie_macros.h`, and only shims included it) and `Prelude.cmake`, with every
      `vulkyrie_use_prelude` call and the VMA file's precompiled-header skip.
    - `global_new_delete.cpp` imports `allocation_block` and `memory_scope`. `version.h.in` imports
      `vulkyrie.core.types.static_string` and `vulkyrie.types`.
    - Without the prelude, 40 plain files (39 tests and benchmarks, and `main.cpp`) include the std and
      glm headers they use, mostly `<glm/glm.hpp>`, `<glm/gtc/quaternion.hpp>` and `<cstddef>`.
    - `vulkan_context.cpp` includes volk and VMA before GLFW: GLFW declares `glfwCreateWindowSurface` only
      after a Vulkan header. Until now volk came first by accident: `vulkyrie_version.h`'s
      `static_string` shim included `vlkypch.h`, and so the whole prelude, in that file's preamble.
    - Comments that named deleted headers now state the rule: the four memory modules' notes about
      `vlkypch.h`, the link-anchor comments in `global_new_delete.cpp`, `memory_test_support` and
      `memory_tracker_tests.cpp`, and `frame_graph_context`'s cycle note.
    - `docs/jobs/job_system.md` and `docs/renderer/frame_graph/frame_graph.md` name the `.cppm` files and
      say "modules". Their relative links still assume the documents sit in `engine/include/…`, as they
      did before this step.
    - `CLAUDE.md`: a Modules section (naming, clusters, umbrellas, what a module file includes, plain-file
      include order, the inlining rule, `extern "C++"`), the conventions and logging paragraphs, build
      notes (globbing, public/private file sets, verified compilers) and the clangd flag for VS Code and
      Neovim. It also fixes paths that were already stale (ECS, `device`, `backend_concepts`, the backend
      folders, the subsystem documents).
    - `/format-check` includes `*.cppm`.
    - `-Wno-unused-command-line-argument` stays private: made public, it removed nothing. The two
      warnings left per edited module come from the dependency scanner (`clang-scan-deps`), which
      ignores the flag.
    - The 16 sandbox layer demos still include the deleted `vulkyrie.h`; they were outside the build
      already (step 9).
    - `clang-all-debug` and `gcc-all-debug` build, 965 tests pass on both, `operator new` is `T` in both,
      and `clang-benchmarks-release` builds.
11. **`import std;`.** Enable the CMake flag, then replace the std `#include`s in every module preamble
    and consumer with `import std;`. Third-party includes stay before it. glm moves to its own module in
    the same step. **Done (2026-12-21).**
    - The root `CMakeLists.txt` sets CMake 4.3's `CMAKE_EXPERIMENTAL_CXX_IMPORT_STD` ID before `project()`
      and `CMAKE_CXX_MODULE_STD ON`. An existing build folder needs one `cmake --fresh`: CMake caches its
      toolchain check from before the gate was set.
    - 256 files `import std;`. It carries no macros and no unqualified C names, so C headers stay where a
      file uses them: `<cstddef>` in 143 files (bare `size_t`), `<cstdint>` in 9 (`uintptr_t`, and
      `SIZE_MAX` in the four allocators, which got it from another std header), `<cstdio>` in 2 (`stdout`,
      `FILE`).
    - glm comes from its own module: `Dependencies.cmake` builds `glm/glm.cppm` as `glm_module` and the
      engine links it. 113 files `import glm;` and none includes a glm header. glm's module exports all 38
      glm names the project uses.
    - Why glm moved: a module that included glm while importing modules that also include it spent most
      of its compile writing its module file, 15–20 s each for the physics modules
      (`sat_algorithm.cppm`: 15.2 of 15.9 s in `WriteAST`, for an 18 MB file). A test module with
      `sat_algorithm`'s imports took 0.1 s with no glm include, 0.6 s with glm and no imports, and 31 s
      with both: Clang merges every glm declaration with each imported copy. The clean Debug build took
      101 s with `import std;` and glm included (133 s at step 10), and 20.5 s after the move.
    - `collision_system.cpp` used POSIX `uint`, which reached it from `<sys/types.h>` through glm's
      headers; it is `u32`, the element type it reads.
    - Benchmarks against the baseline commit (`a344e35`, built side by side) found functions defined in
      their class that a module doesn't inline across files: the job queue's `TryPush`, `TryPop`,
      `TrySteal` and `LooksEmpty`, called from `job_system.cpp`, and `MemoryScope`'s constructor and
      destructor, which every `VE_MEMORY_SCOPE` runs. Declaring 41 passes into a warm graph ran 12% over
      the baseline. All six are `VE_INLINE`, as are the step 7 and step 9 fixes (`PassNode`/`ResourceNode`
      constructors, `MockSilentCommandList`'s `Begin`/`End`/`EmitBarriers`).
    - Benchmark method: `bench_ab.py` runs both binaries from paths of equal length. The launch path's
      length shifts the main thread's stack, and alone moved the job dispatch benchmarks by up to 35%; the
      comparisons in steps 6–10 ran the older build from the longer path. Code placement moves results
      too: a 16-byte shift of `FrameGraphCore::Compile`, with identical code, moved the frame graph
      compile rows by 4–8%, and padding it back removed the difference.
    - `CLAUDE.md`: CMake 4.3, the `import std;` and `import glm;` rules, `VE_INLINE` for hot functions.
    - Verified: `clang-all-debug`, `gcc-all-debug` and `clang-all-release` build from clean; 965 tests
      pass on both compilers, through Catch2 and `ctest`; `operator new` is `T` in both; the editor and
      sandbox reach their main loop; Fedora's clangd 23.1.8 builds the modules and passes `--check` on a
      converted file with 0 errors.

---

## Verification

- **Every step:** build and tests as above, plus `clang-format --dry-run --Werror` (Mason path) on the
  touched files, `.cppm` included.
- **After steps 3, 10 and 11:** `nm` check that the engine's `operator new` replacement is still linked
  into `tests`.
- **After steps 6, 7 and 11:** `clang-benchmarks-release` against the baseline. Investigate any
  regression above about 5% before moving on.
- **Final:**
  - clean configure + build of `clang-all-debug`, `gcc-all-debug`, `clang-all-release`;
  - `ctest`;
  - launch `editor` and `sandbox` to their main loop (they draw nothing yet);
  - compare clean and incremental Debug build times with the baseline;
  - clangd go-to-definition works in a converted file.

## Open risks

- **GCC 16 crashes defining an imported defaulted comparison in a plain file.** When a plain file (a
  test) is the first to compare two values of a module's type whose `operator==` is `= default`, GCC
  must define the operator there and segfaults. Step 7 hit it with `TextureDescriptor` and
  `BufferDescriptor` in `transient_pool_tests.cpp`. The member form crashes too. The workaround makes
  the module define it: `static_assert(T{} == T{});` after the type. The other 12 defaulted comparisons
  haven't triggered it; add the same line to any that does.
- CMake's per-consumer copies of the engine's module files don't get the engine's private flags, so
  Clang prints "argument unused during compilation: '-c'" for each of them (warnings, not errors,
  since `-Werror` is private too). Step 10 found they come from the dependency scanner
  (`clang-scan-deps`), which ignores `-Wno-unused-command-line-argument`, so making the flag public
  doesn't silence them.

- **GCC can't merge a libstdc++ hidden friend instantiated twice.** If a plain file's textual code (an
  unconverted engine header's inline functions) instantiates a libstdc++ hidden friend before an import
  that carries the same instantiation, GCC fails with "mangling of … conflicts with a previous mangle".
  Step 6 hit it with `__normal_iterator`'s `operator==` for `std::vector<u32>`: `frame_graph.h`'s inline
  code, then the `sphere` import, in `frame_graph_tests.cpp` through `vulkyrie.h`. Import first and it
  compiles, so step 6 listed the physics headers above the frame graph's in `vulkyrie.h` (step 8 made
  it a single import, so the order no longer exists). Neither
  `-fabi-version=0`, `-fno-module-lazy` nor `-fmodule-implicit-inline` helps. Related GCC work:
  [PR114275](https://gcc.gnu.org/bugzilla/show_bug.cgi?id=114275) (temploid friends instantiated in
  more than one place aren't deduplicated). It can recur until no plain engine headers remain (end of
  step 8), and in step 9 if a third-party header's inline code does the same before an import.
  Step 9 didn't hit it, with Catch2 included before the imports in every test.

- **Two renderer files are out of the build.** `frame_graph_resource_tests.cpp` and
  `pooled_transients_benchmarks.cpp` call `Device<B>::GetRegistry()`/`GetTransients()`, which were
  removed in `7f7127e`. They're excluded by `list(REMOVE_ITEM …)` in `tests/CMakeLists.txt` and
  `benchmarks/CMakeLists.txt` until rewritten. `mock_backend.h` got stubs for the four concept members
  it lacked (`SemaphoreSubmit`, `NextSignalValue`, `MarkDeviceLost`, `test()`).
- Release builds failed at HEAD in `vulkan_context.cpp`: `logCapabilities` is only called under
  `VE_DEBUG`, and its loop variable is used only by `VINFO`, which compiles out in Release. Both now
  carry `[[maybe_unused]]`.
- **The whole physics step is broken**, so step 6 relies on the component benchmarks:
  - `CollisionSystem::CreateContacts()` is a TODO (`collision_system.cpp:121`), so overlaps are never
    resolved and bodies fall through the ground;
  - in Debug, the check at `overlapping_pairs.cpp:149` rejects broadphase ID `0` and traps on the
    first pair;
  - a world of overlapping spheres throws `std::bad_alloc` in Release.
- clangd mid-migration: plain files importing through a shim need a clangd that matches the compiler
  (step 1). After step 10 no shims remain.
- Every engine module interface compiles once more for the other targets (CMake's synthetic targets).
  All five consumers share one copy (`engine@synth_…`), so each public module compiles twice in total.
- **A glm header included in any module brings back the merge cost** (15–30 s per file, step 11).
  `CLAUDE.md` states the rule; nothing enforces it.
- **clangd must come from the compiler's LLVM build.** Mason's clangd (23.1.0, another build) fails to
  build `std`, and VS Code's bundled clangd is 21.1.8; Fedora's `clang-tools-extra` installs the matching
  `/usr/bin/clangd`.
- Windows presets go unbuilt until someone builds on Windows.
- clang-tidy 23.1.8 is installed (`clang-tools-extra`) but hasn't been run on the modules, so how its
  checks handle them is unknown.

## Results

Baseline taken 2026-12-21 on 16 threads, after the mock stubs and the two exclusions (see Open risks).

| Measure | Baseline | After |
|---|---|---|
| Clean `clang-all-debug` build | 28.1 s (329 steps) | 20.5 s (1172 steps) |
| Clean `gcc-all-debug` build | not measured | 47.1 s |
| Clean `clang-all-release` build | not measured | 20.0 s |
| Incremental (touch `rigid_body.h` / `.cppm`) | 19.7 s (86 steps) | 8.8 s (103 steps) |
| Incremental (touch `logger.h` / `.cppm`) | 28.0 s (324 steps) | 14.2 s (381 steps) |
| Tests (`clang-all-debug`) | 965 cases, 18 771 assertions, all pass | the same, and on `gcc-all-debug` |
| Engine `operator new` in `tests` | defined (`T`) | defined (`T`) |
| Benchmarks (`clang-benchmarks-release`) | 44 results, below (physics rows last) | within 5% of `a344e35` run side by side, except rows that move with code placement alone (step 11): the frame graph compile rows by up to 8%, and the queue's push + pop (+0.5 ns) and `TryPop` drain (+0.3 µs), which match the baseline when padded to its code offset |

### Benchmark baseline (`clang-benchmarks-release`, mean of Catch2's samples)

| Test case | Benchmark | Mean | Std dev |
|---|---|---|---|
| Frame graph scaling | Full frame cycle - 60 passes | 12.6 µs | 894 ns |
| Frame graph scaling | Full frame cycle - 80 passes | 18.4 µs | 571 ns |
| Frame graph scaling | Full frame cycle - 100 passes | 25.7 µs | 626 ns |
| Frame graph scaling | Compile only - 60 passes | 8.85 µs | 1.04 µs |
| Frame graph scaling | Compile only - 80 passes | 13.7 µs | 1.15 µs |
| Frame graph scaling | Compile only - 100 passes | 20 µs | 1.14 µs |
| Dependency graph shapes | Fan-out 256 + join | 80 µs | 3.12 µs |
| Dependency graph shapes | Chain of 256 | 78.7 µs | 3.2 µs |
| Frame graph culling | Compile a graph that is half dead | 5.4 µs | 863 ns |
| Frame graph compilation | Compile 41 passes / 41 resources | 5.04 µs | 888 ns |
| Frame graph compilation | Declare + compile a full frame | 6.92 µs | 123 ns |
| Job dispatch overhead | Run + Wait, one empty job | 554 ns | 158 ns |
| Job dispatch overhead | Run + Wait, 1024 empty jobs | 243 µs | 5.87 µs |
| ParallelFor against a serial loop | Serial loop, 10000 items | 648 µs | 19.9 µs |
| ParallelFor against a serial loop | ParallelForRange, grain 1 | 328 µs | 5.14 µs |
| ParallelFor against a serial loop | ParallelForRange, grain 32 | 93.8 µs | 4.58 µs |
| ParallelFor against a serial loop | ParallelForRange, grain 256 | 63.4 µs | 7.41 µs |
| ParallelFor against a serial loop | ParallelForRange, grain 4096 | 323 µs | 30.7 µs |
| Job throughput scales with worker count | 512 jobs of MEDIUM_WORK - synchronous | 332 µs | 13.9 µs |
| Job throughput scales with worker count | 512 jobs of MEDIUM_WORK - 1 worker | 190 µs | 21.9 µs |
| Job throughput scales with worker count | 512 jobs of MEDIUM_WORK - 2 workers | 136 µs | 14.1 µs |
| Job throughput scales with worker count | 512 jobs of MEDIUM_WORK - 4 workers | 95.1 µs | 11.6 µs |
| Job throughput scales with worker count | 512 jobs of MEDIUM_WORK - 8 workers | 88.5 µs | 8.97 µs |
| Job throughput scales with worker count | 512 jobs of MEDIUM_WORK - 15 workers | 97 µs | 4.1 µs |
| Frame graph construction | Declare 41 passes into a warm graph | 2.12 µs | 256 ns |
| Frame graph construction | Declare 41 passes into a fresh graph | 3.64 µs | 56.5 ns |
| Frame graph execution | Execute 41 passes (serial, fused) | 546 ns | 1.18 ns |
| Frame graph execution | Record + Submit (serial) | 557 ns | 10 ns |
| Frame graph execution | Record + Submit (parallel) | 13.8 µs | 1.01 µs |
| ParallelFor scales with worker count | 10000 items of SMALL_WORK - synchronous | 655 µs | 21.4 µs |
| ParallelFor scales with worker count | 10000 items of SMALL_WORK - 1 worker | 354 µs | 31.7 µs |
| ParallelFor scales with worker count | 10000 items of SMALL_WORK - 2 workers | 237 µs | 3.03 µs |
| ParallelFor scales with worker count | 10000 items of SMALL_WORK - 4 workers | 153 µs | 17.7 µs |
| ParallelFor scales with worker count | 10000 items of SMALL_WORK - 8 workers | 87.2 µs | 7.1 µs |
| ParallelFor scales with worker count | 10000 items of SMALL_WORK - 15 workers | 61.9 µs | 6.57 µs |
| JobQueue owner-side operations | Push + pop round trip | 11.9 ns | 0.168 ns |
| JobQueue owner-side operations | Fill 1024, drain via TryPop | 6.62 µs | 167 ns |
| JobQueue owner-side operations | Fill 1024, drain via TrySteal | 11.8 µs | 2.08 µs |
| Dynamic AABB tree | Build - 1000 leaves | 231 µs | 12.6 µs |
| Dynamic AABB tree | Query overlapping pairs - 1000 leaves | 892 µs | 60.6 µs |
| Dynamic AABB tree | Force-reinsert every leaf - 1000 leaves | 274 µs | 5.13 µs |
| Narrow phase | Sphere vs sphere - 1000 pairs | 4.43 µs | 139 ns |
| Narrow phase | Sphere vs box - 1000 pairs | 131 µs | 8.75 µs |
| Narrow phase | Capsule vs capsule - 1000 pairs | 30.1 µs | 6.3 µs |
