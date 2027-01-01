# Engine architecture

How the engine is divided into libraries, the rules that keep that division sound, and where each kind of code goes.
This document covers structure only. The job system, the frame graph and the profiler describe their behavior in their
own documents: [`jobs/job_system.md`](jobs/job_system.md),
[`renderer/frame_graph/frame_graph.md`](renderer/frame_graph/frame_graph.md) and [`core/profiler.md`](core/profiler.md).

## Libraries

Each folder under `engine/` builds one static library, `vulkyrie_<folder>`, which other targets name by the alias in
the table. Everything links statically. A library lists every engine library it imports. Every library also links
`Vulkyrie::Core` PUBLIC, which carries the global compile definitions ([Third-party code](#third-party-code)).

| Folder          | Alias                   | Holds                                                                                                                             | PUBLIC deps                                                               | PRIVATE deps              | Third-party                                        |
| --------------- | ----------------------- | --------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------- | ------------------------- | -------------------------------------------------- |
| `core/`         | `Vulkyrie::Core`        | The vocabulary types (`vulkyrie.core.types`), `vulkyrie_macros.hpp`, logging, profiling, utilities, the engine version            | —                                                                         | —                         | `Threads::Threads`, `glm_module` (both PUBLIC)     |
| `memory/`       | `Vulkyrie::Memory`      | Allocators, memory tags and scopes, allocation tracking, the global `operator new`/`delete` replacements                          | Core                                                                      | —                         | —                                                  |
| `jobs/`         | `Vulkyrie::Jobs`        | The job system: work-stealing workers, job dependencies, `ParallelFor`                                                            | Core, Memory                                                              | —                         | —                                                  |
| `ecs/`          | `Vulkyrie::ECS`         | `Entity` and `EntityManager`                                                                                                      | Core                                                                      | —                         | —                                                  |
| `platform/`     | `Vulkyrie::Platform`    | The window, OS events, input polling                                                                                              | Core                                                                      | —                         | `vulkyrie_glfw`                                    |
| `rhi/`          | `Vulkyrie::RHI`         | Backend-neutral rendering types (handles, formats, resources, pipelines, attachments, barriers) and the `RendererBackend` concept | Core                                                                      | —                         | —                                                  |
| `renderer/`     | `Vulkyrie::Renderer`    | `Renderer`, `RendererImpl<B>`, `Device<B>` with its caches and pools, the frame graph and its passes, shader library, materials   | Core, Memory, Jobs, RHI                                                   | —                         | stb, `unofficial::spirv-reflect`, `assimp::assimp` |
| `vulkan/`       | `Vulkyrie::Vulkan`      | The Vulkan backend and its factory, `CreateVulkanRenderer`                                                                        | Core, RHI, Renderer                                                       | Memory                    | `vulkyrie_vulkan_sdk`, `vulkyrie_glfw`             |
| `physics/`      | `Vulkyrie::Physics`     | `PhysicsWorld`: collision detection, islands, constraint solvers, integration                                                     | Core, ECS                                                                 | Memory                    | —                                                  |
| `audio/`        | `Vulkyrie::Audio`       | Audio clips and sources, the audio system                                                                                         | Core                                                                      | Memory                    | `OpenAL::OpenAL`                                   |
| `networking/`   | `Vulkyrie::Networking`  | Client and server                                                                                                                 | Core                                                                      | —                         | —                                                  |
| `scene/`        | `Vulkyrie::Scene`       | The camera                                                                                                                        | Core, Platform                                                            | —                         | —                                                  |
| `application/`  | `Vulkyrie::Application` | `Engine`, `Application`, layers and the layer stack, command line arguments, the choice of renderer backend                       | Core, Platform, Renderer                                                  | Jobs, RHI, Vulkan         | —                                                  |
| `main/`         | `Vulkyrie::Main`        | The program's `main`                                                                                                              | Core                                                                      | Memory, Jobs, Application | —                                                  |
| `engine/*.cppm` | `Vulkyrie::Engine`      | The umbrella modules                                                                                                              | The twelve libraries the umbrellas re-export: all but `vulkan` and `main` | —                         | —                                                  |

Third-party libraries are linked PRIVATE unless marked. stb is an include folder, not a target.

The graph leaves out edges that other edges imply (`renderer` → `core`, `application` → `renderer`, …):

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
    physics --> ecs
    physics --> memory
    audio --> memory
    networking --> core
    scene --> platform
    application --> platform
    application --> vulkan
    main --> application
```

## Dependency rules

- **The graph has no cycles, and a library imports only what it lists.** List every engine library whose modules
  the library's files import, even one that another dependency already brings in. The dependency is PUBLIC when a
  public `.cppm` imports it, and PRIVATE when only `.cpp` files and private `.cppm` files do.
- **CMake enforces the direction.** A target's build learns only the modules of the targets it links and of
  everything those link, PRIVATE dependencies included: its collate step depends on "the collate results of any
  dependent targets which provide C++ modules"
  ([cmake-cxxmodules(7), Generate](https://cmake.org/cmake/help/v4.5/manual/cmake-cxxmodules.7.html#generate)). An
  import from any other library fails the build, because the compiler can't find the module. The listing rule above
  is not checked: a module that arrives through another library's dependency compiles, so review catches it.
- **To add a dependency,** add the library to `PUBLIC_DEPS` or `PRIVATE_DEPS` in `engine/<lib>/CMakeLists.txt`, and
  update the table and graph above. Add it only if the graph stays acyclic and keeps its layering: platform code
  doesn't depend on the renderer, the renderer doesn't depend on a backend.
- **When the graph forbids a dependency, the code is in the wrong place.** Move it down to a library both sides can
  use, or invert the dependency so the higher library hands the lower one what it needs:
  - the platform gives the input functions their window through `BindInputWindow`
    (`platform/input/input_window.cppm`), so input never asks the application for it;
  - each backend exports its own factory, and `Engine` chooses between them, so the renderer never depends
    on a backend ([The renderer seam](#the-renderer-seam)).

  Never link a library the graph forbids, and never declare a function `extern "C++"` to reach code in a library you
  don't link: the link then works only by accident of library order, and CMake can't see the dependency.

## Folders and module names

- **A module is named after its path under `engine/`:** `vulkyrie.`, then the path with `/` as `.` and no extension.
  `engine/jobs/job_system.cppm` is `vulkyrie.jobs.job_system`. The one exception is `engine/vulkyrie.cppm`, which is
  `vulkyrie`.
- **An interface sits next to its implementation:** `jobs/job_system.cppm` declares the module, and
  `jobs/job_system.cpp` implements it (`module vulkyrie.jobs.job_system;`). A `.cpp` with no `.cppm` of the same name
  implements the module its first lines name, or is a plain file: `main/main.cpp`,
  `memory/global_new_delete.cpp`, `renderer/stb_image.cpp` and `vulkan/vulkan_memory_allocator_impl.cpp`.
- **`:internal.` in a file's `export module` line makes it private.** The file stays in the folder it
  belongs to and is a partition of the module that uses it: `jobs/job_queue.cppm` declares
  `export module vulkyrie.jobs.job_system:internal.job_queue;`. It exports nothing else, so only that module can use its
  names, and C++ has no syntax for importing another module's partition.
  - The module's main file lists every private partition (`export import :internal.job_queue;`), because C++ requires it
    for a partition declared with `export module` ([[module.unit]/3](https://eel.is/c++draft/module.unit#3)). That
    exposes nothing.
  - A `.cppm` of the module writes `import :internal.job_queue;` to use one. A `.cpp` needs no import: it sees
    everything the main file lists.
  - A helper that only its own public file and that file's `.cpp` use can stay in the public file, in a namespace block
    with no `export`, as in `memory/memory_scope.cppm`. Code that anything else uses, or that is tested directly, gets
    its own private file.
  - A public class doesn't return a private type from a public method. Apps couldn't name the type, but could still use
    it through `auto`.
  - Modules that share private code have to be one module. The exception is a private header, only for code that `.cpp`
    files of different modules share: `memory/allocators/allocation_block.hpp` serves `heap_allocator.cpp` and
    `global_new_delete.cpp`. No `.cppm` includes one, and no include path that apps get may reach it.
  - Tests and benchmarks of private code are ordinary files of their own projects that join the module
    (`module vulkyrie.jobs.job_system;`).
  - Everything in the Vulkan library except its factory is private, so the whole library is one module,
    `vulkyrie.vulkan.vulkan_renderer`.
- **Umbrella modules sit in `engine/`, next to their folder:** `engine/physics.cppm` is `vulkyrie.physics`, and
  `engine/vulkyrie.cppm` re-exports the twelve umbrellas. Each lists every public module of its library by hand,
  except `renderer/renderer_impl.cppm`, which only the backends import. The umbrellas
  belong to `Vulkyrie::Engine`, which no engine library links, so engine code that imports one fails to build:
  engine code imports the specific modules it uses, and apps and tests import umbrellas. `vulkan`
  has none, because apps never use a backend directly, and `main` has no modules.
- **Clusters.** Files whose classes forward-declare each other share one module as partitions
  (`export module X:part;`, imported as `import :part;`), and the cluster's primary interface re-exports every
  partition. Modules that share private code are clusters too. A partition is named after its path below the cluster's
  folder: `vulkyrie.physics.world:body.rigid_body` is `physics/body/rigid_body.cppm`.

  | Cluster                                                               | Public partitions                                                                                                                                                                                                               |
  | --------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
  | `vulkyrie.physics.world` (`physics/world.cppm`)                       | `physics_world`, `body.body`, `body.rigid_body`, `collision.collider`, `constraint.joint`, `constraint.ball_and_socket_joint`, `constraint.fixed_joint`, `constraint.hinge_joint`, `constraint.slider_joint`, `physics_context` |
  | `vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms` | `capsule_vs_convex_polyhedron_algorithm`, `convex_polyhedron_vs_convex_polyhedron_algorithm`, `sphere_vs_convex_polyhedron_algorithm`                                                                                           |
  | `vulkyrie.platform.platform`                                          | `input.inputs`                                                                                                                                                                                                                  |
  | `vulkyrie.application.application`                                    | `engine`, `layer`, `layer_stack`                                                                                                                                                                                                |
  | `vulkyrie.renderer.frame_graph.frame_graph`                           | `frame_graph_concepts`, `frame_graph_context`, `frame_graph_resources`, `pass_node`, `resource_entry`, `resource_node`                                                                                                          |
  | `vulkyrie.core.logger`                                                | `log_sink`                                                                                                                                                                                                                      |

- **Each render pass has its own file in `renderer/passes/`.** The file contains one function, such as `AddTrianglePass`,
  which adds the pass to the frame graph. These files are private partitions, because only `RendererImpl<B>` adds passes.
  The name of a private partition also follows its path, so the triangle pass is
  `vulkyrie.renderer.renderer_impl:internal.passes.triangle_pass`.
- **Apps, tests and benchmarks** name their modules `<target>.<path under the target's src/>`, such as
  `tests.jobs.jobs_test_support`. Their folders under `src/` follow the engine's library folders:
  `tests/src/jobs/`, `tests/src/physics/`, `benchmarks/src/renderer/`. Modules that both tests and benchmarks import, such
  as `tests.support.mock_backend`, are in `tests/support/`: a library that both link, so each is built once.

## Third-party code

- **Each library links its third-party libraries PRIVATE.** A static library still passes its PRIVATE dependencies
  on to the executables that link it, as link dependencies without their include folders or definitions
  ([target_link_libraries(1), Linking Object Libraries](https://cmake.org/cmake/help/v4.5/command/target_link_libraries.html#linking-object-libraries)).
- **Only implementation files and private `.cppm` files include third-party headers.** That keeps Vulkan, GLFW and
  OpenAL types out of every public module, so no library outside `vulkan`, `platform` and `audio` sees them.
- **Wrapper targets** in `cmake/Dependencies.cmake` pair a library with the definition every file that includes it
  needs. Link the wrapper, never the library underneath:
  - `vulkyrie_glfw`: `glfw` with `GLFW_INCLUDE_NONE`, so `<GLFW/glfw3.h>` includes no graphics API header ahead of
    volk;
  - `vulkyrie_vulkan_sdk`: volk and VMA with `VK_NO_PROTOTYPES`, because volk loads every Vulkan function at run
    time.
- **glm comes from `Vulkyrie::Core`,** which links `glm_module` PUBLIC because core's public modules import glm.
  Write `import glm;` and never include a glm header: a file that includes glm while importing a module that also
  does merges the two copies, which costs 15–30 s per file.
- **The global definitions** are PUBLIC on `Vulkyrie::Core`, so every engine file and every consumer compiles with
  the same set: `VE_EXPORTS`, `VE_DEBUG` (Debug builds), `VE_LOG_LEVEL` and `VE_PROFILING`, plus
  `/Zc:preprocessor /EHsc` on MSVC. They must stay global: they change code in public modules, so all files have to agree
  on them.
- **A compiler option that every file needs goes on `glm_module`,** PUBLIC, and reaches the rest through core, as
  `-fno-assume-sane-operators-new-delete` does on GCC. If only core had it, CMake would compile glm's module once more
  for core, with the engine's warnings, which glm doesn't pass.

## The renderer seam

`Renderer` (`renderer/renderer.cppm`) is the engine's only virtual dispatch boundary. Below it, everything is a
template over a backend trait struct, checked by the `RendererBackend` concept (`rhi/backend_concepts.cppm`).

| Library       | Its part                                                                                                                   |
| ------------- | -------------------------------------------------------------------------------------------------------------------------- |
| `application` | `CreateRenderer`, in `engine.cpp`, calls the factory that matches the `GraphicsAPI` setting.                               |
| `vulkan`      | The trait struct `VulkanBackend` and the backend types, all private. The library's one public module declares its factory. |
| `renderer`    | `Renderer`, `RendererImpl<B>`, `Device<B>`, `FrameGraph<B>` and its passes.                                                |
| `rhi`         | The types every layer above shares, and the `RendererBackend` concept.                                                     |

- `RendererImpl<B>` lives in `renderer/renderer_impl.cppm`, a public module so the backends can import it, and
  outside the renderer umbrella. Each backend instantiates it in its factory's file
  (`template class RendererImpl<VulkanBackend>;` in `vulkan/vulkan_renderer.cpp`), next to the `static_assert`s that
  its trait struct satisfies the concepts. The same file instantiates the templates below it, such as `Device<B>`,
  because `RendererImpl` alone compiles only the functions of theirs that something calls.
- `engine.cpp` is the only file that knows every backend. A new backend needs its own library with a factory
  module, a `GraphicsAPI` value (`core/graphics_api.cppm`), a case in `CreateRenderer`, and a PRIVATE link from
  `Vulkyrie::Application`.

## Program entry and static linking

- **`Vulkyrie::Main`** (`main/main.cpp`) defines `main`, which starts the logger, the memory system and the job system,
  and calls `Engine::Run(arguments)`. The editor and the sandbox link it.
- **`Engine` runs the program, and `Application` is the program that runs on it.** `Engine`
  (`application/engine.cppm`) owns the window, the renderer, the main loop and the application. It exists only while
  `Engine::Run` runs. An app derives from `Application` (`application/application.cppm`), which holds its layers.
  The class `Engine` is not the CMake target `Vulkyrie::Engine`, which holds the umbrella modules.
- **Each app defines `DescribeApplication(commandLineArgs)`,** which returns its settings and a function that creates
  its `Application`. The settings must exist before the window, and the application after the renderer, so the engine
  gets them separately. An app's constructor, and those of its layers, can therefore use the whole engine.
  `application/application.cppm` declares the function `export extern "C++"`: that attaches the declaration to the
  global module, so the app's definition, which is outside the engine's modules, has the same symbol name.
- **Command line arguments** are written `--name=value`. `Engine::Run` puts them into a `CommandLineArgs`
  (`application/command_line_args.cppm`), and whoever knows an argument takes it out: first the app, in
  `DescribeApplication`, then the engine (`application/engine_arguments.cppm`). If any is left, it is unknown or has a
  wrong value, and the program ends before a window opens. Arguments can come from strangers, such as a web page with
  a link that starts the game, so the engine's own never name a library, a program or a file, and an app checks the
  values it takes.
- **Tests and benchmarks don't link `Vulkyrie::Main`.** The tests have their own `main` (`tests/src/main.cpp`), which
  adds `--device` and `--update-golden` to Catch2's options. They also define `DescribeApplication`, in
  `tests/src/application/engine_tests.cpp`, to run test applications on the engine. The benchmarks' `main` comes from
  `Catch2::Catch2WithMain`. Catch2 listeners start and stop the job system (`tests/src/jobs/jobs_test_listener.cpp`,
  `benchmarks/src/support/benchmark_listener.cpp`). The CLI, `vulky`, has its own `main`.
- **The `operator new` anchor.** `memory/global_new_delete.cpp` replaces the global `operator new` and
  `operator delete`, which no code calls by name. The linker takes an object file from a static library only when it
  defines a symbol that is still undefined
  ([GNU ld, `-l`](https://sourceware.org/binutils/docs/ld/Options.html#index-archive-files_002c-from-cmd-line)), so
  `memory/memory_scope.cppm` creates that need. Its module initializer, which every importer runs, calls
  `detail::ForceLinkGlobalNewDelete()`, defined in `global_new_delete.cpp`. Keep both files in `vulkyrie_memory`:
  the linker searches each library once, in link-line order, so a library placed before `vulkyrie_memory` couldn't
  resolve the reference
  ([GNU ld, `--start-group`](https://sourceware.org/binutils/docs/ld/Options.html#index-_002d_0028)).
  `nm -C <executable> | grep 'operator new'` shows `T` when the replacements are linked.

## Startup order

`main` brings the engine up and down in this order (`main/main.cpp`):

1. `Logger::InitializeLogger` starts the console logger.
2. `MemorySystem::Initialize` sets up memory reporting. Allocations are attributed to their tags before this, from
   static storage.
3. `JobSystem::Initialize` starts the workers. It comes after the memory system so the job pools are tracked.
4. `Engine::Run(arguments)` runs the app.
5. `JobSystem::Shutdown` joins the workers before the memory report, so no counter is read mid-flight.
6. `MemorySystem::Shutdown` prints the per-subsystem memory report.

If step 1 or 3 fails, `main` returns its status code. Otherwise it returns that of `Engine::Run`, after steps 5 and 6.

`Engine::Run` (`application/engine.cpp`) does this:

1. `DescribeApplication(commandLineArgs)` returns the app's settings, and the engine's own arguments override them. If
   an argument is left, it returns `StatusCode::InvalidCommandLineArgs`.
2. It opens the window and starts the renderer. If either fails, it returns why.
3. It creates the application. If that gives null, it returns `StatusCode::InvalidApplication`.
4. It draws frames until something calls `Engine::Stop`, and returns what that was given. If the GPU is lost, that is
   `StatusCode::GraphicsDeviceLost`.
5. However it ends, it destroys the layers, the application, the renderer and the window, in this order, so each can
   use what comes after it. Every attached layer gets `OnDetached` first, which is where it saves its work.

## Checklists

**Adding a module**

1. Create `engine/<lib>/<path>.cppm` declaring `export module vulkyrie.<lib>.<path, with dots>;`. If no other library
   or client needs it, make it private: declare `export module <module that uses it>:internal.<path below that module's
folder, with dots>;`, export nothing else, and add `export import :internal.<…>;` to that module's main file.
2. Implement it in a `.cpp` beside it (`module <module name>;`), or in the `.cppm` itself.
3. In the global module fragment (`module;` before `export module`), include `vulkyrie_macros.hpp` if the file uses a
   macro, and every third-party header it uses. Import `std`, `glm` and each module whose names it uses.
4. If it's public, add it to the umbrella `engine/<lib>.cppm`.
5. No CMake edit: every library globs its files with `CONFIGURE_DEPENDS`, so the next build picks the file up.

**Adding a library**

1. Create `engine/<lib>/CMakeLists.txt` with one call to
   `vulkyrie_add_library(<lib> ALIAS <Name> PUBLIC_DEPS … PRIVATE_DEPS …)` (`cmake/VulkyrieLibrary.cmake`).
2. Add `add_subdirectory(<lib>)` to `engine/CMakeLists.txt`, after every library it depends on.
3. If apps use it directly: add the umbrella `engine/<lib>.cppm`, link the library from `Vulkyrie::Engine` in
   `engine/CMakeLists.txt`, and re-export the umbrella from `engine/vulkyrie.cppm`.
4. Add it to the table and graph in this document.

**Adding a shader**

1. Create `engine/renderer/shaders/<name>.slang`. No CMake edit: the build compiles it, with all its entry points, to
   `assets/shaders/<name>.spv` beside each app and the tests (`cmake/Shaders.cmake`). An app loads them from there unless it sets
   `DirectorySettings::ShaderDirectory`.
2. Put code that several shaders import in a subfolder. Those files aren't compiled on their own.
3. To step through a shader, configure with `-DVULKYRIE_UNOPTIMIZED_SHADERS=ON`. Shaders are optimized in Debug too.

**Adding a third-party dependency**

1. Add it to `vcpkg.json`, and its `find_package` to `cmake/Dependencies.cmake`.
2. If every file that includes it needs a definition, add a wrapper target next to `vulkyrie_glfw`.
3. Link it PRIVATE from the library whose files include it.
4. Include its headers only in implementation files and private `.cppm` files.

## Build cost

- **Each module compiles once.** An importing target reuses the library's own compiled interfaces (BMIs) when the
  two have the same compile options, ignoring warnings, definitions and include paths, and the same C++ standard
  settings; otherwise CMake builds a second copy of every module it imports, in a synthetic target with the
  importer's options ([cmake-cxxmodules(7), Generate](https://cmake.org/cmake/help/v4.5/manual/cmake-cxxmodules.7.html#generate),
  and `GetTargetForCxxModules` in CMake's `cmGeneratorTarget.cxx`). Every target here matches, so the only synthetic
  target is `@cmake_cxx_std@synth_0`, which builds `std` once: CMake treats the standard library as an imported
  target, and imported modules are built only in synthetic targets. A non-warning `target_compile_options` on one
  target brings the copies back for everything it imports.
- **Editing a `.cppm` recompiles every file that imports its module,** private or not, so put code that changes often in a
  `.cpp`.
- **Each library adds a scan and a collate step** to the build.
- **Never include a glm header** ([Third-party code](#third-party-code)).
- **Mark hot functions that other files call `VE_INLINE`.** A member function defined in its class is implicitly
  inline only when attached to the global module ([[class.mfct]/1](https://eel.is/c++draft/class.mfct#1)), so in a
  module it isn't inlined into other files unless marked. The Release benchmarks decide which functions need it.
