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
- [Speed checks](#speed-checks)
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

A private file is an `:internal.` partition of the module that uses it, and only files of that module can use it. So a
test of private code joins the module. It's an ordinary file of the `tests` project:

```cpp
module;

#include <catch2/catch_test_macros.hpp>

module vulkyrie.jobs.job_system;

import std;
```

`tests/src/jobs/job_queue_tests.cpp` does this. Never make private code public to test it.

Every file of the Vulkan library belongs to `vulkyrie.vulkan.vulkan_renderer`, so its tests start with
`module vulkyrie.vulkan.vulkan_renderer;`. They include `<volk.h>` with Catch2, and `tests` links `vulkyrie_vulkan_sdk`
for that header.

## Rendering without a window

`DeviceCreationInfo::Headless = true` creates no surface and no swapchain. Everything else is the same code. The
renderer draws into viewports, and `RequestCapture` brings the picture back. Until phase 6 adds both, it draws into one
image, and `RendererImpl::ReadbackColorImage` brings that back; `tests/src/vulkan/headless_tests.cpp` shows how.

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

- **Choosing the driver.** `./tests --device=llvmpipe` picks the software driver, which is installed here and has
  every feature this plan requires. Without it, the tests use the GPU the engine would choose. `ctest` can't pass the
  argument on, so start `./tests` yourself.
- **Every `[gpu]` test starts from `MakeTestDeviceInfo()`** (`tests.vulkan.gpu_test_support`), or it ignores `--device`.
  With `--device=nothing`, every test that starts a device must be skipped.
- **No driver:** `[gpu]` tests report themselves as skipped, with the reason. They must not pass silently. Pass what
  starting Vulkan returned to `SkipWithoutGpu`, from `tests.vulkan.gpu_test_support`: it skips only if the machine is the
  reason, and leaves every other failure to the test.
- **Run on both** before finishing a phase. A test that passes only on the GPU is often a missing barrier.
- **The software driver saves no pipelines.** Its [`vkGetPipelineCacheData` returns only the
  header](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.3.2/src/gallium/frontends/lavapipe/lvp_pipeline_cache.c#L70), so
  the two tests that need a saved pipeline skip there.

## Validation

Every `[gpu]` test fails if the validation layer reports anything. The fixture collects messages and `REQUIRE`s none.

| Setting | When | Finds |
|---|---|---|
| Core, thread safety | Always, in Debug | Wrong parameters, missing features, layouts |
| Synchronisation (`ValidationConfig::Sync`) | Every `[gpu]` test from phase 3 on | Missing barriers |
| Synchronisation at submit (`SyncSubmitTime`) | Same | Missing waits between submits and frames, such as [bug 8](known-bugs.md) |
| GPU-assisted (`GpuAV`) | Once at the end of phases 4, 6, 10 and 13 | Bad indices and pointers in shaders. Slow |

**The first three are on whenever validation is:** they're in the default `ValidationSettings::Features`, so a test only
sets `DeviceCreationInfo::ValidationSettings.Enabled`. GPU-assisted isn't; add `"gpuav"`.

**Prove each setting works:** one test removes a barrier on purpose and expects a message. Otherwise "no messages" could
mean the layer isn't loaded.

## Golden images

A golden image is a checked picture in `tests/src/assets/golden/`.

1. Draw a fixed scene with a fixed camera.
2. Compare with the saved PNG: at most 0.5% of pixels may differ by more than 4 out of 255 in any channel.
3. On failure, write the result and a difference image to `build/<preset>/tests/golden_failures/` and print the paths.

- **Golden images come from the software driver**, so they don't depend on whose GPU made them. On a GPU the tolerance
  is 2% of pixels.
- `--update-golden` rewrites them, and fails on a GPU. **Look at every changed image before committing.** Updating one
  to make a test pass is the same as deleting an assertion.

  ```bash
  ./tests "<test name>" --device=llvmpipe --update-golden
  ```

- A test compares its picture with `RequireGoldenImage` (`tests/src/support/golden_image.cppm`).
- Keep them at 256×256 or smaller.
- **Turn off what depends on the size of the picture:** `MaxLodErrorPixels` and `MinObjectPixels` are 0, except in the
  images that test them.
- No two surfaces at exactly the same depth: which one wins changes from run to run.

Scenes: triangle, textured quad, UI sample, overlapping meshes (depth), cut-out and blended, normal map, sun and point
lights, one glTF model.

## Allocation test

"Nothing in the frame loop allocates" is a test, not a hope. The engine replaces the global `operator new`, and
`MemoryTracker` counts per tag.

1. Draw 10 frames to warm up.
2. Record the allocation count.
3. Draw 100 more.
4. Require the count hasn't changed.

From phase 6 on it draws the [dense scene](#the-dense-scene) with 10,000 objects, 100 of them moving.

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
| Instance table | Add, move, remove, draw a frame, skip a frame | The GPU's copy, read back, matches a simple `std::map` version |
| Streaming | Walk, jump, edit | The loaded part equals the same part of a fully loaded world |
| Asset files | Flip bytes, cut the file short | Either loads correctly or reports `Failed`. Never crashes. Run once under AddressSanitizer |
| Transforms | Random trees and changes | Matches computing every matrix from scratch |

## Benchmarks

Release builds, `benchmarks/src/<library>/`, following `benchmarks/README.md`. Record results in the phase document.

| Benchmark | Target |
|---|---|
| `Extract`, 10,000 objects moving, in scenes of 10,000 and 1,000,000 | Under 0.2 ms, and the same in both |
| `Extract`, nothing moving, 1,000,000 objects | Under 0.01 ms |
| `MoveInstances` and the copy to the GPU, 10,000 objects | Under 0.1 ms |
| Bridge copy, 1,000 awake of 10,000 bodies | Depends on awake bodies only |
| Handle lookup | A few nanoseconds |
| World matrices: 1,000,000 entities, 1% moving | Depends on the 1% only |
| A frame job, with priorities and without | The same |
| Adding a cell of 1,000 entities | Sets how fast you can fly in phase 12 |
| Indexed draws against mesh shaders, on the RX 6900 XT | Decides phase 13's default |

The targets are starting points. Replace them with measured numbers in phases 6 and 8. **A cost that grows with the size
of the scene is a bug,** even while it's still small.

## Speed checks

From phase 6 on, each phase ends with one. It answers one question: does the dense scene still meet [the
target](README.md#the-speed-target)?

### The dense scene

`tests/support/dense_scene.cppm` generates it from a fixed seed, for any number of objects. It needs no files.

| Part | Amount |
|---|---|
| Size | A town of 2 × 2 km: blocks of houses with streets between them |
| Objects | 1,000,000: 5,000 houses that hide what's behind them, the rest smaller things in streets, yards and rooms |
| Meshes | 200 shapes of 500 to 20,000 triangles, each with levels of detail; from phase 7 on, also the backpack and the helmet |
| Materials | 500; 5% cut-out, and 1,000 see-through objects |
| Moving | 10,000 objects, each in a small circle. From phase 8 on, 2,000 of them are physics bodies |
| Lights | A sun and 64 moving lamps, from phase 9 on |
| Camera | A fixed path of 3,000 frames: along streets, a fast turn, up to a roof with the whole town in view, and a jump cut |

The roof is there because nothing is hidden from it. It's the worst case, and part of the 1 in 100.

### How to measure

1. Release build with the profiler, from a preset that ends in `release-profiling`. Validation, pass labels, overlay and
   VSync off. Nothing else running on the GPU.
2. `scene_benchmarks` runs without a window at 1920×1080, then at 2560×1440. It takes the time of each frame on the CPU
   and on the GPU, and prints the average, the time 99 of 100 frames stay under, and the worst, for the whole frame and
   for each pass.
3. **The camera moves by frame number, not by time,** so every run draws the same 3,000 pictures.
4. Leave out the first 200 frames: buffers grow and clocks rise. Then call `Profiler::SetEnabled(true)`. Without a main
   loop, `scene_benchmarks` has to call `Profiler::EndFrame()` itself after each frame. In a build without
   the profiler it can't measure anything, so leave the benchmark out there, with `#if VE_PROFILING`.
   - The profiler keeps the last 1,000 frames. So copy all rows after every 1,000, and call `Profiler::SkipFrame()`
     after that, so that no frame's time includes the copying.
   - Measuring costs about 1 µs per frame, and for each pass 0.05 µs on the CPU and 0.04 µs on the GPU. If several
     threads record, the RX 6900 XT's driver adds up to 18 µs on the GPU.
   - A part of the engine that gets a limit below needs a `VE_PROFILE_SCOPE` of its own: `MoveInstances`,
     `World::Update` and `World::Extract`. `Render` has one, "Renderer".
5. **Fix the GPU's clock when comparing two versions.** Otherwise the driver lowers it whenever there's little to do,
   and a faster version can look slower. On Linux, write `profile_standard` to
   `/sys/class/drm/card*/device/power_dpm_force_performance_level` ([kernel documentation](https://docs.kernel.org/gpu/amdgpu/thermal.html)), and `auto`
   afterwards. It needs root. That clock is lower than normal, so judge the target itself on `auto`.
6. Run it again as a Debug build with `--validation=off`, at 1080p.
7. Once per phase, also run it in a window with VSync off. That adds presenting and the desktop.
8. Record the table in the phase's document, with the date and the commit.

### What each phase must show

| End of phase | Measured | Must be met |
|---|---|---|
| 6 | The dense scene, drawn directly | CPU: `MoveInstances` and `Render` in 0.5 ms (Debug: 5 ms). GPU: updating and choosing objects in 0.4 ms. Drawing isn't judged yet |
| 7 | The same with real models, once standing still and once while a 100 MB model loads | The same, and loading adds nothing to 99 of 100 frames |
| 8 | The dense scene as a `World` | CPU: `World::Update` in 0.3 ms and `Extract` in 0.2 ms (Debug: 5 ms together) |
| 9 | With all materials and lights | Recorded only |
| **10** | **Everything** | **The whole target** |
| 11 | In the editor's viewport | Recorded only. The game's numbers must not change |
| 12 | While flying across the town | The whole target |

**If a phase misses its row, it isn't finished.** Fix it there. A cost that's carried along is much harder to find four
phases later.

## What tests can't tell you

- **One machine's speed isn't another's.** Every number here is for an RX 6900 XT.
- **A green build** shows the templates compile. Nothing more.
- **Passing on one GPU** doesn't show the barriers are right; AMD, NVIDIA and Intel tolerate different mistakes. The
  synchronisation checks are the closest substitute for owning all three.
- **"Looks right"** is a judgement. At the end of phases 6, 9 and 10, compare with the reference pictures by eye, and
  check a RenderDoc capture once: pass names, no unexpected passes, no surprise clears.
