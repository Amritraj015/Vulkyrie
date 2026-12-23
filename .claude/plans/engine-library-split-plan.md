# Engine Library Split

## Context

The C++ modules migration (`cpp-modules-migration-plan.md`) left the whole engine in one static library,
`engine`. Nothing stops a lower subsystem from importing a higher one, and three subsystems already import each
other in a loop:

- `core.application` imports `renderer.renderer`
- `renderer.camera` imports `input.inputs`
- `inputs.cpp` imports `core.application`

This plan splits the engine into 14 static libraries plus two thin targets (an umbrella and the program entry
point). Each library has its own CMake target and its own folder, and lists the libraries it imports. CMake builds
a target only against the modules of the targets it links (cmake-cxxmodules manual, "Generate": the collate step
reads "the collate results of any dependent targets which provide C++ modules"), so an import in the wrong
direction fails the build. It also adds `docs/architecture.md`, which is the reference for the structure.

Decisions taken with Raj on 2026-12-21:

- the fine split (14 libraries);
- flat folders: a module's interface sits next to its implementation, and private modules go in `internal/`;
- a single `tests` binary;
- the keyboard fly-camera moves to a new `scene` library;
- `docs/architecture.md` is written as part of the refactor.

Every library is static. Apps link one target, `Vulkyrie::Engine`, and the linker copies what they use into the
executable, as it does today. Nothing loads at run time.

Out of scope:
- renaming files to drop redundant prefixes (`vulkan/internal/vulkan_context.cppm` stays as named);
- moving `editor/` and `vulky-cli/` under a `tools/` folder;
- shared libraries and hot reload;
- one test binary per library;
- `runtime/`, which isn't in the build;
- Windows verification.

---

## Locked decisions

### 1. The libraries and their dependencies

Each library is the folder `engine/<lib>/`, with CMake target `vulkyrie_<lib>` and the alias in the table. It
lists every engine library it imports directly. The dependency is PUBLIC when one of its public module interfaces
imports that library, and PRIVATE when only implementation files or `internal/` modules do. A library is listed
even when another dependency already brings it in. Every library also links `Vulkyrie::Core` PUBLIC (through the
helper in decision 6), so it gets the global compile definitions. The edges below were computed from today's
imports, with the three changes in decision 4 applied, and form no cycle.

