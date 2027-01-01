# The architecture of the engine

The engine consists of several libraries. This document explains what each library contains, which library may use
which, where new code belongs, and how a program starts. The end contains step-by-step lists for common tasks, such as
adding a library.

Some parts of the engine have a document of their own:

- [The job system](jobs/job_system.md) explains how work is spread over the cores of the processor.
- [The frame graph](renderer/frame_graph/frame_graph.md) explains how a frame is drawn.
- [The profiler](core/profiler.md) explains how to measure the time that your code takes.

## Contents

- [The libraries](#the-libraries)
- [Which library may use which](#which-library-may-use-which)
- [Modules and their names](#modules-and-their-names)
- [Libraries from other projects](#libraries-from-other-projects)
- [The renderer and the graphics API](#the-renderer-and-the-graphics-api)
- [How a program starts and ends](#how-a-program-starts-and-ends)
- [Step-by-step lists](#step-by-step-lists)
- [Keeping the build fast](#keeping-the-build-fast)

## The libraries

Each folder in `engine/` is one static library. In CMake, its name is `Vulkyrie::` followed by the name of the folder
with capital letters, such as `Vulkyrie::Memory`. The libraries `ecs` and `rhi` are called `Vulkyrie::ECS` and
`Vulkyrie::RHI`.

The last two columns say which engine libraries a library uses. A public dependency is visible to everyone who uses the
library, because its modules appear in the public part. A private dependency is only used inside. Every library also
uses `core`, so the table leaves it out.

| Folder | What it contains | Public dependencies | Private dependencies |
| --- | --- | --- | --- |
| `core` | The basic types such as `u32`, the macros, logging, the profiler and small helper functions | | |
| `memory` | The allocators, and the system that counts how much memory each part of the engine uses. It replaces `operator new` in the whole program | | |
| `jobs` | The job system, which runs work on several threads | `memory` | |
| `ecs` | The entities and the class that creates and destroys them | | |
| `platform` | The window, its events, and the state of keyboard and mouse | | |
| `rhi` | The types that describe graphics work without naming a graphics API, such as texture formats and barriers | | |
| `renderer` | The renderer, the frame graph with its passes, the shaders and the materials | `memory`, `jobs`, `rhi` | |
| `vulkan` | The implementation of the renderer's graphics work with Vulkan | `rhi`, `renderer` | `memory` |
| `physics` | The physics engine for rigid bodies | `ecs` | `memory` |
| `audio` | Sounds and the system that plays them | | `memory` |
| `networking` | A client and a server | | |
| `scene` | The camera | `platform` | |
| `application` | The engine's main loop, the base class of an app, its layers, and the command line arguments | `platform`, `renderer` | `jobs`, `rhi`, `vulkan` |
| `main` | The `main` function of every app | | `memory`, `jobs`, `application` |

There is one more library, `Vulkyrie::Engine`. It contains the modules that apps import, such as `vulkyrie` and
`vulkyrie.physics`. Each of them exports all public modules of one library, or of all of them.

This picture shows the same dependencies. An arrow points from a library to one that it uses. Arrows that follow from
others are left out. For example, `renderer` uses `core` too, but there is already a path through `rhi`.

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

## Which library may use which

**There are no circular dependencies.** The arrows in the picture must not form a circle. Some directions are also
excluded on purpose: the platform code doesn't know the renderer, and the renderer doesn't know Vulkan.

**A library lists every engine library that it imports.** The list is in the library's `CMakeLists.txt`. If a public
module of the library imports the other library, it belongs in `PUBLIC_DEPS`. Otherwise, it belongs in `PRIVATE_DEPS`.

**CMake only finds some of the mistakes.** If nothing connects the two libraries, the import fails to compile. If
another library in the list already uses the missing one, the import compiles without a message. You have to look for
that yourself.

**If a library isn't allowed to use the code that it needs, the code is in the wrong place.** There are two ways out.
You can move the code into a library that both may use. Or the upper library can hand over what the lower one needs. For
example, the functions for keyboard and mouse need the window, but they can't ask the application for it. So the
platform gives it to them when it creates the window.

## Modules and their names

A module is named after its file. `engine/jobs/job_system.cppm` contains the module `vulkyrie.jobs.job_system`. The code
that implements it is in `job_system.cpp`, in the same folder.

### Public and private modules

A module is private if its name contains `:internal.`, as in this line of `engine/jobs/job_queue.cppm`:

```cpp
export module vulkyrie.jobs.job_system:internal.job_queue;
```

The queue is a partition of the module `vulkyrie.jobs.job_system`, and only that module can use it. Apps and other
libraries have no way to import it. A private file stays in the same folder as the code that uses it, and it exports
nothing.

- The main file of the module has to list each private partition, as in `export import :internal.job_queue;`. C++
  requires this. It doesn't make the partition visible from outside.
- A test of private code joins the module with `module vulkyrie.jobs.job_system;`. It then sees everything inside.
- A public class must not return a private type. Apps couldn't write the name of the type, but they could still use it
  through `auto`.
- All private code that belongs together is in the same module. That is why the whole Vulkan library is a single module.
  Only the function that creates its renderer is public.

Each render pass is a private file in `engine/renderer/passes/`. The file contains one function, such as
`AddTrianglePass`, which adds the pass to the frame graph.

### Modules that consist of several files

Sometimes, several classes need to know each other, such as a physics body and the world that it is in. C++ only allows
this inside one module. Their files are then public partitions of the same module, and the main file of the module
exports them all. If you import the module, you get all of its classes. A partition is named after its path below the
folder of the main file. So `physics/body/rigid_body.cppm` is the partition `body.rigid_body` of
`vulkyrie.physics.world`.

| Module | Main file | What its partitions contain |
| --- | --- | --- |
| `vulkyrie.physics.world` | `physics/world.cppm` | The physics world, the bodies, the colliders and the joints |
| `vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms` | `physics/collision/narrowphase/convex_polyhedron_algorithms.cppm` | The collision tests for shapes with flat faces |
| `vulkyrie.platform.platform` | `platform/platform.cppm` | The platform and the input functions |
| `vulkyrie.application.application` | `application/application.cppm` | The application, the engine, and the layers |
| `vulkyrie.renderer.frame_graph.frame_graph` | `renderer/frame_graph/frame_graph.cppm` | The frame graph, its passes and its resources |
| `vulkyrie.core.logger` | `core/logger.cppm` | The logger, and the base class for the places that it writes to |

### The modules that apps import

An app doesn't have to import each module of the engine separately. `import vulkyrie.physics;` gives it the whole
physics library, and `import vulkyrie;` gives it everything. These modules are in `engine/`, next to the folders. Each
one lists the public modules of its library by hand, so a new public module has to be added there.

The engine itself doesn't use them. Engine code imports exactly the modules that it needs.

Two libraries have no such module. Apps never use `vulkan` directly, and `main` contains no modules. One public module
is also missing on purpose: `vulkyrie.renderer.renderer_impl` is only public because the Vulkan library needs it.

### Apps, tests and benchmarks

Modules outside the engine start with the name of their program, such as `sandbox.frame_times_layer` or
`tests.jobs.jobs_test_support`. The folders in `tests/src/` and `benchmarks/src/` have the same names as the libraries
that they test. Code that both tests and benchmarks need is in the library `tests/support/`.

## Libraries from other projects

| Library | Used by | What it is for |
| --- | --- | --- |
| glm | every library, through `core` | Vectors and matrices |
| GLFW | `platform`, `vulkan` | The window and its events |
| volk, Vulkan Memory Allocator | `vulkan` | Loading the functions of Vulkan, and managing the memory of the GPU |
| SPIRV-Reflect | `renderer` | Reading which inputs a shader needs |
| stb | `renderer`, tests | Loading and saving images |
| Assimp | `renderer` | Loading models. It is linked, but no code uses it yet |
| OpenAL | `audio` | Playing sounds |
| Dear ImGui | the editor, the sandbox | Drawing menus and tools. It is linked, but no code uses it yet |
| Slang | the build | Compiling the shaders |
| Catch2 | tests and benchmarks | Running the tests |

- **Include the headers of such a library only in `.cpp` files and private modules.** The rest of the engine then
  doesn't depend on them, and can't use their types by accident.
- **Use `import glm;` and never include a header of glm.** If a file does both, the compiler has to merge two copies of
  glm. This costs 15 to 30 seconds per file.
- **Link `vulkyrie_glfw` instead of `glfw`, and `vulkyrie_vulkan_sdk` instead of volk.** These two targets are in
  `cmake/Dependencies.cmake`. They set a macro that every file has to define in the same way before it includes the
  header.

The macros `VE_DEBUG`, `VE_LOG_LEVEL` and `VE_PROFILING` are set for the whole engine at once, in
`engine/core/CMakeLists.txt`. They must have the same value in every file, because they change what the public modules
contain.

## The renderer and the graphics API

An app only sees the class `Renderer`. It has virtual functions, so the app doesn't know which graphics API is behind
it. Below that class, nothing is virtual. All classes of the renderer are templates, and their parameter `B` says which
graphics API they use. For Vulkan, this is `VulkanBackend`.

| Library | Its part |
| --- | --- |
| `application` | The function `CreateRenderer` in `engine.cpp` creates the renderer for the graphics API that the settings name. |
| `vulkan` | `VulkanBackend` lists the Vulkan versions of everything that the renderer needs, such as its image and its command list. |
| `renderer` | `RendererImpl<B>` draws the frame. It works with every graphics API. |
| `rhi` | The concept `RendererBackend` says what a graphics API has to provide. |

To add another graphics API, create a library for it with a class like `VulkanBackend`. Then add a case to
`CreateRenderer`, and link the library in `engine/application/CMakeLists.txt`. Nothing else in the engine has to change.

Each such library also compiles the renderer for its graphics API, in the file that creates it. For Vulkan, this is
`engine/vulkan/vulkan_renderer.cpp`. The line `template class Device<VulkanBackend>;` compiles all functions of
`Device`. Without it, a mistake in a function that nobody calls yet would stay hidden. Add such a line for each new
template class of the renderer.

## How a program starts and ends

An app links two libraries. `Vulkyrie::Engine` gives it the engine's modules, and `Vulkyrie::Main` gives it a `main`
function. The app itself only defines the function `DescribeApplication`. It returns the settings of the app and a
function that creates its `Application`.

The `main` function in `engine/main/main.cpp` does these steps:

1. It starts the logger.
2. It starts the memory system. This comes before the job system, so that the memory of the jobs is counted too.
3. It starts the job system.
4. It calls `Engine::Run`, which runs the app until it ends.
5. It stops the job system. No thread uses memory anymore after this, so that the numbers of the next step are correct.
6. It stops the memory system, which prints how much memory each part of the engine has used.

If step 1 or step 3 fails, the program ends with the reason as its exit code. Otherwise, the exit code is the result of
`Engine::Run`.

`Engine::Run` does these steps:

1. It calls `DescribeApplication` to get the settings of the app.
2. It applies the command line arguments that belong to the engine. They replace settings of the app.
3. It opens the window and starts the renderer.
4. It creates the app. The constructor of the app can therefore already use the whole engine.
5. It draws frames until something calls `Engine::Stop`, or until the GPU stops responding.
6. It destroys the layers, then the app, then the renderer, and finally the window. Each of them can still use the ones
   that are destroyed later. Every layer first gets a call of `OnDetached`, where it can save its work.

If one of the first four steps fails, `Engine::Run` returns the reason.

The class `Engine` and the CMake library `Vulkyrie::Engine` have the same name, but they are different things. The class
is in the library `application`.

### Command line arguments

Arguments have the form `--name=value`. The app takes its own arguments in `DescribeApplication`, and the engine takes
its arguments after that. If one is left, nobody knows it or its value is wrong. The program then ends with a message,
before a window opens.

Be careful with the values. A web page can contain a link that starts the game with arguments of its choice. For that
reason, no argument of the engine names a file, a library or a program. Your app should check every value that it takes.

### Programs without `Vulkyrie::Main`

The tests, the benchmarks and the command line tool `vulky` have their own `main` function. The tests and the benchmarks
start the job system in a Catch2 listener, which Catch2 calls before the first test.

## Step-by-step lists

### Adding a module

1. Create the file `engine/<library>/<path>.cppm`. It starts with the line `export module vulkyrie.<library>.<path>;`,
   with dots instead of slashes.
2. If only one other module needs the code, make it private. The line is then `export module <that
   module>:internal.<name>;`. Add `export import :internal.<name>;` to the main file of that module, and export nothing
   else from the new file.
3. Import every module whose names you use. If you need macros, start the file with `module;`. Write `#include
   "vulkyrie_macros.hpp"` and the headers of other projects between `module;` and the line with `export module`.
4. If the module is public, add it to `engine/<library>.cppm`.

CMake finds new files by itself, so you don't have to edit a `CMakeLists.txt`.

### Adding a library

1. Create `engine/<library>/CMakeLists.txt` with a call of `vulkyrie_add_library`. The file
   `cmake/VulkyrieLibrary.cmake` explains its arguments.
2. Add the folder to `engine/CMakeLists.txt`, after all libraries that it uses.
3. If apps use the library directly, create `engine/<library>.cppm`, and add it to `engine/vulkyrie.cppm`. Then add the
   library to `Vulkyrie::Engine` in `engine/CMakeLists.txt`.
4. Add the library to the table and to the picture in this document.

### Adding a dependency between two libraries

1. Check in the picture above that no circle appears.
2. Add the library to `PUBLIC_DEPS` or `PRIVATE_DEPS` in `engine/<library>/CMakeLists.txt`.
3. Update the table and the picture in this document.

### Adding a shader

1. Create `engine/renderer/shaders/<name>.slang`. The build finds it by itself and compiles it to
   `assets/shaders/<name>.spv`, next to each app.
2. If several shaders share some code, put it into a folder inside `shaders/`. Files in such a folder are only compiled
   as part of the shaders that import them.

Shaders are optimized in Debug builds too. If you want to step through one, configure the build with
`-DVULKYRIE_UNOPTIMIZED_SHADERS=ON`.

### Adding a library from another project

1. Add it to `vcpkg.json`, and add a `find_package` for it to `cmake/Dependencies.cmake`.
2. List it in `PRIVATE_DEPS` of the engine library that uses it.
3. Include its headers only in `.cpp` files and private modules.
4. Add it to the table in [Libraries from other projects](#libraries-from-other-projects).

## Keeping the build fast

- **Put code that changes often into a `.cpp` file.** If you change a `.cppm` file, every file that imports the module
  is compiled again.
- **Don't add a compiler option to a single library.** CMake can only share a compiled module between targets that have
  the same options. If one target is different, CMake compiles a second copy of every module that it imports. An option
  that all files need belongs to `glm_module`, because every library uses that one. Warnings are an exception. They can
  be different in each target.
- **Write `VE_INLINE` in front of small functions that are called very often from other files.** Inside a module, the
  compiler doesn't inline a function into another file only because it is written in the class. The benchmarks in
  Release show which functions need it.
