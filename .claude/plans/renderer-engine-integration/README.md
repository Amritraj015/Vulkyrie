# Renderer and engine integration

**Goal:** the editor opens a scene, shows lit, textured models in a docked viewport, reloads assets when their files
change, and has Play and Stop. Outside `engine/vulkan`, no code names a Vulkan type, so Direct3D 12 or Metal is a new
library, not a rewrite.

**Speed:** [at least 300 frames per second](#the-speed-target) in a dense scene of a million objects.

**Start here,** then read [architecture.md](architecture.md), then the phase you're on.

## The speed target

| What | Target |
|---|---|
| Scene | 1,000,000 objects, 10,000 of them moving, 64 lamps |
| Machine | RX 6900 XT and i9-9900K, 1920×1080, Release build, no VSync |
| **Speed** | **99 of every 100 frames take 3.33 ms or less,** on the CPU and on the GPU. No frame takes more than 6.7 ms |
| Debug build, validation off | 99 of every 100 frames take 16.7 ms or less (60 FPS), in the same scene |
| 1440p | Measured and recorded. Missing 300 there doesn't fail a phase |

**No target is an average,** because an average hides the slow frames you notice. [The frame
budget](architecture.md#the-frame-budget) splits the 3.33 ms between the parts of a frame, and [the speed
checks](testing.md#speed-checks) say what is measured at the end of which phase.

## Status

| # | Phase | You can see | Status |
|---|---|---|---|
| 1 | [Clean foundation and frame loop](phases/01-foundation-and-frame-loop.md) | The triangle survives resizing and minimising | Done, 2026-12-25 |
| 2 | [GPU objects, shaders, pipelines](phases/02-gpu-objects-shaders-pipelines.md) | Same triangle; a shader edit rebuilds | Done, 2026-12-28 |
| 3 | [Frame graph on Vulkan](phases/03-frame-graph-on-vulkan.md) | Same triangle, no hand-written barriers, GPU timings | All 12 steps done, 2027-01-01. [Two checks by hand](phases/03-frame-graph-on-vulkan.md#done-when) are left |
| 4 | [Bindless and uploads](phases/04-bindless-and-uploads.md) | A textured quad | Not started |
| 5 | [UI layer](phases/05-ui-layer.md) | ImGui on Vulkan, with a timings overlay | Not started |
| 6 | [Renderer API and meshes](phases/06-renderer-api-and-meshes.md) | 1,000,000 test meshes, chosen and drawn by the GPU | Not started |
| 7 | [Assets, importer, hot reload](phases/07-assets-and-importer.md) | Your backpack model, from an engine file | Not started |
| 8 | [Scene, world, physics](phases/08-scene-world-physics.md) | Falling, colliding models | Not started |
| 9 | [Lighting](phases/09-lighting.md) | Correctly lit models | Not started |
| 10 | [Hidden objects and the 300 FPS check](phases/10-hidden-objects-and-frame-budget.md) | The dense scene at 300 FPS | Not started |
| 11 | [Editor](phases/11-editor.md) | Viewport, click to select, Play and Stop | Not started |
| 12 | [Large worlds](phases/12-large-worlds.md) | Fly across a world that loads around you | Not started |
| 13 | [Mesh shaders](phases/13-mesh-shaders.md) | The same picture drawn two ways, and which is faster | Not started. An experiment |

Do them in order. Phase 13 can be left out: nothing depends on it.

## Documents

| File | Use it for |
|---|---|
| [architecture.md](architecture.md) | Libraries, ownership, one frame step by step, threads, errors, conventions, rules |
| [api-design.md](api-design.md) | Every public type and function, with examples |
| [asset-pipeline.md](asset-pipeline.md) | File formats, ids, importing, hot reload |
| [scene-and-physics.md](scene-and-physics.md) | Components, transforms, how physics stays in step |
| [portability.md](portability.md) | What other graphics APIs need, and how to add one |
| [known-bugs.md](known-bugs.md) | 24 bugs in today's code, each with a fix and a test |
| [testing.md](testing.md) | What to test at each level, rendering without a window, and the speed checks |
| [glossary.md](glossary.md) | Graphics terms in plain words |

`docs/architecture.md` describes the engine as it is. Each phase updates it together with the code.

## How to work through a phase

1. Read its "Needs first" and "Common mistakes" before writing anything.
2. For each bug it lists, write the test first and see it fail. If it passes, the entry in
   [known-bugs.md](known-bugs.md) is wrong; remove it.
3. Follow the steps in order. The project builds after every step unless the step says otherwise.
4. Write the remaining tests. Then run everything once: `/build`, `/test`, `/format-check`, and both apps with
   validation on. From phase 6 on, also run [the speed check](testing.md#speed-checks) and record it in the phase's
   document.
5. Go through [the rules](architecture.md#rules) and the phase's "Done when".
6. Update the status table here, `docs/architecture.md`, and any signature in [api-design.md](api-design.md) that came
   out differently.
7. Commit only when Raj says so.

If a step turns out to be wrong, **change the document first**, then the code.

## Decisions

| Topic | Decision | Why |
|---|---|---|
| OpenGL | Deleted | It's an empty stub that every interface change would have to satisfy |
| Vulkan version | 1.3 | Has everything needed without extensions, apart from mesh shaders |
| Objects | The renderer keeps every object on the GPU. The scene sends only what changed | Going through all objects on the CPU each frame can't work: [measured](architecture.md#why-the-gpu-holds-the-objects), 100,000 objects take 2.5 ms in Release and 13.7 ms in Debug |
| Choosing what to draw | A compute shader drops objects that are off screen, hidden or smaller than a pixel | Its cost is on the GPU, so Debug builds don't pay for it |
| Detail | Up to 8 versions of each mesh, made on import. The GPU picks the coarsest that is less than a pixel wrong | Triangles smaller than a pixel cost the most and show the least |
| Drawing meshes | Indexed draws; mesh shaders in phase 13 if they're faster on the RX 6900 XT | Works on every Vulkan 1.3 GPU, and gives something to measure against |
| Slow work | Jobs have a priority. A thread that waits never picks up a slow job | Otherwise the main thread could unpack a model in the middle of a frame |
| Physics | A step runs as a job beside the frames. What you see is up to one step (16.7 ms) older for it | At 300 FPS and 60 steps per second, a step on the main thread would make every fifth frame slow |
| Large worlds | Divided into cells, loaded around the camera | A million objects can't be loaded at startup, and their meshes and textures don't all fit |
| Models | Imported once into engine files; the editor hot-reloads | Fast loading, and games don't contain an importer |
| Entities | The scene has its own ids. Physics ids are a different type | [Two kinds of id](scene-and-physics.md#two-kinds-of-id) |
| UI | ImGui, through a general 2D pass | A game UI can use the same pass |
| ImGui drawing | Our own pass, not ImGui's Vulkan backend | ImGui [advises using theirs](https://github.com/ocornut/imgui/blob/docking/docs/BACKENDS.md), but it would need replacing for each graphics API |
| Look | Metal/roughness materials, normal maps, a sun, 64 point lights, tonemapping | The smallest set that shows a glTF model properly. A pixel only evaluates the lights that reach it |
| Render thread | Not built; the frame packet leaves room for one | Easy to add later, and hard to debug while everything else is new |
| Shader language | Slang | The triangle already uses it, and it compiles for Direct3D and Metal too |
| Importer | assimp | Already a dependency; reads OBJ and glTF |
| Texture compression | `basisu` for colour, stb for normal maps | In vcpkg, and can also target Apple's formats |

## Suggestions

1. **Finish phases 1–5 before any visual feature.** From then on every pass's cost is on screen, next to the 3.33 ms
   line.
2. **Set up automated builds after phase 3.** The repo has none, and by then rendering can be tested on a machine
   without a GPU.
3. **Write a tiny second backend after phase 6,** even one that only draws a triangle. Nothing else proves the interface
   isn't shaped around Vulkan.
4. **Add a glTF sample model in phase 7.** Your sample models are all OBJ, which has no standard metal/roughness.
5. **Turn on Resizable BAR in your BIOS,** if it has it. Your GPU lets the CPU write directly to only 256 MB of its
   memory today. The plan stays inside that, so this only adds room.

## Not in this plan

Shadows, sky lighting and reflections, anti-aliasing, bloom, animation, a game UI toolkit, loading textures in parts, a
render thread, async compute, ray tracing, more than 64 lights, recovering from a lost GPU without a restart, and a
finished second backend. [Where later features attach](architecture.md#where-later-features-attach) says where each
goes.

**The two you'll notice first are shadows and anti-aliasing.** The frame budget keeps 0.8 ms of GPU time free for them.
I'd do them straight after phase 10 if you want better pictures before the editor.

**Loading textures in parts is the likeliest one to be needed next.** Phase 12 loads whole textures, so the textures of
everything near the camera must fit in GPU memory.

## Where each item of `next_steps.md` went

This plan replaces `docs/renderer/next_steps.md`. Item 3.2 is the second checkbox of its step 3.

| Item | What | Now in |
|---|---|---|
| 1.1 | GPU selection in its own file | [Phase 1](phases/01-foundation-and-frame-loop.md), step 3 |
| 1.2 | `VulkanQueue::Submit` | [Phase 1](phases/01-foundation-and-frame-loop.md), step 4 |
| 1.3 | Command pools in `FrameContext` | [Phase 1](phases/01-foundation-and-frame-loop.md), step 5 |
| 1.4 | Swapchain into `RendererImpl` | [Phase 1](phases/01-foundation-and-frame-loop.md), step 7 |
| 1.5 | Depth image into `RendererImpl` | [Phase 1](phases/01-foundation-and-frame-loop.md), step 7 |
| 1.6 | The loop in `Render()` | [Phase 1](phases/01-foundation-and-frame-loop.md), step 8 |
| 1.7 | `RecordTriangle` | [Phase 1](phases/01-foundation-and-frame-loop.md), step 8 |
| 1.8 | `DeletionQueue::Collect` after the wait | [Phase 1](phases/01-foundation-and-frame-loop.md), step 6 |
| 1.9 | Swapchain and `Submit` in the concept | [Phase 1](phases/01-foundation-and-frame-loop.md), steps 4 to 9 |
| 1.10 | Delete per-frame members from the context | [Phase 1](phases/01-foundation-and-frame-loop.md), step 11 |
| 2.1 | Resize sets a flag | [Phase 1](phases/01-foundation-and-frame-loop.md), step 9 |
| 2.2 | Out-of-date sets the same flag | [Phase 1](phases/01-foundation-and-frame-loop.md), step 9 |
| 2.3 | Recreate at the start of the next frame | [Phase 1](phases/01-foundation-and-frame-loop.md), step 9 |
| 2.4 | Skip while minimised | [Phase 1](phases/01-foundation-and-frame-loop.md), step 9 |
| 2.5 | Use the swapchain's size and format | [Phase 1](phases/01-foundation-and-frame-loop.md), step 9 |
| 2.6 | Check every result; device lost | [Phase 1](phases/01-foundation-and-frame-loop.md), step 9 |
| 2.7 | `std::array` for the per-frame vectors | [Phase 1](phases/01-foundation-and-frame-loop.md), step 8 |
| 3.1 | Real `VulkanBuffer` and `VulkanSampler` | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 1 |
| 3.2 | `CreateImage`, `CreateBuffer` | [Phase 1](phases/01-foundation-and-frame-loop.md), step 7; [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 2 |
| 3.3 | `CreateSampler`, `CreateShaderModule`, pipelines | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 3 |
| 3.4 | Every `Destroy*` | `DestroyImage` in [Phase 1](phases/01-foundation-and-frame-loop.md), step 7; the rest in [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 5 |
| 3.5 | Who turns shader keys into modules | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 3 |
| 3.6 | Buffer memory requirements | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 4 |
| 3.7 | Name every object | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 5 |
| 3.8 | `DeletionQueue` storage | [Phase 1](phases/01-foundation-and-frame-loop.md), step 6 |
| 3.9 | Rebuild depth and triangle through these calls | Depth in [Phase 1](phases/01-foundation-and-frame-loop.md), step 7; the triangle in [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 11 |
| 4.1 | `EmitBarriers` | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 2 |
| 4.2 | `TransientPool` with real images | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 4 |
| 4.3 | Name mismatches | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 1 |
| 4.4 | Explicit instantiation | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 1 |
| 4.5 | Wrap and import the window image | `Wrap` and `Import` in [Phase 3](phases/03-frame-graph-on-vulkan.md), step 7; the window image in step 9 |
| 4.6 | Register the depth descriptor once | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 9 |
| 4.7 | The triangle pass | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 9 |
| 4.8 | Use `Execute()` for now | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 9 |
| 4.9 | Delete `RecordTriangle` and the depth image | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 9 |
| 5.1 | `ShaderModuleCache` | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 8 |
| 5.2 | Real shader keys | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 7 |
| 5.3 | Compile shaders in the build | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 6 |
| 5.4 | `PipelineCache` resolves keys | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 8 |
| 5.5 | Pipelines chosen when materials load | [Phase 6](phases/06-renderer-api-and-meshes.md), step 6 |
| 5.6 | Pipeline cache on disk | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 9 |
| 5.7 | Delete the temporary triangle setup | [Phase 2](phases/02-gpu-objects-shaders-pipelines.md), step 11 |
| 6.1 | Descriptor features | [Phase 4](phases/04-bindless-and-uploads.md), step 1 |
| 6.2 | `VulkanDescriptorHeap` | [Phase 4](phases/04-bindless-and-uploads.md), step 2 |
| 6.3 | O(1) slots, freed through the deletion queue | [Phase 4](phases/04-bindless-and-uploads.md), step 2 |
| 6.4 | One pipeline layout | [Phase 4](phases/04-bindless-and-uploads.md), step 4 |
| 6.5 | `Create*` writes descriptors | [Phase 4](phases/04-bindless-and-uploads.md), step 3 |
| 6.6 | Bind the heap once per list | [Phase 4](phases/04-bindless-and-uploads.md), step 4 |
| 6.7 | Shared shader file | [Phase 4](phases/04-bindless-and-uploads.md), step 5 |
| 7.1 | `UploadRing` | [Phase 4](phases/04-bindless-and-uploads.md), step 6 |
| 7.2 | Staging uploader | [Phase 4](phases/04-bindless-and-uploads.md), step 8 |
| 7.3 | Sharing between queue families | [Phase 4](phases/04-bindless-and-uploads.md), step 8 |
| 7.4 | One large geometry buffer | [Phase 6](phases/06-renderer-api-and-meshes.md), step 3 |
| 8.1 | `Render(const FramePacket &)` | [Phase 6](phases/06-renderer-api-and-meshes.md), step 8 |
| 8.2 | Extraction from the scene | [Phase 8](phases/08-scene-world-physics.md), step 8 |
| 8.3 | `ViewInfo` from the camera | [Phase 8](phases/08-scene-world-physics.md), step 8 |
| 8.4 | A packet lives for one frame | [Phase 6](phases/06-renderer-api-and-meshes.md), step 8 |
| 8.5 | No scene code in the renderer | [Phase 8](phases/08-scene-world-physics.md), step 9 |
| 9.1 | Timestamps per pass | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 10 |
| 9.2 | GPU memory | [Phase 5](phases/05-ui-layer.md), step 7 |
| 9.3 | Counts of draws, binds, barriers | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 11 |
| 9.4 | Labels per pass, with a switch | [Phase 3](phases/03-frame-graph-on-vulkan.md), step 10 |
| 9.5 | Overlay | [Phase 5](phases/05-ui-layer.md), step 8 |

**Five items changed on the way:**

| Item | Original | Now | Why |
|---|---|---|---|
| 1.6 | If acquiring fails, submit anyway | Return before anything changes | The slot's value stays one the GPU has reached, so there's nothing to wait for. `Submit` still accepts empty lists |
| 1.3 | Reset every pool, begin and end every list, each frame | Reset a pool and begin its list the first time the frame asks for that list | With 16 threads and 3 queues that's about 144 driver calls per frame, nearly all for lists that stay empty |
| 1.8 | Collect "the frame that just finished" | `BeginSlot(slot)`, with new deletions going into the slot being started | The original leaves [bug 14](known-bugs.md#14-new-deletions-go-into-the-wrong-bucket) in place |
| 5.3 | `directx-dxc`, said to be in `vcpkg.json` | Slang | It isn't in `vcpkg.json`, and the triangle is already written in Slang |
| 8.2 | Walk `TransformComponentStore` | Walk the scene's components | That store belongs to physics |

Its rules are in [architecture.md](architecture.md#rules). Its "Not yet" list became phases 9, 10 and 13 and the
section above.