| Folder | Alias | Holds (today's paths) | PUBLIC deps | PRIVATE deps | Third-party |
|---|---|---|---|---|---|
| `core/` | `Vulkyrie::Core` | `types.cppm`, `vulkyrie_macros.hpp`, `core/*.cppm` except application/layer/layer_stack/platform, `core/types/`, `core/utilities/`, `debug/`, the logger sinks, `log_formatting`, the version module | — | — | `Threads::Threads`, `glm_module` (PUBLIC: core's public modules import glm) |
| `memory/` | `Vulkyrie::Memory` | `memory/` (incl. `global_new_delete.cpp`) | Core | — | — |
| `jobs/` | `Vulkyrie::Jobs` | `core/jobs/` (incl. `job_queue`) | Core, Memory | — | — |
| `ecs/` | `Vulkyrie::ECS` | `core/ecs/` | Core | — | — |
| `platform/` | `Vulkyrie::Platform` | `core/platform`, `events/`, `input/` | Core | — | `vulkyrie_glfw` (PRIVATE) |
| `rhi/` | `Vulkyrie::RHI` | `renderer/rhi/`, `renderer/backend_concepts` | Core | — | — |
| `renderer/` | `Vulkyrie::Renderer` | `renderer/renderer`, `renderer_impl`, `common/`, `frame_graph/`, `shaders/`, `materials/`, `vendor/stb_image.cpp`, the GLSL file, `renderer/backup/` | Core, Memory, Jobs, RHI | — | stb include dir, `unofficial::spirv-reflect`, `assimp::assimp` (all PRIVATE) |
| `vulkan/` | `Vulkyrie::Vulkan` | `src/renderer/vulkan/` | Core, RHI, Renderer | Memory | `vulkyrie_vulkan_sdk`, `vulkyrie_glfw` (PRIVATE) |
| `open_gl/` | `Vulkyrie::OpenGL` | `src/renderer/open_gl/` | Core, RHI, Renderer | — | `glad::glad`, `vulkyrie_glfw` (PRIVATE) |
| `physics/` | `Vulkyrie::Physics` | `physics/` | Core, ECS | Memory | — |
| `audio/` | `Vulkyrie::Audio` | `audio/` | Core | Memory | `OpenAL::OpenAL` (PRIVATE) |
| `networking/` | `Vulkyrie::Networking` | `networking/` | Core | — | — |
| `scene/` | `Vulkyrie::Scene` | `renderer/camera` | Core, Platform | — | — |
| `application/` | `Vulkyrie::Application` | `core/application`, `layer`, `layer_stack` | Core, Platform, Renderer | RHI, Vulkan, OpenGL | — |
| `main/` | `Vulkyrie::Main` | `src/main.cpp` | — | Core, Memory, Jobs, Application | — |
| `engine/*.cppm` | `Vulkyrie::Engine` | the umbrella modules | the 12 libraries in the umbrella | — | — |

The graph below leaves out edges that other edges already imply (renderer → core, application → renderer, …).

```mermaid
graph BT
    memory --> core
    jobs --> memory
    ecs --> core
    platform --> core
    rhi --> core
    renderer --> jobs
    renderer --> rhi
    vulkan --> renderer
    open_gl --> renderer
    physics --> ecs
    physics --> memory
    audio --> memory
    networking --> core
    scene --> platform
    application --> platform
    application --> vulkan
    application --> open_gl
    main --> application
```

Notes:

- Assimp, spirv-reflect and stb have no users outside `renderer/backup/`. They're attached to the renderer, PRIVATE,
  so nothing changes for vcpkg and they're ready when the renderer uses them.
- The backends depend on the renderer, not the other way round. `vulkan_renderer.cpp` and `open_gl_renderer.cpp`
  instantiate `RendererImpl<B>`, which lives in the renderer. Only the application, the layer above the backends,
  picks one at run time. Vulkan and OpenGL types never reach a module outside their library: volk, VMA and glad
  are PRIVATE, and only `internal/` modules include them.
- `Vulkyrie::Engine` re-exports neither backend. Apps never create a backend directly.

### 2. Folder layout and module names

- **Module name = `vulkyrie.` + the path under `engine/`**, with `/` as `.` and no extension:
  `engine/jobs/job_system.cppm` is `vulkyrie.jobs.job_system`. The one exception is `engine/vulkyrie.cppm`, which
  is `vulkyrie`.
- **The interface sits next to its implementation:** `engine/jobs/job_system.cppm` and
  `engine/jobs/job_system.cpp`. A `.cpp` with no `.cppm` of the same name is either a plain file or an
  implementation file of a module named in its first lines (as today).
- **`internal/` holds private modules.** Every `.cppm` under `engine/<lib>/internal/` goes in the library's
  PRIVATE module file set, so no other library can import it. Everything else is in the PUBLIC set. CMake also
  rejects a public module of the library that imports one of its own `internal/` modules (manual, "Module
  Visibility"). `.cpp` files may sit in `internal/` next to the modules they implement. The folder is called
  `internal` and not `private` because `private` is a C++ keyword and can't appear in a module name.
- **Umbrella modules sit in `engine/` itself:** `engine/physics.cppm` is `vulkyrie.physics`, next to the
  `engine/physics/` folder (the path rule, with no exception). They belong to `Vulkyrie::Engine`, which no engine
  library links. So the "engine code never imports an umbrella" rule, written by hand today, becomes a build
  error.
- **Clusters and partitions keep their names.** Partition names are paths below the cluster's folder, and those
  folders don't change: `vulkyrie.physics.world:body.rigid_body` stays. Only the primary name of two clusters
  changes (table in decision 3).
- **Test-visible modules need nothing special.** `job_queue` and `log_formatting` are ordinary public modules (not
  in `internal/`), which removes the regex list from today's `engine/CMakeLists.txt`. They stay out of the
  umbrellas, as today.
- **`.cppm` and snake_case stay.** `.ixx` is MSVC's convention, and CMake, Clang and GCC all accept `.cppm`.

### 3. Module renames

62 of today's 149 engine modules are renamed, plus the two factory modules that step 1 adds. The import or module
lines of 298 files change (266 in the engine,
23 in tests, 9 in benchmarks). The rules, applied to whole module names (never as a substring):

| Old name | New name |
|---|---|
| `vulkyrie.types` | `vulkyrie.core.types` |
| `vulkyrie.debug.X` | `vulkyrie.core.debug.X` |
| `vulkyrie.core.console_log_sink`, `vulkyrie.core.file_log_sink` | `vulkyrie.core.internal.…` |
| `vulkyrie.core.jobs.X` | `vulkyrie.jobs.X` |
| `vulkyrie.core.ecs.X` | `vulkyrie.ecs.X` |
| `vulkyrie.core.platform` | `vulkyrie.platform.platform` |
| `vulkyrie.events.X` | `vulkyrie.platform.events.X` |
| `vulkyrie.input.X` | `vulkyrie.platform.input.X` |
| `vulkyrie.core.application` (cluster: `:layer`, `:layer_stack` unchanged) | `vulkyrie.application.application` |
| `vulkyrie.memory.allocation_block` | `vulkyrie.memory.internal.allocation_block` |
| `vulkyrie.renderer.rhi.X` | `vulkyrie.rhi.X` |
| `vulkyrie.renderer.backend_concepts` | `vulkyrie.rhi.backend_concepts` |
| `vulkyrie.renderer.camera` | `vulkyrie.scene.camera` |
| `vulkyrie.renderer.vulkan.vulkan_renderer`, `vulkyrie.renderer.open_gl.open_gl_renderer` (created in step 1) | `vulkyrie.vulkan.vulkan_renderer`, `vulkyrie.open_gl.open_gl_renderer` (public, so matched before the next two rows) |
| `vulkyrie.renderer.vulkan.X` (cluster `vulkan_context` included) | `vulkyrie.vulkan.internal.X` |
| `vulkyrie.renderer.open_gl.X` | `vulkyrie.open_gl.internal.X` |
| `vulkyrie.materials.X` | `vulkyrie.renderer.materials.X` |

Unchanged: the rest of `vulkyrie.core.*` (logger, status_codes, constants, graphics_api, time_step,
noise_generator, utilities, `core.types.*`, `core.utilities.*`, log_formatting), `vulkyrie.memory.*` other than
`allocation_block`, `vulkyrie.physics.*`, `vulkyrie.audio.*`, `vulkyrie.networking.*`, and
`vulkyrie.renderer.{renderer, renderer_impl, common.*, frame_graph.*, shaders.*}`. The new modules are:

- `vulkyrie.core.version` (decision 8);
- `vulkyrie.vulkan.vulkan_renderer` and `vulkyrie.open_gl.open_gl_renderer` (decision 4);
- the umbrellas `vulkyrie.jobs`, `vulkyrie.ecs`, `vulkyrie.platform`, `vulkyrie.rhi`, `vulkyrie.scene` and
  `vulkyrie.application`.

The umbrellas `vulkyrie.debug`, `vulkyrie.events`, `vulkyrie.input` and `vulkyrie.materials` are deleted. No app,
test or benchmark imports them: every consumer imports `vulkyrie` or a specific module.

`vulkyrie.core.types` (the aliases) and `vulkyrie.core.types.handle` and its siblings are separate modules, in the
same way `vulkyrie.core.utilities` and `vulkyrie.core.utilities.uuid` already are. The aliases don't re-export the
`core/types/` modules.

### 4. Breaking the loop

- **Input gets its window from the platform, not the application.** `inputs.cppm` exports
  `namespace detail { void BindInputWindow(void *nativeWindow) noexcept; }`.
  - `inputs.cpp` keeps the pointer in an anonymous-namespace `GLFWwindow *`. Its three functions read that pointer
    instead of calling `Application::GetSingleton().GetWindowHandle()`, and `VASSERT` that it's set.
  - `Platform::CreateWindow` calls `detail::BindInputWindow(pWindow)` once the window exists, and `~Platform`
    calls `detail::BindInputWindow(nullptr)` before `glfwDestroyWindow`.
  - `inputs.cpp` drops `import vulkyrie.core.application;`, and `platform.cpp` imports the input module. Both are
    in the platform library.
  - Cost: one load from a global, against today's two (the singleton, then the platform pointer). It allocates
    nothing. In Debug it adds one pointer compare per call (the `VASSERT`).
- **The renderer factory moves above the backends.**
  - `Renderer::Create` is deleted from `renderer.cppm`, along with `src/renderer/renderer.cpp`, which only defined
    it.
  - Each backend gets a public interface that declares its factory: `vulkan/vulkan_renderer.cppm` exports
    `[[nodiscard]] Scope<Renderer> CreateVulkanRenderer(const DeviceCreationInfo &info);`, with a Doxygen
    comment, importing `vulkyrie.core.types`, `vulkyrie.renderer.renderer` and `vulkyrie.rhi.rhi_types`.
  - Today's `vulkan_renderer.cpp` becomes that module's implementation file (`module vulkyrie.vulkan.vulkan_renderer;`).
    It keeps its `static_assert`s, the `template class RendererImpl<VulkanBackend>;` instantiation and the
    function body.
  - OpenGL is the same: `open_gl/open_gl_renderer.cppm` and `.cpp`, exporting `CreateOpenGLRenderer`.
  - `application.cpp` gets `CreateRenderer(GraphicsAPI, const DeviceCreationInfo &)` in its anonymous namespace,
    with today's `Renderer::Create` switch moved in unchanged (the `VASSERT` default, then `std::unreachable()`).
    It imports both factory modules, and `Application::Run` calls it.
  - The factories are module-owned functions defined in their own module, so they need no `extern "C++"`.
  - `renderer_impl.cppm` becomes public (`engine/renderer/renderer_impl.cppm`), because the backend libraries
    import it. It stays out of the `vulkyrie.renderer` umbrella.
- **The camera moves to `scene`.** `renderer/camera.cppm` → `engine/scene/camera.cppm`, renamed
  `vulkyrie.scene.camera`. It imports only core, platform (`key_code`, `inputs`) and glm, and nothing imports it
  except the renderer umbrella, which drops it. The new `vulkyrie.scene` umbrella exports it.

### 5. Third-party code and compile definitions

- **Every library links its third-party dependencies PRIVATE** (table above). No public engine module includes a
  third-party header: only `vulkan/internal/` and `open_gl/internal/` modules include volk, VMA and glad. Static
  libraries pass PRIVATE dependencies on as link-only, so the executables still link them.
- **glm** comes through `Vulkyrie::Core`, PUBLIC, because core's public modules import glm. Every library and
  consumer can then `import glm;`, as today.
- **Wrapper targets** in `cmake/Dependencies.cmake` group a third-party library with the definition that has to go
  with it:
  - `vulkyrie_glfw` (INTERFACE): `glfw` plus `GLFW_INCLUDE_NONE`;
  - `vulkyrie_vulkan_sdk` (INTERFACE): `volk::volk`, `volk::volk_headers`, `GPUOpen::VulkanMemoryAllocator` plus
    `VK_NO_PROTOTYPES`.

  Only files that include GLFW or Vulkan headers need those two definitions, and all of them are in the platform,
  vulkan and open_gl libraries.
- **These definitions stay global**, PUBLIC on `Vulkyrie::Core`, so every engine file and consumer sees the same
  set as today: `VE_EXPORTS`, `$<$<CONFIG:Debug>:VE_DEBUG>`, `VE_LOG_LEVEL=${VE_LOG_LEVEL}` and
  `VE_VK_ENABLE_VALIDATION`. `VE_VK_ENABLE_VALIDATION` adds a `DebugName` member to
  `GraphicsPipelineDescriptor`/`ComputePipelineDescriptor` (`rhi/pipeline_types.cppm:96`), so files that disagreed
  on it would disagree on those structs' layout. The MSVC `PUBLIC` options (`/Zc:preprocessor /EHsc`) move to core
  too.
- A module compiled with one set of `-D` flags and imported by a file with another already builds on both
  compilers. `glm_module` is compiled without `VE_*` and imported everywhere.

### 6. CMake structure

```
CMakeLists.txt                 project, options, include(Dependencies), include(VulkyrieLibrary), add_subdirectory(...)
cmake/Dependencies.cmake       moved from the root, plus the two wrapper targets
cmake/VulkyrieLibrary.cmake    vulkyrie_add_library() and vulkyrie_set_warnings()
engine/CMakeLists.txt          add_subdirectory for each library in dependency order, then Vulkyrie::Engine
engine/<lib>/CMakeLists.txt    one vulkyrie_add_library() call, plus anything only that library needs
```

`vulkyrie_add_library(<lib> ALIAS <Name> [PUBLIC_DEPS …] [PRIVATE_DEPS …] [EXTRA_MODULES …] [EXTRA_BASE_DIRS …])`:

- globs `CONFIGURE_DEPENDS` `*.cpp` and `*.cppm` recursively under `${CMAKE_CURRENT_SOURCE_DIR}`, and splits the
  modules on `/internal/`;
- `add_library(vulkyrie_<lib> STATIC <cpp files>)` and `add_library(Vulkyrie::<Name> ALIAS vulkyrie_<lib>)`;
- `target_compile_features(… PUBLIC cxx_std_26)`;
- adds the PUBLIC `CXX_MODULES` set (non-internal modules plus `EXTRA_MODULES`) and the PRIVATE set
  (`vulkyrie_<lib>_internal`, `TYPE CXX_MODULES`), **each only when it has files**. A library with an empty module
  set fails generation ("No SOURCES given to target: …@synth_…", migration step 2). `BASE_DIRS` is the library
  folder plus `EXTRA_BASE_DIRS`;
- calls `vulkyrie_set_warnings`, which carries today's engine flags as PRIVATE:
  - Clang and GCC: `-Wall -Wextra -Wconversion -Wsign-conversion -Wpedantic -Werror`;
  - Clang only: `-Wno-unused-command-line-argument`;
  - MSVC: `/W4 /WX`;
- links `Vulkyrie::Core` PUBLIC (except for core itself), then `PUBLIC_DEPS` and `PRIVATE_DEPS`.

The glob in `engine/<lib>/` never reaches another library, because libraries are sibling folders. The umbrella
glob in `engine/CMakeLists.txt` is a non-recursive `file(GLOB … ${CMAKE_CURRENT_SOURCE_DIR}/*.cppm)`.
`renderer/backup/` holds only `.hbak`/`.cppbak` files, which neither glob matches.

Special cases:

- `engine/core/CMakeLists.txt`:
  - `configure_file(version.cppm.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.cppm @ONLY)`, passed as
    `EXTRA_MODULES`, with `EXTRA_BASE_DIRS` set to the generated folder;
  - `target_include_directories(vulkyrie_core PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>)`, so
    `#include "vulkyrie_macros.hpp"` works everywhere;
  - the global definitions from decision 5.
- `engine/vulkan/CMakeLists.txt`: `target_include_directories(vulkyrie_vulkan PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/internal)`,
  for `vulkan_macros.hpp`. The six `#include "renderer/vulkan/vulkan_macros.hpp"` lines become
  `#include "vulkan_macros.hpp"`.
- `engine/renderer/CMakeLists.txt`: `target_include_directories(vulkyrie_renderer PRIVATE ${STB_INCLUDE_DIRS})`.
- `engine/main/CMakeLists.txt`: the helper with no modules (just `main.cpp`).
- `engine/CMakeLists.txt`:
  - `add_library(vulkyrie_engine STATIC)` with the umbrella modules as its PUBLIC module set;
  - links the 12 umbrella libraries PUBLIC;
  - `vulkyrie_set_warnings`;
  - alias `Vulkyrie::Engine`.

Consumers:

| Target | Links |
|---|---|
| `editor` | `Vulkyrie::Engine Vulkyrie::Main imgui::imgui glad::glad` |
| `sandbox` | `Vulkyrie::Engine Vulkyrie::Main imgui::imgui` |
| `tests`, `benchmarks` | `Catch2::Catch2WithMain Vulkyrie::Engine` |
| `vulky` | `Vulkyrie::Engine` |

- `editor` gets `glad::glad` because `vulkyrie_layer_ui.cpp` includes `<glad/glad.h>` and calls GL itself.
- Tests and benchmarks don't link `Vulkyrie::Main`, so they can't pick up the engine's `main` by link order. Today
  `main.cpp` is in `libengine.a`, and only Catch2's `main` resolving first keeps it out.
- `vulky` doesn't link `Main`: it has its own `main`.

### 7. Program entry

`main.cpp` moves to `engine/main/main.cpp` as its own library, `Vulkyrie::Main`. It's a plain file that defines
`main` and calls `CreateApplication`. `CreateApplication` stays declared in `application.cppm` as
`export extern "C++"`, and each app still defines it.

### 8. Engine version module

`include/version.h.in` (generated into `vulkyrie_version.h`) becomes `engine/core/version.cppm.in`, generated into
the module `vulkyrie.core.version`. It's the same five `inline constexpr` constants inside `export namespace
Vulkyrie`, importing `vulkyrie.core.types` and `vulkyrie.core.types.static_string`. `application.cpp` and
`vulkan_context.cpp` replace `#include <vulkyrie_version.h>` with `import vulkyrie.core.version;`. That removes the
last textual include of engine code, and with it the generated include folder. `vulkyrie.core` re-exports it.

### 9. Tests and benchmarks

One `tests` binary and one `benchmarks` binary, as today. Their folders follow the libraries:

- `tests/src/core/jobs/` → `tests/src/jobs/`;
- `benchmarks/src/core/jobs/` → `benchmarks/src/jobs/`;
- `tests.core.jobs.jobs_test_support` → `tests.jobs.jobs_test_support`.

Everything else already matches a library folder (`core/`, `memory/`, `physics/`, `renderer/`). `mock_backend`
stays in `tests/src/renderer/support/`, shared with the benchmarks as today. The two files outside the build
(`frame_graph_resource_tests.cpp`, `pooled_transients_benchmarks.cpp`) get the same import rewrite, unverified.

### 10. Architecture document

`docs/architecture.md` is the reference for the engine's structure, and `CLAUDE.md` points to it. Contents are in
step 6.

---

## File mapping

Paths are relative to `engine/`, as the tree stands after step 1. Applied in this order, first match wins:

| Old | New |
|---|---|
| `include/types.cppm` | `core/types.cppm` |
| `include/vulkyrie_macros.hpp` | `core/vulkyrie_macros.hpp` |
| `include/core/version.cppm.in` (step 1 rewrites `include/version.h.in` into it) | `core/version.cppm.in` |
| `include/<dir>.cppm`, `include/vulkyrie.cppm` (umbrellas) | `<dir>.cppm`, `vulkyrie.cppm` (rewritten, step 4) |
| `src/main.cpp` | `main/main.cpp` |
| `{include,src}/core/jobs/` | `jobs/` |
| `{include,src}/core/ecs/` | `ecs/` |
| `{include,src}/core/platform.*` | `platform/platform.*` |
| `include/events/` | `platform/events/` |
| `{include,src}/input/` | `platform/input/` |
| `{include,src}/core/application.*`, `include/core/layer*.cppm` | `application/` |
| `{include,src}/renderer/rhi/` | `rhi/` |
| `include/renderer/backend_concepts.cppm` | `rhi/backend_concepts.cppm` |
| `include/renderer/camera.cppm` | `scene/camera.cppm` |
| `src/renderer/vulkan/vulkan_renderer.{cppm,cpp}` (the `.cppm` created in step 1) | `vulkan/` |
| `src/renderer/open_gl/open_gl_renderer.{cppm,cpp}` | `open_gl/` |
| `src/renderer/vulkan/*` | `vulkan/internal/*` (incl. `vulkan_macros.hpp`, `vulkan_memory_allocator_impl.cpp`, the empty `vulkan_barrier.hpp` and `vulkan_descriptor_heap.cpp`) |
| `src/renderer/open_gl/*` | `open_gl/internal/*` (incl. the unused `open_gl_utilities.cppm`) |
| `{include,src}/renderer/backup/**` | `renderer/backup/**` (51 files, no name clashes) |
| `src/renderer/renderer_impl.cppm` | `renderer/renderer_impl.cppm` (public) |
| `{include,src}/renderer/**` (the rest) | `renderer/**` |
| `include/materials/` | `renderer/materials/` |
| `src/vendor/stb_image.cpp` | `renderer/internal/stb_image.cpp` |
| `src/library/shaders/glsl/flat-color.glsl` | `renderer/shaders/glsl/flat-color.glsl` (nothing references its path) |
| `src/core/{console,file}_log_sink.*` | `core/internal/` |
| `src/memory/allocation_block.cppm` | `memory/internal/allocation_block.cppm` |
| `include/debug/` | `core/debug/` |
| `{include,src}/core/**`, `src/core/log_formatting.cppm` (the rest) | `core/**` |
| `{include,src}/{memory,physics,audio,networking}/**` | `<same>/**` |

A dry run over all 375 files of today's tree gives no two old files mapping to the same new path. The script
repeats that check on the tree after step 1. `include/X.cppm` and `src/X.cpp`
land side by side as `X.cppm` and `X.cpp`. `engine/include/` and `engine/src/` end empty and are removed.

---

## Steps

Each step ends with `clang-all-debug` and `gcc-all-debug` **building** (compile and link, with no test run) and
`clang-format --dry-run --Werror` (Mason path) passing on the touched files. Raj reviews each step's diff, and it's
committed once he approves: one commit per step. The test suite runs once, after the last step (Verification).

0. **Baseline.** On HEAD, record clean `clang-all-debug` build time and step count, and incremental times after
   touching `physics/body/rigid_body.cppm` and `core/logger.cppm`, in the Results table. The migration's final
   numbers (20.5 s, 8.8 s, 14.2 s) were taken earlier on a drifting machine, so measure again. Also record the
   engine's synthetic targets in `build.ninja` (one today, `engine@synth_…`; `glm_module` and `std` have their
   own, which don't change).

   **Done (2026-12-21).** Numbers in Results.

1. **Break the loop, in place.** No file moves; the engine is still one library.
   - Input binding and the platform call sites (decision 4).
   - The two factory modules: `src/renderer/vulkan/vulkan_renderer.cppm` and
     `src/renderer/open_gl/open_gl_renderer.cppm`, for now named `vulkyrie.renderer.vulkan.vulkan_renderer` and
     `vulkyrie.renderer.open_gl.open_gl_renderer`. They're in the private set, which `application.cpp` (an
     implementation file in the same target) may import.
   - Delete `Renderer::Create` and `src/renderer/renderer.cpp`; add `CreateRenderer` in `application.cpp`.
   - The version module (decision 8) at `include/core/version.cppm.in`. `engine/CMakeLists.txt` generates it and
     adds it to the public set; remove the old `configure_file` and the `generated` include folder.
   - `inputs.cpp` imports `vulkyrie.core.logger` for its `VASSERT`s.
   - Check: `grep -rn 'import vulkyrie.core.application' engine` lists only `main.cpp` and the `core.cppm`
     umbrella.

   **Done (2026-12-21).** `clang-all-debug` and `gcc-all-debug` build. The input functions `VASSERT` that a
   window is bound.

2. **CMake scaffolding.** Still one library.
   - `git mv Dependencies.cmake cmake/Dependencies.cmake`; root `CMakeLists.txt` adds
     `list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")` and `include(Dependencies)`.
   - Add the wrapper targets (decision 5). `engine` links them PUBLIC in place of `glfw`, `volk::*` and VMA, and
     drops `GLFW_INCLUDE_NONE` and `VK_NO_PROTOTYPES` from its own definitions. Linked PUBLIC, the definitions
     still reach every target as today, so the build checks the wrappers before step 4 makes them PRIVATE per
     library.
   - Add `cmake/VulkyrieLibrary.cmake` (decision 6), not used yet.

   **Done (2026-12-21).** Both compilers build, and every compile line has the same definitions and flags as
   before. The engine already calls `vulkyrie_set_warnings`; `vulkyrie_add_library` waits for step 4.

3. **Move and rename, still one library.** A script in the scratchpad (not committed) does the mechanical part.
   1. Builds the file mapping above and the module rename map: it reads every `export module` declaration and
      applies decision 3's rules to the whole name. It prints both maps and stops on any clash.
   2. `git mv` each file to its new path, so rename detection works: only import lines change, well under git's
      50% similarity threshold.
   3. In every `*.cpp` and `*.cppm` under `engine/`, `tests/`, `benchmarks/`, `editor/`, `examples/` and
      `vulky-cli/` (not `renderer/backup/`), rewrites lines matching
      `^\s*(export\s+)?(import|module)\s+NAME(\s*:[\w.]+)?\s*;` whose `NAME` is in the map. Partition suffixes and
      `import :part;` lines stay as they are.
   4. Rewrites the six `vulkan_macros.hpp` includes.

   By hand:
   - `engine/CMakeLists.txt` globs `*.cpp` and `*.cppm` recursively under `engine/`. Modules under `/internal/` go
     in the private set, the rest in the public set; the test-visible regex goes. Include folders: `engine/core`
     PUBLIC (macro header), `engine/vulkan/internal` and the stb folder PRIVATE. The version module is generated
     from `engine/core/version.cppm.in`. Still one `engine` target.
   - Update the umbrellas' contents for the new names: drop `debug.cppm`, `events.cppm`, `input.cppm` and
     `materials.cppm`, and fold their modules into the owning library's umbrella (`vulkyrie.core`,
     `vulkyrie.platform`, `vulkyrie.renderer`). The full umbrella rewrite is step 4.

   Then: `cmake --preset clang-all-debug` (new globs), and build both compilers. Afterwards
   `grep -rnE '\bvulkyrie\.(types|debug|events|input|materials)\b|vulkyrie\.core\.(jobs|ecs|platform|application)\b|vulkyrie\.renderer\.(rhi|vulkan|open_gl|camera|backend_concepts)\b'`
   over `engine/`, `tests/`, `benchmarks/`, `editor/`, `examples/` (code and comments) finds nothing outside
   `renderer/backup/` and the sandbox layer demos.

   **Done (2026-12-21).**
   - 376 files moved and 64 modules renamed. The script rewrote 300 files, and git sees 372 renames.
   - The umbrellas got their final contents here, not in step 4. Their comment keeps today's wording with the new
     paths ("engine files import the specific module, or any edit under engine/<lib>/ recompiles them") until step
     4 rewords it.
   - `job_queue` is imported by tests and benchmarks, so the jobs umbrella says so.
   - Five test and benchmark comments that named `engine/src` were rewritten: the job queue is "a public module
     only so tests and benchmarks can import it", and Catch2's `main` replaces `engine/main/main.cpp`.
   - `clang-all-debug` and `gcc-all-debug` build.
   - `clang-format` adds no violation, but ten of the 357 touched files fail it, each with the count it had before step
     1 (list in step 6). This check passed the file list to zsh as one argument, so it checked nothing; step 6 re-ran
     it one file at a time.

4. **Split into libraries.**
   - Write `engine/<lib>/CMakeLists.txt` for the 14 libraries and `main/`, using decision 1's tables.
     `engine/CMakeLists.txt` becomes the `add_subdirectory` list in dependency order (core, memory, jobs, ecs,
     platform, rhi, renderer, vulkan, open_gl, physics, audio, networking, scene, application, main) plus
     `Vulkyrie::Engine`.
   - Rewrite the umbrellas (done in step 3), listing each library's public modules by hand:
     - `vulkyrie.core`: core's public modules, `version` included, `log_formatting` excluded;
     - `vulkyrie.memory`;
     - `vulkyrie.jobs`: without `job_queue`;
     - `vulkyrie.ecs`;
     - `vulkyrie.platform`: platform, input and the 19 event modules;
     - `vulkyrie.rhi`;
     - `vulkyrie.renderer`: without `renderer_impl`;
     - `vulkyrie.scene`, `vulkyrie.physics`, `vulkyrie.audio`, `vulkyrie.networking`, `vulkyrie.application`;
     - `vulkyrie`: the twelve above.

     Each keeps today's one-line note that engine code doesn't import umbrellas, reworded as the rule: "Apps and
     tests only: engine libraries don't link `Vulkyrie::Engine`."
   - Consumers link as in decision 6.
   - A missing dependency shows up as "module not found" during the scan or the build. Fix it by adding the
     dependency only if decision 1's graph allows it. Otherwise the import is wrong: stop and raise it with Raj.
   - **Negative check:** add `import vulkyrie.renderer.renderer;` to `engine/physics/world.cppm`, build, confirm it
     fails because the module can't be found, then revert.
   - Record the engine's synthetic target count (expected 15: the 14 libraries with public modules, everything
     but `main`, plus `vulkyrie_engine`) and the clean build time.

   **Done (2026-12-21).**
   - The 15 `CMakeLists.txt` files match decision 1's tables, and the consumers link as in decision 6. Both
     compilers built on the first try.
   - A script compared every engine import with the declared dependencies:
     - every library that a file imports is listed directly, PUBLIC exactly when a public module imports it;
     - no listed dependency goes unused;
     - each library's third-party headers match its third-party links;
     - only implementation files and `internal/` modules include them.
   - The umbrella comment now reads "Apps and tests only: engine libraries don't link `Vulkyrie::Engine`."
   - Negative check: `import vulkyrie.renderer.renderer;` in `physics/world.cppm` fails with "module
     'vulkyrie.renderer.renderer' not found". Reverted.
   - Engine synthetic targets: 15, one per library with modules plus `vulkyrie_engine`.
   - Clean `clang-all-debug` build, measured like step 0 (the `clean` target, then a timed build): 23.4 s (1346
     steps), against 21.9 s (1172 steps). One run each; Verification measures again.

