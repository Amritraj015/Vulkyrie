# Phase 4: Bindless and uploads

**Goal:** shaders reach any texture by number and any buffer by pointer. Per-frame data costs one addition. Large data
is copied to the GPU in the background.

**You'll see:** a textured quad, whose texture arrives a moment after the window opens.

**Needs first:** phase 3.

**Bugs fixed:** the `Device::Heap` and `UploadRing` parts of
[12](../known-bugs.md#12-templates-that-dont-compile-once-used).

## Files

| Action | Files |
|---|---|
| Add | `engine/renderer/shaders/shared/{gpu_ptr,bindless,packing}.slang`, `engine/renderer/common/uploader.cppm`, `engine/renderer/passes/quad_pass.cppm`, `engine/rhi/gpu_pointer.cppm`, `engine/core/types/shared_blob.cppm` |
| Change | `engine/vulkan/internal/vulkan_{descriptor_heap,context,device_selection,pipeline_builder,command_list,types}.*`, `engine/renderer/common/{upload_ring,device,deletion_queue}.cppm`, `engine/rhi/backend_concepts.cppm`, `cmake/Shaders.cmake`, the mocks |

## Steps

### 1. Turn on the features, and check for them

Add rows to phase 1's feature table:

| Feature | For |
|---|---|
| `descriptorBindingPartiallyBound` | Table entries may be empty |
| `descriptorBindingSampledImageUpdateAfterBind`, `…StorageImageUpdateAfterBind` | Adding a texture while frames are in flight |
| `descriptorBindingUpdateUnusedWhilePending` | The same |
| `shaderStorageImageArrayNonUniformIndexing` | Each pixel may use a different texture. The sampled version is already on |
| **`shaderInt64`** | `GpuPtr<T>`. My test shader's SPIR-V declares it |
| **`scalarBlockLayout`** | Shader structs laid out like C++ ones. The same shader fails validation without it |

Your GPU and the software driver report all of them. A device without them is rejected by name.

Also require at least 65,536 update-after-bind sampled images: add `MinimumBindlessTextures` to `DeviceRequirements` and
check it against `Descriptors.MaxBindlessTextures` in `MissingRequirements`.

### 2. The descriptor heap

`VulkanDescriptorHeap` is empty today.

- One descriptor set: binding 0 is sampled images, binding 1 samplers, binding 2 storage images. Buffers aren't in it;
  they're reached by address.
- Create the set layout with `UPDATE_AFTER_BIND` and `PARTIALLY_BOUND`. Size each array as the smaller of the engine's
  limit and the device's.
- Slots come from a free list. `Allocate()` and `Free()` are O(1).

```cpp
[[nodiscard]] u32 AllocateTexture(const VulkanImage &image);
void FreeTexture(u32 index);           // only DeletionQueue calls this
[[nodiscard]] VkDescriptorSetLayout Layout() const noexcept;
```

- **Slot 0 of each array is the fallback:** a magenta and black checkerboard, and a linear sampler. An index of 0 in a
  zeroed struct then shows something obviously wrong instead of crashing.
- In Debug, freed texture slots are overwritten with the fallback, so using a freed texture is visible at once.
- `VulkanContext::Heap()` returns a reference, and `Device::Heap()` calls it by that name.
- The heap is full: log once, return slot 0.

### 3. Put textures and samplers in the heap

- `CreateImage` with `TextureUsage::Sampled` writes the descriptor and stores its index in `BindlessIndex`. `Storage`
  does the same for the storage array.
- `CreateSampler` does the same. Create the fixed set of samplers at startup.
- **`DestroyImage` frees the slot, and only `DeletionQueue` calls `DestroyImage`.** So a slot is never reused while a
  frame in flight can read it.
- Descriptor writes happen on the main thread. Vulkan doesn't allow two threads to update one set at once.

### 4. One pipeline layout

- Every pipeline uses the heap's set and 128 bytes of push constants visible to all stages. `getOrCreateLayout` shrinks
  to one layout, and the pipeline cache's key loses `PushConstantBytes`.
- `BindHeap` runs once per command list, right after `Begin`. The graph does it, so passes can't forget.

### 5. Shared shader code

`gpu_ptr.slang` is in [portability.md](../portability.md#gpuptrt). `bindless.slang`:

```hlsl
[[vk::binding(0, 0)]] Texture2D<float4> Textures[];
[[vk::binding(1, 0)]] SamplerState Samplers[];

public float4 SampleTexture(uint textureIndex, uint samplerIndex, float2 uv)
{
    return Textures[NonUniformResourceIndex(textureIndex)].Sample(Samplers[NonUniformResourceIndex(samplerIndex)], uv);
}
```

- **Shaders never index `Textures` directly.** Without `NonUniformResourceIndex`, neighbouring pixels with different
  materials can read each other's texture. It looks right in most scenes, which is what makes it dangerous.
- `GpuPointer` (`engine/rhi/gpu_pointer.cppm`) is the C++ side of `GpuPtr<T>`: 8 bytes that only shaders read.
- A test searches the shader folder for `NonUniformResourceIndex`, `Textures[` and raw pointer types outside these two
  files.

### 6. `UploadRing`: data that changes every frame

One CPU-visible buffer of `kFramesInFlight × bytesPerFrame` (start with 16 MB per frame). `DeviceUpload` memory, falling
back to `HostUpload`.

```cpp
struct UploadAllocation final {
    std::span<std::byte> Cpu;      // write only
    GpuPointer Gpu;
    u64 Offset;
};

[[nodiscard]] UploadAllocation Allocate(usize size, usize alignment = 16);   // any thread
template <typename T> [[nodiscard]] GpuPointer Write(std::span<const T> items);
```

- `Allocate` is an atomic add on the cursor. To align safely with several threads, round the size up to 16 and keep
  every allocation 16-aligned; a larger alignment adds padding inside its own allocation.
- `BeginSlot(slot)` resets that slot's cursor, after the wait.
- **Out of space:** assert in Debug with the peak size. In Release, return an allocation from a spare buffer that goes
  to the deletion queue, and log once. Nothing breaks, and the log says what to raise.
- Record the peak in `RendererStatistics`.
- Flush memory that isn't coherent before submitting (`vmaFlushAllocation`).

### 7. `Uploader`: data that stays

```cpp
struct UploadTicket final { u64 Value = 0; };     // on the transfer queue's timeline

UploadTicket UploadBuffer(const typename B::Buffer &target, u64 offset, SharedBlob data);
UploadTicket UploadImage(const typename B::Image &target, std::span<const SharedBlob> mips);
[[nodiscard]] bool IsComplete(UploadTicket ticket) const;
void Flush();                                      // once per frame, main thread
```

1. Reserve space in a 64 MB staging ring. If it's full, the request waits in a queue until the GPU has finished with
   older space. **Never block the main thread for it.** A single item larger than the ring gets its own temporary
   buffer.
2. A job copies the data in.
3. `Flush` records copy commands for every item whose job has finished, and submits them on the transfer queue. That's
   still the main thread: one thread per queue.
4. When the transfer queue's timeline passes the ticket's value, the item is ready.

**The graphics queue must wait on the transfer queue's timeline even when the CPU has already seen it complete.** The
CPU's check says the copy is done; only a GPU wait makes the data visible to graphics. Each graphics submit waits for
the highest value among items that became ready. It's already reached, so it never delays anything.

```cpp
const std::array waits{ image.AcquireWait(), transfer.TimelineWait(mLastReadyUpload) };
```

**Images:** the transfer queue changes the layout to `TransferDestination`, copies, then changes it to `ShaderReadOnly`.
That last barrier's second half names no stage, because shader stages don't exist on a transfer queue. The timeline wait
does the rest.

**Queue families:** when transfer and graphics are different families, create uploaded resources with
`VK_SHARING_MODE_CONCURRENT`. Transferring ownership is the alternative; it needs a matching pair of barriers on both
queues. Concurrent is simpler. Measure before changing it.

**Alignment** comes from `B::kTextureOffsetAlignment` and `B::kTextureRowAlignment`, not from numbers in this file.

### 8. The textured quad

Four vertices reached by `GpuPtr`, one texture, both uploaded with `Uploader`. Until they're ready, nothing draws and
the texture is the fallback.

First make the triangle read its colour from a buffer whose address arrives in a push constant. It tests steps 1, 4 and
5 alone, before uploads are involved.

## Common mistakes

| Mistake | Result |
|---|---|
| Freeing a table slot immediately | A frame in flight shows the wrong texture for one frame |
| `float3` in a struct without the scalar layout flag | Every field after it is off by 4 bytes |
| Trusting `IsComplete` without the GPU wait | Works on your GPU, garbage on another |
| Reading from `UploadAllocation::Cpu` | 100 times slower than writing. It isn't cached |
| Updating descriptors on a worker | A data race the validation layer reports only sometimes |
| Blocking when staging is full | Loading a level freezes the window |

## Cost

| Change | Cost | Allocates | Debug cost |
|---|---|---|---|
| Table slot | O(1) | No | One extra descriptor write on free |
| `UploadRing::Allocate` | One atomic add | No | One comparison |
| Queuing an upload | O(1) on the main thread, plus a job | One small object | None |
| `Flush` | O(items finished) | No | None |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/common/upload_ring_tests.cpp` | Alignment, exact fit, overflow, slots don't overlap, 16 threads allocating at once |
| `tests/src/renderer/common/uploader_tests.cpp` | Full ring waits; oversized item; order of values; the owner is released after the copy, and not before |
| `tests/src/vulkan/descriptor_heap_tests.cpp` | Allocate, free, reuse order, full, slot 0 reserved |
| `tests/src/renderer/shaders/shader_rules_tests.cpp` | No raw pointers or direct table access in shaders |
| `tests/src/vulkan/upload_tests.cpp` `[gpu]` | Random bytes go up and come back equal, for buffers and for each texture format; 1,000 small uploads; one of 200 MB |
| `tests/src/vulkan/bindless_tests.cpp` `[gpu]` | Two textures chosen per pixel; destroying one while a frame uses it |
| Golden image | `textured_quad.png`, `fallback_texture.png` |

Run the `[gpu]` tests once with GPU-assisted validation: it catches bad table indices and addresses.

## Done when

- [ ] The triangle reads its colour from a buffer through a push constant
- [ ] A quad draws with a texture uploaded on the transfer queue, with the window responsive throughout
- [ ] There's one pipeline layout
- [ ] Validation, synchronisation and GPU-assisted runs report nothing
