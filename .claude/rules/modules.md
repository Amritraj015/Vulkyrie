---
paths:
  - "**/*.{cpp,cppm,hpp}"
---

# C++ modules

Engine code is named modules, one per `.cppm`, named after its path: `engine/jobs/job_system.cppm` is
`vulkyrie.jobs.job_system`. `docs/architecture.md` has the full naming rules and the list of modules made of several files.

## The first line says what a file is

| Module line | The file is |
|---|---|
| `export module X;` | A module, or the main file of one that has parts |
| `export module X:part;` | A public part of `X`, for classes that refer to each other. `X`'s main file lists it: `export import :part;` |
| `export module X:internal.name;` | Private to `X` |
| `module X;` | A `.cpp` of `X`, or a test or benchmark of its private code |

## Private code

- The file stays in the folder it belongs to. It exports nothing except its module line, and nothing checks that, so look
  for a stray `export` in the diff.
- `X`'s main file lists it: `export import :internal.name;`. C++ requires that, and it exposes nothing. `X`'s `.cppm` files
  write `import :internal.name;` to use it; its `.cpp` files and tests need no import.
- A public class never returns a private type from a public method: apps could still use it through `auto`.
- Forward-declare a private class outside the `export` block, or the forward declaration exports it.
- A helper that only its own public file and that file's `.cpp` use can stay in the public file, in a namespace block with
  no `export`. Code that anything else uses, or that is tested directly, gets its own private file.

- **A private header is only for code that `.cpp` files of different modules share,** such as
  `memory/allocators/allocation_block.hpp`. Never include one in a `.cppm`, and keep it off the include paths that apps get. It
  can't import anything, so each `.cpp` includes it after its imports.

## Imports and includes

- **Import every module whose names the file uses.** Imports aren't passed on.
- **Engine code imports specific modules,** never the umbrellas `vulkyrie` and `vulkyrie.<lib>`, which are for apps and
  tests. Add a new public module to its umbrella, `engine/<lib>.cppm`, by hand.
- **`import std;`** for the standard library. It has no macros and no unqualified C names, so `SIZE_MAX`, `stdout` or a bare
  `size_t` still need `<cstdint>`, `<cstdio>` or `<cstddef>`.
- **`import glm;`** for glm. Never include a glm header: mixing the two costs 15–30 s per file.
- **Macros and third-party headers** (volk, VMA, GLFW) don't come through an import. Include them, and
  `vulkyrie_macros.hpp`, between `module;` and the module line.
- **In a file with no module line** (apps, most tests, `main.cpp`), third-party includes go before every `import`,
  `import std;` too. Otherwise Clang reports redefinitions.

## Language traps

- A member function defined in its class isn't implicitly `inline` in a module, so other files can't inline it. Mark hot ones
  `VE_INLINE`; the Release benchmarks decide which.
- `inline` or `VE_INLINE` on a declaration with no body is an error.
- Namespace-scope constants are `inline constexpr`, not `static`.
- `std::` specializations sit outside the `export` block.
- A function declared in a module but defined outside it is `extern "C++"`: `DescribeApplication`,
  `detail::ForceLinkGlobalNewDelete`.
- `global_new_delete.cpp`, `stb_image.cpp` and `vulkan_memory_allocator_impl.cpp` have no module line; keep them that way.
- A template that another library instantiates can only use private code from a file declared with `export module`. Clang
  rejects the form without `export`.

## Rebuild cost

Editing a `.cppm` recompiles every file that imports its module, and a private `.cppm` counts as its whole module. Put code
that changes often in a `.cpp`.