5. **Tests and benchmarks folders** (decision 9). `git mv` the two `core/jobs/` folders, rename the support
   module, and update its importers and the `docs/jobs/job_system.md` links to them.

   **Done (2026-12-21).**
   - Both compilers build, compiling all 11 test files and 3 benchmark files from the new folders.
   - The four `docs/jobs/job_system.md` links to the moved folders and `benchmarks/README.md` now resolve from
     `docs/jobs/`. Its engine links wait for step 6.
   - The `benchmarks/README.md` layout block moved into this step from step 6, since it only names the moved
     folder.

6. **Documentation.**
   - **`docs/architecture.md`** (new). Sections:
     1. Purpose: the engine's structure, the rules that keep it, and where each kind of code goes. It describes
        structure, not runtime behaviour; it links `docs/jobs/job_system.md` and
        `docs/renderer/frame_graph/frame_graph.md` for those subsystems.
     2. Library map: decision 1's table (folder, alias, purpose, PUBLIC/PRIVATE deps, third-party) and the
        mermaid graph.
     3. Dependency rules:
        - the direction;
        - "list every library you import; PUBLIC if a public module imports it";
        - CMake enforces it, citing the cmake-cxxmodules manual;
        - how to add a dependency, and what to do when the graph forbids one (move the code down, or invert the
          dependency the way the input binding and the renderer factory do).
     4. Folder layout and module naming: the path rule and its one exception, side-by-side interface and
        implementation, `internal/`, umbrellas in `engine/`, clusters and partitions with their five instances.
     5. Third-party code: PRIVATE links, the wrapper targets, glm through core, the global definitions and why
        `VE_VK_ENABLE_VALIDATION` must stay global.
     6. The renderer seam: `rhi` ← `renderer` ← `vulkan`/`open_gl` ← `application`, `RendererImpl<B>`
        instantiated in each backend, `CreateRenderer` in `application.cpp`.
     7. Program entry and static linking:
        - `Vulkyrie::Main` and `CreateApplication`;
        - why tests don't link `Main`;
        - the `operator new` anchor (`detail::ForceLinkGlobalNewDelete`) and why it only works while
          `global_new_delete.cpp` and `memory_scope.cppm` share a library.
     8. Startup order in `main` (logger, memory, jobs, application, then shutdown in reverse), as `main.cpp`
        states it.
     9. Checklists: adding a module, adding a library (folder, `CMakeLists.txt`, `add_subdirectory` position,
        umbrella, `Vulkyrie::Engine` link, this document), adding a third-party dependency.
     10. Build cost: one synthetic copy per library with public modules (each public module compiles twice), the
         glm rule (never include a glm header), and `VE_INLINE` for hot functions called across modules.
   - **`CLAUDE.md`:**
     - Project overview: libraries, not "the `engine` static library"; drop `examples/asteroids`, which doesn't
       exist.
     - Build section: the per-library globbing and `internal/`, replacing the test-visible exception;
       `cmake/Dependencies.cmake`.
     - Modules section: the new naming rule, `internal/`, umbrellas owned by `Vulkyrie::Engine` (so engine code
       importing one is a build error), the renamed clusters, and a pointer to `docs/architecture.md`.
     - Conventions: `vulkyrie.core.types`, the `engine/core/vulkyrie_macros.hpp` path, `vulkan/internal/vulkan_macros.hpp`.
     - ECS, physics and renderer paths (`engine/ecs/`, `engine/physics/`, `engine/rhi/`, `engine/vulkan/`,
       `engine/open_gl/`, `engine/renderer/renderer_impl.cppm`); "chosen once at startup … by `CreateRenderer` in
       `application.cpp`".
   - **`docs/jobs/job_system.md` and `docs/renderer/frame_graph/frame_graph.md`:** relative links to the new
     paths. They're broken today: they assume the documents sit in `engine/include/…`.
   - **`benchmarks/README.md`:** the layout block (`jobs/` instead of `core/jobs/`), done in step 5.
   - **`.claude/plans/roadmap.md`:** its two links to `engine/include/core/jobs/README.md` and
     `engine/include/renderer/frame_graph/README.md`, broken since those files became `docs/jobs/job_system.md` and
     `docs/renderer/frame_graph/frame_graph.md`.
   - **`.claude/plans/vulkan-renderer-architecture.md`:** its 12 engine paths and the two `Renderer::Create`
     mentions. `CLAUDE.md` names it as the renderer's current state.
   - The completed plans (`cpp-modules-migration-plan.md`, the memory, job-system and physics plans,
     `vulkan-renderer-phase-0-bring-up.md`) stay as written: they record what was done at the time.
   - `.claude/commands/` needs nothing: `/format-check` already covers `*.cppm`, and `/test` and `/build` name
     targets and binaries that don't change.
   - Leave alone Raj's uncommitted files: `.vscode/settings.json` and `docs/renderer/next_steps.md` (which names
     no engine path).

   **Done (2026-12-21).**
   - `docs/architecture.md` has the ten sections, with the purpose as its opening paragraph. Its citations were each
     checked against the page they link: cmake-cxxmodules(7) and target_link_libraries(1) for CMake 4.3, the GNU ld
     options page, and [class.mfct]/1.
   - `CLAUDE.md` also drops `runtime` from the targets it says the repo builds: the folder exists, but the root
     `CMakeLists.txt` never adds it.
   - Every relative link in `docs/jobs/job_system.md`, `docs/renderer/frame_graph/frame_graph.md`, the renderer plan
     and the roadmap resolves. The exception is the roadmap's link to `frame-graph-performance-and-correctness-plan.md`,
     a file that was never in git.
   - `vulkan-renderer-architecture.md` got every file reference that names a current file, not only the 12 lines,
     since most of its paths are `.h` names from before the modules migration. Its analysis of that older code is
     left for Raj:
     - the bullet saying `Renderer::Create` gets a default-constructed `DeviceCreationInfo`, which `e179535` filled
       in, so it keeps the old name;
     - the forward-declared pipeline descriptors;
     - the two orphan headers, which no longer exist;
     - `vulkyrie_glfw_platform.cpp:346-347` and the `application.cpp` line numbers.
   - Two code comments named "the `engine` static library" and now name `vulkyrie_memory`
     (`memory/memory_scope.cppm`, `memory/global_new_delete.cpp`).
   - The `core.cppm` and `jobs.cppm` umbrella comments from step 3 said only tests import `log_formatting` and
     `job_queue`. The log sinks and `job_system.cpp` import them too, so the comments now say each is "public only
     so tests (and benchmarks) can import it".
   - `clang-format`, run one file at a time on the 357 C++ files the refactor touched, finds no new violation. Ten
     files fail with the same counts they had before step 1, and are left as they are:
     - `memory/allocators/{arena,free_list,stack}_allocator.cppm` and `memory/memory_scope.cppm`: one each;
     - `physics/components/fixed_joint_component_store.cppm` and `physics/systems/broad_phase_system.cpp`: one each;
     - `renderer/common/transient_registry.cppm`: six;
     - `renderer/frame_graph/frame_graph_core.cpp` and `renderer/frame_graph/resources/frame_graph_texture.cppm`:
       one each;
     - `rhi/formats.cpp`: 51.

