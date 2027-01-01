---
paths:
  - "engine/rhi/**"
  - "engine/renderer/**"
  - "engine/vulkan/**"
  - "engine/application/**"
  - "tests/src/renderer/**"
  - "tests/src/vulkan/**"
  - "tests/support/**"
  - "benchmarks/src/renderer/**"
---

# Renderer

**Read the plan first:** `.claude/plans/renderer-engine-integration/README.md` has the phase order and status. Read the phase's
document before working on it, and check `known-bugs.md` before trusting existing code.

## What works today

The renderer draws one triangle. `RendererImpl<B>::Render()` runs the frame: recreate the swapchain if the window changed, wait,
acquire, record, submit, present. With `DeviceCreationInfo::Headless` it draws into its own image instead, without acquiring or
presenting, and `[gpu]` tests read the picture back. Each frame is recorded by the frame graph, which has one pass:
`AddTrianglePass` in `renderer/passes/triangle_pass.cppm`. Many classes are still stubs, and the editor's UI layer is empty.
A green build proves the templates compile, not that anything renders: run the sandbox and the editor.

## Structure

- **`Renderer` is the only virtual interface between the app and a backend.** `CreateRenderer` in
  `application/engine.cpp` picks the backend once, at startup, and calls its factory (`CreateVulkanRenderer`).
- **Below it, everything is a template over the backend:** `RendererImpl<B>`, `Device<B>`, `FrameGraph<B>`. The
  `RendererBackend` concept (`rhi/backend_concepts.cppm`) says what a backend must provide.
- **Vulkan is the only backend.** `VulkanBackend` (`vulkan/vulkan_backend.cppm`) is checked against the concept in
  `vulkan/vulkan_renderer.cpp`, which also instantiates the renderer's templates for it. **Add a `template class` line there for
  every new one,** or an error in a function that nothing calls yet stays hidden.
- **No Vulkan type appears outside `engine/vulkan/`.** All of that library except its factory is private, so it is one module,
  `vulkyrie.vulkan.vulkan_renderer`. Its `VE_VK_*` macros are in `vulkan/vulkan_macros.hpp`.
- Shaders are written in Slang, in `engine/renderer/shaders/`. The build compiles each file directly in that folder; files in
  its subfolders are only imported.

## Frame graph

- `FrameGraph<B>` is the template. The part that doesn't depend on the backend (culling, ordering, lifetimes, memory sharing,
  barriers) is `detail::FrameGraphCore`, private, compiled once in `frame_graph_core.cpp`. Put new backend-neutral logic there.
- Graph-owned resources are **acquired from** `TransientPool<B>`, never created or destroyed directly. Nothing gives them back: the
  pool takes everything back in `ResetFrame`.
- Pass execute functions **must not capture**: they convert to plain function pointers.
- A pass uses the handle that **its own** `Create`, `Read` or `Write` returned, never the one it was given. The graph reports any
  other one.
- **No barrier is written by hand.** A pass declares how it uses each resource, and the graph writes the barriers.
- A new pass is a private file in `renderer/passes/`, added to the graph by `RendererImpl<B>`.
- A wrong graph is reported with `FrameGraphCore::ReportInvalid`, not with an assert: Debug stops there, and Release logs it and
  records nothing for that frame.

Use the frame graph and the job system as they are; both have their own documents in `docs/`.
