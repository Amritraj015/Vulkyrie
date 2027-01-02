# Portability

How the backend interface maps to Direct3D 12 and Metal, what was tested, and how to add a backend.

**Only Vulkan is built in this plan.** This document keeps the interface honest while that happens. The real proof is a
small second backend that draws a triangle, which I suggest writing after phase 6.

## What was tested

I compiled a vertex shader that reads its instance, mesh and vertices through `GpuPtr<T>`, with `slangc` 2026.8, the
version in your Vulkan SDK. The output was generated; only the SPIR-V was run through a validator, and none of it was
run on a GPU.

| Finding | Consequence |
|---|---|
| One 8-byte `GpuPtr<T>` compiles for SPIR-V, HLSL (shader model 6.8) and Metal | No shader changes when a backend is added |
| The SPIR-V needs the `Int64` capability | Vulkan must enable `shaderInt64`. It doesn't today |
| The SPIR-V fails validation unless scalar block layout is allowed: a `float3` array has a stride of 12 | Vulkan must enable `scalarBlockLayout`. It doesn't today |
| `SV_StartInstanceLocation` is rejected for Metal | Shaders call one helper, `InstanceIndex()`, that differs per target |
| `SV_VertexID` is the vertex index **minus** the draw's base vertex | Draws always use a base vertex of 0 and reach a mesh through its pointer, so all APIs agree |
| A second type, `GpuRWPtr<T>`, that writes and adds atomically compiles for all three too, and its SPIR-V is valid. I used it in the shader that [chooses objects](phases/06-renderer-api-and-meshes.md#9-let-the-gpu-choose-what-to-draw) | Nothing in phases 6 and 10 is Vulkan-only |
| `slangc` exits with an error code on failure, and `-depfile` lists every imported file | Shader builds can fail the build, and rebuild when an include changes |

Your RX 6900 XT and the software driver (llvmpipe) both report the two missing features, plus everything else this plan
requires.

## `GpuPtr<T>`

`engine/renderer/shaders/shared/gpu_ptr.slang` (new):

```hlsl
/// An address in GPU memory. The bits mean something different on each API; only this file knows what.
public struct GpuPtr<T>
{
    uint2 Bits;

    public T Load(uint index)
    {
#if defined(VE_TARGET_SPIRV)
        return ((T*)(uint64_t(Bits.x) | (uint64_t(Bits.y) << 32)))[index];
#else
        return HeapBuffers[Bits.x].Load<T>(Bits.y + index * sizeof(T));   // table index, byte offset
#endif
    }
}
```

`GpuRWPtr<T>`, in the same file, has `Store(index, value)`, and `AtomicAdd` for `uint`. On Direct3D 12 it uses a second
table of writable buffers. It arrives in phase 6 with the first compute pass.

Slang documents pointers for [SPIR-V, C++ and
CUDA](https://docs.shader-slang.org/en/latest/external/slang/docs/user-guide/03-convenience-features.html) only, so **a
raw `T*` anywhere else in a shader makes it Vulkan-only.** A test searches the shader folder for them.

On Direct3D 12, reading a struct this way loads all its members. Add a `LoadField` function there if a profile shows it
matters.

## How operations map

| Engine | Vulkan 1.3 | Direct3D 12 | Metal |
|---|---|---|---|
| `Queue::Submit`, `WaitValue` | Timeline semaphore | `ID3D12Fence`, a `u64` that only goes up | `MTLSharedEvent`, the same |
| `Swapchain::AcquireWait`, `PresentSignal` | Binary semaphores | Nothing. Returns a null entry, which `Submit` skips | Same |
| `EmitBarriers` | `vkCmdPipelineBarrier2` | [Enhanced barriers](https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html): sync, access and layout, like ours | Fences, or automatic tracking (`kHasExplicitBarriers = false`) |
| Discarding a reused texture: `Before.Layout` is `Undefined` | Transition from `UNDEFINED` | Barrier from `LAYOUT_UNDEFINED` with the discard flag | Load action `dontCare` |
| `BeginRendering` | `vkCmdBeginRendering` | `BeginRenderPass`, or `OMSetRenderTargets` | A render command encoder |
| `BindPipeline`, `SetViewport`, `SetScissor`, `Draw` | The `vkCmd` function of the same name | `SetPipelineState`, `RSSetViewports`, `RSSetScissorRects`, `DrawInstanced` | Functions of the render command encoder |
| `WriteTimestamp`, `TimestampPool` | `vkCmdWriteTimestamp2` at `ALL_COMMANDS` into a query pool, which the CPU reads and resets | [`EndQuery`, then `ResolveQueryData`](https://learn.microsoft.com/en-us/windows/win32/direct3d12/queries) into memory the CPU reads. Always [the time when all earlier work has finished](https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing). Nothing to reset | A counter sample buffer, only on GPUs that have it |
| `BeginLabel`, `EndLabel` | `vkCmdBeginDebugUtilsLabelEXT`, `vkCmdEndDebugUtilsLabelEXT` | [`PIXBeginEvent`, `PIXEndEvent`](https://devblogs.microsoft.com/pix/winpixeventruntime/) | `pushDebugGroup`, `popDebugGroup` |
| `BindHeap` | One descriptor set | `SetDescriptorHeaps`; shaders use [`ResourceDescriptorHeap[]`](https://microsoft.github.io/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.html) | An argument buffer |
| `PushConstants` | Push constants: [at least 128 bytes on 1.3, 256 on 1.4](https://docs.vulkan.org/spec/latest/chapters/limits.html) | Root constants: [64 DWORDs in total](https://learn.microsoft.com/en-us/windows/win32/direct3d12/root-signature-limits), one per 4 bytes | `setBytes` |
| `DrawIndexedIndirectCount` | `vkCmdDrawIndexedIndirectCount` | `ExecuteIndirect` | Indirect command buffer |
| `DispatchIndirect` | `vkCmdDispatchIndirect` | `ExecuteIndirect` | `dispatchThreadgroups` with an indirect buffer |
| `ClearBuffer` | `vkCmdFillBuffer` | `ClearUnorderedAccessViewUint`, or a copy from a buffer of zeros | `fill` on a blit encoder |
| Mesh shaders | `VK_EXT_mesh_shader` | [Up to 256 vertices and 256 primitives](https://microsoft.github.io/DirectX-Specs/d3d/MeshShader.html) | Object and mesh shaders |
| Memory | VMA | D3D12MA, from the same authors | Heaps |
| `CopyBufferToImage` | Any row length | Rows aligned to [256 bytes, starts to 512](https://learn.microsoft.com/en-us/windows/win32/direct3d12/upload-and-readback-of-texture-data) | Any row length |
| Y direction | The backend flips it | Already up | Already up |

The Metal column is from general knowledge, not checked against Apple's documentation. Check it before starting a Metal
backend.

## Limits to stay inside

The smallest limit among the three APIs is the engine's limit.

| Limit | Engine value | Set by |
|---|---|---|
| Push constants | 128 bytes | Vulkan 1.3's guaranteed minimum |
| Textures in the table | 65,536 required, and the default. `MaxTextures` can raise it | Direct3D 12's heap holds [1,000,000](https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-support) |
| Samplers | 256 | Direct3D 12 allows 2,048 |
| Meshlet | 64 vertices, 124 triangles at most | Fits every vendor's limits |
| GPU memory the CPU writes directly | 128 MB in total | PCs without Resizable BAR offer 256 MB, such as yours today |
| Draws in one indirect call | The device's `maxDrawIndirectCount` | Vulkan. Longer lists are split |
| Compute group | 128 threads | Vulkan's guaranteed minimum |

## Rules for keeping it portable

1. **Copies and barriers never go inside `BeginRendering`…`EndRendering`.** Metal can't express it.
2. **Never read a swapchain image back or write it from a compute shader.** Not every API allows it. Tonemap draws to
   it.
3. **The window image may differ in format.** Use `Swapchain::ImageFormat()`, never a constant.
4. **A new `Context` or `CommandList` function goes into the concept, the mocks and the table above in one commit.**
5. **An optional feature is a capability with a working alternative**, such as indexed draws where there are no mesh
   shaders.

## Adding a backend

1. Add a value to `GraphicsAPI` (`engine/core/graphics_api.cppm`) and to `ShaderTarget`
   (`engine/rhi/shader_types.cppm`).
2. Create `engine/<api>/` with one public module, its factory, and make everything else private. Follow "Adding a
   library" in [docs/architecture.md](../../../docs/architecture.md).
3. Write the trait struct. `static_assert(RendererBackend<...>)` lists what's missing.
4. Implement in this order, so something is always testable: context, buffers, queue, windowless clear, images, readback
   (golden images now work), pipelines, barriers, swapchain, uploads, indirect draws.
5. Instantiate `RendererImpl` and every renderer template explicitly in the factory's `.cpp`.
6. Add the case to `CreateRenderer` (`engine/application/engine.cpp`) and the PRIVATE link.
7. Add the shader target to `vulkyrie_add_shaders` (`cmake/Shaders.cmake`).
8. Run the renderer tests tagged `[gpu]` on it. They compare with the same golden images as Vulkan.

**Expect to change** only the new library, those four small lists, and `gpu_ptr.slang`. Needing to edit a pass means the
interface leaked; fix the interface.