---

## Verification

After step 6, once:

- Clean configure and build of `clang-all-debug`, `gcc-all-debug` and `clang-all-release` (`cmake --fresh`, as
  step 11 needed).
- **Tests:** the `tests` binary and `ctest --preset <preset>` on `clang-all-debug` and `gcc-all-debug`: 965 cases,
  18 771 assertions, all pass.
- `nm -C build/<preset>/tests/tests | grep 'operator new'` shows `T` on both compilers: the anchor still pulls in
  `global_new_delete.cpp`.
- `editor` and `sandbox` reach their main loop (they draw nothing yet). That exercises `CreateRenderer`, both
  factories, the input binding and static initialization across the new library order.
- The step 4 negative check, run again on the final tree.
- `nm -C` on every `libvulkyrie_*.a` except `libvulkyrie_main.a` finds no `main`.
- **Benchmarks:** `clang-benchmarks-release` against HEAD before step 1, built side by side in a worktree. Run both
  binaries alternately, 5 runs each, from paths of equal length (migration step 11: the path length alone moved
  job dispatch rows by up to 35%). The split doesn't change code generation (no LTO, and module boundaries already
  decided inlining), so any row more than 5% off is investigated. Known exceptions are the rows that move with code
  placement alone (frame graph compile, queue push + pop, `TryPop` drain): step 11 matched them to the baseline by
  padding.
