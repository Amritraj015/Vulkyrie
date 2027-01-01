# Phase 5: UI layer

**Goal:** the engine draws UI itself, through a format that isn't tied to ImGui or to Vulkan.

**You'll see:** the editor with ImGui on Vulkan, and an overlay with each pass's GPU time, draw counts and GPU memory.
The sandbox can show the same overlay.

**Needs first:** phase 4.

## Files

| Action | Files |
|---|---|
| Add | `engine/ui/` (`CMakeLists.txt`, `ui_context.{cppm,cpp}`, `ui_overlay.{cppm,cpp}`, `imgui_input.{cppm,cpp}`, private), `engine/ui.cppm`, `engine/renderer/ui_draw_data.cppm`, `engine/renderer/passes/ui_pass.cppm`, `engine/renderer/shaders/ui.slang`, `engine/renderer/renderer_types.cppm` and `engine/renderer/common/handle_pool.cppm` (described in [phase 6, step 1](06-renderer-api-and-meshes.md#1-handlepool)) |
| Change | `engine/application/{engine,layer}.*`, `engine/platform/input/`, `editor/src/vulkyrie_layer_ui.*`, `editor/CMakeLists.txt`, `examples/sandbox/`, `vcpkg.json`, `engine/vulkyrie.cppm`, `docs/architecture.md` |
| Delete | `examples/sandbox/src/frame_times_layer.cppm`: the overlay replaces phase 3's table, and takes over its key F4, which saves a timeline |

## Steps

### 1. The neutral format

`UIDrawData`, `UIDrawCommand` and `UIVertex` from [api-design.md](../api-design.md#ui), in `renderer`. ImGui's own
vertex has the same 20-byte layout, so its buffers are copied, not converted. A `static_assert` in `ui` checks size and
offsets against `ImDrawVert`.

### 2. The UI pass

- Vertices and indices go into `UploadRing`. The vertex shader reads vertices by pointer.
- One pipeline: blending on, no depth, no culling. Push constants: scale, offset, vertex pointer, texture index, sampler
  index.
- For each command: set the scissor, push the texture index, `DrawIndexed`. Commands with the same texture and rectangle
  as the last skip the push.
- **Clamp the scissor** to the framebuffer. ImGui produces negative offsets, which Vulkan rejects.
- Blend with `SrcAlpha, OneMinusSrcAlpha` for colour and `One, OneMinusSrcAlpha` for alpha.
- **The pass runs after tonemapping and writes straight to the window image.** ImGui's colours are already encoded for
  the screen, and the window image has a plain UNORM format, so no conversion is applied.
- Draw nothing when there are no commands.

### 3. The `ui` library

- `UIContext` creates and destroys the ImGui context, feeds it window size, time and input, and returns `UIDrawData`.
- Input comes from the engine's events, not from ImGui's GLFW backend. That backend installs its own GLFW callbacks and
  chains them with the engine's, so who sees an event first depends on creation order.
- ImGui also needs: cursor shape, clipboard, and text input as characters. Add what's missing to `Platform`
  (`SetCursor`, `GetClipboard`, `SetClipboard`) and a `CharacterTypedEvent`.
- Convert `KeyCode` to `ImGuiKey` in one table, with a test that covers every `KeyCode`.
- Link ImGui PRIVATE in `ui`. An app that wants to call ImGui links it too; both use the same static library, so there's
  one context.
- `vcpkg.json`: keep `docking-experimental`, and remove `glfw-binding` and `vulkan-binding`.
- Leave ImGui's option for dragging panels out into their own OS windows (`ViewportsEnable`) off. It needs one swapchain
  per window.

### 4. ImGui's textures

ImGui 1.92 asks its renderer to create, update and destroy textures while running, so fonts can grow. (vcpkg has
1.92.8.)

- Set `ImGuiBackendFlags_RendererHasTextures` and `RendererHasVtxOffset`. Without the second, a window is limited to 64K
  vertices.
- After `ImGui::Render()`, go through `ImDrawData->Textures` and act on each status:

| Status | Do |
|---|---|
| `WantCreate` | `CreateTexture`, store the handle with `SetTexID`, set the status to `OK` |
| `WantUpdates` | `UpdateTextureRegion` per rectangle, set `OK` |
| `WantDestroy` | `DestroyTexture`, clear the id, set `Destroyed` |

- `ImTextureID` is 64 bits; it holds the 32-bit `TextureHandle`. `UI::ToImGui(TextureHandle)` converts.
- ImGui's [backend guide](https://github.com/ocornut/imgui/blob/docking/docs/BACKENDS.md) is the reference. It
  recommends its own backends; ours exists because theirs would have to be replaced for each graphics API and couldn't
  draw a game's UI.

`Renderer::CreateTexture`, `UpdateTextureRegion` and `DestroyTexture` arrive here, with a handle pool, ahead of the full
interface in phase 6. Uploads for the font texture may finish a frame late; text then appears one frame late, which
nobody sees.

### 5. `Layer::OnUI` and input routing

- `Engine` calls `UIContext::BeginFrame`, every layer's `OnUI`, then `EndFrame`, each frame.
- Events go to `UIContext` first. When ImGui wants the mouse or keyboard, the event is marked handled and layers don't
  receive it. **Release events always reach layers**, or a key held while clicking into a panel stays stuck.
- Polled input (`IsKeyPressed` in `engine/platform/input/inputs.cppm`) must respect this too, or the camera moves while
  you type. It returns false while ImGui has the keyboard.

### 6. Move the editor

`VulkyrieLayerUI` keeps its docking setup and shows the demo window from `OnUI`. It contains no `ImGui_Impl*` and no
graphics headers.

### 7. GPU memory

`QueryMemoryUsage()` uses `vmaGetHeapBudgets`: used and available bytes per heap. Enable `VK_EXT_memory_budget` when
it's available, which makes the numbers real instead of estimated. Call `vmaSetCurrentFrameIndex` each frame. Add the
totals to `RendererStatistics`.

### 8. The overlay

`UIOverlay::Draw(const RendererStatistics &)`: frame times, the CPU's and the GPU's time for every row of the profiler,
passes and how many of them were left out, draws, pipeline binds, barriers, the memory of the frame graph's own images
and buffers (`TransientBytes`), all GPU memory, upload ring peak. F3 toggles it, and with it `Profiler::SetEnabled`,
because times are measured only while somebody looks. F4 starts a timeline, and saves it when pressed again. The overlay
reads only [the statistics](../api-design.md#statistics) and [the profiler](../api-design.md#profiler), so it works in
any app, and physics, animation and the game appear in it by themselves.

- **Frame times:** a graph of the last 1,000 frames for the CPU and the GPU, with a line at the target. That's three
  seconds at 300 FPS; a shorter graph is gone before you can read it. It starts empty each time the overlay opens.
  Beside it, the time 99 of 100 frames stay under, and the worst. The line is at 3.33 ms in Release and 16.7 ms in
  Debug.
- Show the FPS that the slowest 1 in 100 gives, not the average.
- **Gather the times once in 150 frames.** `Profiler::Rows()` and the summaries go through the last 1,000 frames. For 100
  rows that takes 0.37 ms, and 6 ms in Debug, and the frame that gathers is longer by that. If more than one frame in
  100 did, the time that 99 of 100 frames stay under would show the gathering. 150 frames are half a second at 300 FPS,
  and 2.5 seconds at 60. Nobody can read numbers that change much faster anyway.
- **The overlay costs time itself.** Its pass is in the list like any other. Put a `VE_PROFILE_SCOPE` around the code
  that gathers and draws, so that it has a row too. Close the overlay for a speed check.
- **If `VE_PROFILING` is 0, as in a normal Release build, show only the statistics,** and let F4 do nothing. `Profiler`
  doesn't exist then, so put everything that uses it into `#if VE_PROFILING`.

## Common mistakes

| Mistake | Result |
|---|---|
| Drawing UI before tonemapping | Washed-out colours |
| An sRGB window format | UI too bright. Phase 9 relies on this too |
| Two copies of ImGui, one in a shared library | Null context. Keep it static |
| Resizing the font texture without going through the deletion queue | Broken letters for one frame |
| Dropping release events | Stuck keys |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Copying UI data | O(vertices) | No | None |
| UI draws | O(commands) | No | ImGui itself is several times slower in Debug |
| Memory query | One call | No | None |

## Tests

| File | Covers |
|---|---|
| `tests/src/ui/imgui_input_tests.cpp` | Every key; modifiers; characters; release events reach layers |
| `tests/src/ui/ui_context_tests.cpp` | Draw data matches ImGui's; empty frame; texture create, update, destroy; offsets above 65,535 |
| `tests/src/renderer/passes/ui_pass_tests.cpp` | Scissor clamping, off-screen commands skipped, texture changes counted |
| `tests/src/application/event_routing_tests.cpp` | ImGui first; handled events stop; layers in reverse order |
| Golden image | `ui_sample.png`: text, a line, an image, a clipped panel |

By hand: dock panels; type in a text box while holding a movement key; resize; a high-DPI screen.

## Done when

- [ ] The editor's code has no graphics call and no graphics header
- [ ] F3 shows each pass's GPU time in both apps, and frame times against the 3.33 ms line
- [ ] Input used by a panel doesn't reach the game
- [ ] `docs/architecture.md` lists the `ui` library
