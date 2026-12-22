# Testing

What is tested, where, and how to test rendering without a window.

**Write each phase's tests with the phase, then run everything once at its end:** `/build`, `/test`, `/format-check`,
then the sandbox and the editor with validation on.

- [Levels](#levels)
- [Testing private modules](#testing-private-modules)
- [Rendering without a window](#rendering-without-a-window)
- [Validation](#validation)
- [Golden images](#golden-images)
- [Allocation test](#allocation-test)
- [Randomised tests](#randomised-tests)
- [Benchmarks](#benchmarks)
- [What tests can't tell you](#what-tests-cant-tell-you)

## Levels

| Level | Tag | Needs | Covers |
|---|---|---|---|
| Pure logic | by area | Nothing | GPU selection, swapchain choices, result mapping, handle pool, range allocator, packing, projection, transforms, file formats, culling, sorting |
| Mock backend | `[renderer]` | Nothing | Order of frame steps, barriers, deletion timing, upload limits, fallbacks |
| Real Vulkan | `[gpu]` | A Vulkan driver | Zero validation messages, readback values, golden images |
| Whole engine | `[world]` | Nothing | Bridge, extraction, Play and Stop, save and load |
| Randomised | `[random]` | Nothing | Bridge, handle pool, damaged files |

Tests go in `tests/src/<library>/`, matching `engine/`. New folders: `vulkan/`, `ecs/`, `scene/`, `world/`, `assets/`,
`asset_import/`, `ui/`, `application/`.

**Keep decisions in pure functions.** "Which present mode, given this list?" needs no GPU. A class that both asks the
driver and decides can't be tested without one.

**The mock backend records events; it doesn't fake results.** It exists because the order of calls can't be seen on a
real GPU. Anything that can be checked on real Vulkan is checked there.

## Testing private modules

Modules under `internal/` can't be imported by `tests`, and Vulkan types must stay out of public modules. So `tests`
compiles the few files it needs itself:

```cmake
# tests/CMakeLists.txt
target_sources(tests PRIVATE
    ${VULKAN_INTERNAL}/vulkan_device_selection.cpp
    ${VULKAN_INTERNAL}/vulkan_results.cpp)
target_sources(tests PRIVATE
    FILE_SET vulkan_internals TYPE CXX_MODULES
    BASE_DIRS ${VULKAN_INTERNAL}
    FILES <their .cppm files, and the ones those import>)
target_link_libraries(tests PRIVATE vulkyrie_vulkan_sdk)
```

This works only for files that import little, which is one more reason to keep them pure. **I haven't tried it.** Try it
first in phase 1; if CMake objects to two targets providing one module name, make the internal set PUBLIC when an option
that only the test presets set is on.

## Rendering without a window

`DeviceCreationInfo::Headless = true` creates no surface and no swapchain. Everything else is the same code. The
renderer draws into viewports, and `RequestCapture` brings the picture back.

This is how a test looks once viewports exist, from phase 6:

```cpp
TEST_CASE("Renderer - A red quad fills the centre", "[gpu][renderer]") {
    GpuTestFixture fixture;                       // one headless renderer, shared by the whole run
    const ViewportHandle viewport = fixture.CreateViewport(64, 64);
    fixture.DrawQuad(viewport, glm::vec4(1, 0, 0, 1));

    const CapturedImage image = fixture.Capture(viewport);

    REQUIRE(image.At(32, 32) == Rgba8{ 255, 0, 0, 255 });
    REQUIRE(image.At(0, 0) == Rgba8{ 0, 0, 0, 255 });
    REQUIRE(fixture.ValidationMessages().empty());
}
```

- **Choosing the driver.** `VULKYRIE_TEST_DEVICE=llvmpipe` picks the software driver, which is installed here and has
  every feature this plan requires. Without it, the tests use the GPU the engine would choose.
- **No driver:** `[gpu]` tests report themselves as skipped, with the reason. They must not pass silently.
- **Run on both** before finishing a phase. A test that passes only on the GPU is often a missing barrier.

## Validation

Every `[gpu]` test fails if the validation layer reports anything. The fixture collects messages and `REQUIRE`s none.

| Setting | When | Finds |
|---|---|---|
| Core, thread safety | Always, in Debug | Wrong parameters, missing features, layouts |
| Synchronisation (`ValidationConfig::Sync`) | Every `[gpu]` test from phase 3 on | Missing barriers |
| Synchronisation at submit (`SyncSubmitTime`) | Same | Missing waits between submits and frames, such as [bug 8](known-bugs.md) |
| GPU-assisted (`GpuAV`) | Once at the end of phases 4, 6 and 11 | Bad indices and pointers in shaders. Slow |

**Prove each setting works:** one test removes a barrier on purpose and expects a message. Otherwise "no messages" could
mean the layer isn't loaded.

## Golden images

A golden image is a checked picture in `tests/src/assets/golden/`.

1. Draw a fixed scene with a fixed camera.
2. Compare with the saved PNG: at most 0.5% of pixels may differ by more than 4 out of 255 in any channel.
3. On failure, write the result and a difference image to `build/<preset>/tests/golden_failures/` and print the paths.

- **Golden images come from the software driver**, so they don't depend on whose GPU made them. On a GPU the tolerance
  is 2% of pixels.
- `VULKYRIE_UPDATE_GOLDEN=1` rewrites them. **Look at every changed image before committing.** Updating one to make a
  test pass is the same as deleting an assertion.
- Keep them at 256×256 or smaller.

Scenes: triangle, textured quad, UI sample, overlapping meshes (depth), cut-out and blended, normal map, sun and point
lights, one glTF model.

## Allocation test

"Nothing in the frame loop allocates" is a test, not a hope. The engine replaces the global `operator new`, and
`MemoryTracker` counts per tag.

1. Draw 10 frames to warm up.
2. Record the allocation count.
3. Draw 100 more.
4. Require the count hasn't changed.

The mock version runs in every build and covers the CPU side. The `[gpu]` version covers the backend. Drivers allocate
with `malloc`, which isn't counted; Vulkan's host allocations go through `VulkanHostAllocator` and are.

`"FrameGraph - Steady state is allocation-free"` (`tests/src/renderer/frame_graph/frame_graph_tests.cpp`) already does
this for the graph.

## Randomised tests

Each uses a fixed seed and prints it, so a failure repeats exactly.

| Test | Actions | Checked after every action |
|---|---|---|
| Bridge | Create, destroy, move, re-parent, add and remove bodies, teleport, change type, step | Every link valid both ways; every pose matches; no body without an entity |
| Handle pool | Insert, remove, look up live and dead handles | Matches a simple `std::map` version |
| Range allocator | Allocate and free random sizes | No overlap; everything merges back when empty |
| Asset files | Flip bytes, cut the file short | Either loads correctly or reports `Failed`. Never crashes. Run once under AddressSanitizer |
| Transforms | Random trees and changes | Matches computing every matrix from scratch |

## Benchmarks

Release builds, `benchmarks/src/<library>/`, following `benchmarks/README.md`. Record results in the phase document.

| Benchmark | Target |
|---|---|
| Extract 10,000 instances | Under 0.5 ms |
| Cull and batch 10,000 instances, 100,000 instances | Grows with instances, not faster |
| Bridge copy, 1,000 awake of 10,000 bodies | Depends on awake bodies only |
| Handle lookup | A few nanoseconds |
| World matrices: 10,000 entities, 1% moving | Depends on the 1% only |
| Indexed draws against mesh shaders, on the RX 6900 XT | Decides phase 11's default |

The targets are starting points. Replace them with measured numbers in phases 6 and 8.

## What tests can't tell you

- **A green build** shows the templates compile. Nothing more.
- **Passing on one GPU** doesn't show the barriers are right; AMD, NVIDIA and Intel tolerate different mistakes. The
  synchronisation checks are the closest substitute for owning all three.
- **"Looks right"** is a judgement. At the end of phases 6, 9 and 11, compare with the reference pictures by eye, and
  check a RenderDoc capture once: pass names, no unexpected passes, no surprise clears.