- Clean and incremental `clang-all-debug` times against step 0, in the Results table.
- `clangd --check` on one moved file (e.g. `engine/jobs/job_system.cpp`) with Fedora's clangd 23.1.8: 0 errors.
- `clang-format --dry-run --Werror` on every touched `.cpp`/`.cppm`.

**Done (2026-12-21)**, on `a775e0d`.
- **Builds.** `clang-all-debug`, `gcc-all-debug` and `clang-all-release` configure fresh and build. `cmake --fresh`
  redoes only the configuration, and Ninja keeps every output that is still up to date (a fresh build ran 651 of
  1346 steps), so each clean build ran the `clean` target first. GCC prints 8 `-Wexpose-global-module-tu-local`
  warnings, all from glm's own module (`string_cast.inl`), whose build this plan doesn't change. Clang Release prints
  the known unused `-c` warnings from module scanning and 3 "'std' is a reserved name for a module".
- **Tests.** On `clang-all-debug` and `gcc-all-debug`, the `tests` binary passes 965 test cases (18 771 assertions)
  and CTest passes 965 of 965. The CTest command is `ctest --test-dir build/<preset>/tests`, not
  `ctest --preset <preset>`: `CMakePresets.json` defines no test presets, and `enable_testing()` is in
  `tests/CMakeLists.txt`, so CTest finds no tests from `build/<preset>`. `CLAUDE.md` gave the same
  `ctest --preset` command and now gives the `--test-dir` one.
- **`operator new`** is `T` in `tests` on both compilers.
- **`main`**: on all three presets, only `libvulkyrie_main.a` defines it.
- **Negative check**, on both compilers: Clang stops with "module 'vulkyrie.renderer.renderer' not found" and GCC
  with "unknown compiled module interface: no such module". Reverted, and both presets rebuilt.
- **Apps.** `editor` and `sandbox` each ran 5 s under `timeout` from their build folders and were still running when
  stopped, with no error or warning in their logs. The editor starts on OpenGL and the sandbox on Vulkan, so both
  factories ran.
- **clangd** 23.1.8, `--check` on `engine/jobs/job_system.cpp` with the root `compile_commands.json` (from
  `clang-all-debug`): no diagnostics. The check ends with "6 errors", and the pre-split tree (`c3b0198`; both trees
  on `clang-benchmarks-release` for this comparison) prints the same lines:
  - the six are clangd testing its own refactoring actions at every token (four `ExtractFunction`, two
    `DefineOutline`), not problems in the code;
  - it also logs "Failed to build module std": clangd looks up the compile command of
    `/usr/include/c++/16/bits/std.cc` from that file's folder and finds none;
  - pointed at the build's database with `--compile-commands-dir`, clangd builds `std` itself and then crashes with
    a segmentation fault in its module reader, on the pre-split tree too: a clangd bug outside this plan.

  `engine/physics/collision/shapes/aabb.cpp`, the file the migration checked, gives 0 errors, as it did then.
- **clang-format**: step 6's note.
- **Build times**: in Results, one run each, measured like step 0.
- **Benchmarks.** `clang-benchmarks-release` built from `a775e0d` and `c3b0198` in two worktrees at equal-length
  paths, run alternately, 5 runs each, compared by median. 10 of the 44 rows differ by more than 5%:
  - faster by 5.6–9.7%: the six frame graph scaling rows (compile only and full frame cycle, at 60, 80 and 100
    passes), which are the frame graph compile family that moves with code placement, and
    `ParallelForRange, grain 4096` (8.9%);
  - slower by 5.4–5.8%: `ParallelForRange, grain 256`, `Run + Wait, 1024 empty jobs` and
    `10000 items of SMALL_WORK - 15 workers`, which vary by 5.6–10.3% between runs of the same binary;
  - the code is the same: of the 319 object files both builds have, 315 have byte-identical code sections. The other
    four (`application.cpp`, `platform.cpp`, `inputs.cpp`, `vulkan_context.cpp`) hold no benchmarked code, nor do
    the files only one build has (the umbrella modules, the deleted `renderer.cpp`, and the two `constants` modules,
    which moved folders and so weren't paired). Every difference comes from code placement and run-to-run noise.
- **The Clang `benchmarks` binary linked the Vulkan backend** at `a775e0d`: 5.02 MB against 4.18 MB before the
  split, with 39 `VulkanContext` symbols against none. `tests` didn't link it, nor did any GCC build. How it got in:
  - in C++26 mode, libstdc++ 16 declares `std::exception`'s virtual functions inline
    (`/usr/include/c++/16/bits/exception.h:64-83`), so the class has no key function and Clang emits a weak copy of
    its type info in every file that can throw one. `vulkan_context.cpp` gets one through `std::optional`'s
    `bad_optional_access`; GCC's object only references it.
  - Catch2's `catch_run_for_at_least.cpp.o` references that type info.
  - GNU ld includes an archive member that defines a symbol still undefined when it scans the archive
    ([ld, `-l`](https://sourceware.org/binutils/docs/ld/Options.html#index-archive-files_002c-from-cmd-line)).
    `libvulkyrie_vulkan.a` is the first archive after `libCatch2.a` with such a member, ahead of
    `libvulkyrie_memory.a`. The linker map shows `vulkan_context.cpp.o` pulled in by `catch_run_for_at_least.cpp.o`
    for `typeinfo for std::exception`, and it brings the rest of the Vulkan library, volk and VMA.
  - Fix, approved by Raj: `benchmarks` links the seven libraries it imports (`Core`, `Memory`, `Jobs`, `ECS`, `RHI`,
    `Renderer`, `Physics`) instead of `Vulkyrie::Engine`, with a comment on why. On the four presets that build it
    (`clang-benchmarks-release`, `clang-all-release`, `clang-all-debug`, `gcc-all-debug`), the binary has no Vulkan
    code and `operator new` stays `T`. The `clang-benchmarks-release` binary is 2.09 MB, with no OpenAL or fmt code
    either (the pre-split binary carried 306 OpenAL and 153 fmt functions), and all 13 benchmark cases run. Tests and
    CTest pass again on both compilers, 965 of 965. `tests` imports the `vulkyrie` umbrella, so it keeps
    `Vulkyrie::Engine`.

---

## Risks

- **Static initialization order across libraries.** The link order changes, and with it the order in which plain
  files' globals initialize. Module units are ordered by their imports ([basic.start.dynamic]), and the
  `operator new` path uses `constinit` state. The apps reaching their main loop and the full test run are the
  check.
- **A wrong-direction import found during step 4** means the code is in the wrong library. The fix is a design
  change (move code down, or invert the dependency), not an extra link. It goes to Raj, not into the build files.
- **GCC 16 across many module targets.** `glm_module` already shows GCC importing modules across targets. The
  GCC bugs in the migration plan's Open risks don't depend on which target a module is in.
- **Build time** gains one scan and one collate step per library, and three modules newly compile twice:
  `renderer_impl` and the two factory modules. Step 4 and Verification measure it.
- **The CMake ID for `import std;`** is unchanged by this plan; a CMake upgrade still needs it updated.

## Results

| Measure | Before (step 0) | After |
|---|---|---|
| Clean `clang-all-debug` build | 21.9 s (1172 steps) | 22.5 s (1346 steps) |
| Incremental (touch `rigid_body.cppm`) | 9.0 s (103 steps) | 9.3 s (104 steps) |
| Incremental (touch `logger.cppm`) | 15.2 s (381 steps) | 16.0 s (398 steps) |
| Engine synthetic targets | 1 (`engine@synth_…`) | 15 (one per library with modules, plus `vulkyrie_engine`) |
| Tests (`clang-all-debug`, `gcc-all-debug`) | 965 cases, 18 771 assertions | 965 cases, 18 771 assertions |
| Engine `operator new` in `tests` | `T` | `T` |
| `benchmarks` binary (`clang-benchmarks-release`) | 4.18 MB | 2.09 MB (5.02 MB before the link fix in Verification) |
