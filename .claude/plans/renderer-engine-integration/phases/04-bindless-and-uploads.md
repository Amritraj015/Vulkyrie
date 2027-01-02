# Phase 4: Bindless and uploads

**Goal:** shaders reach any texture by number and any buffer by pointer. Per-frame data costs one addition. Large data
is copied to the GPU in the background, without ever making a frame wait.

**You'll see:** a textured quad, whose texture arrives a moment after the window opens.

**Needs first:** phase 3.

**Bugs fixed:** the `UploadRing` part of [12](../known-bugs.md#12-templates-that-dont-compile-once-used).

## Files

| Action | Files |
|---|---|
| Add | `tests/src/jobs/job_priority_tests.cpp`, `engine/renderer/shaders/shared/{gpu_ptr,bindless,packing}.slang`, `engine/renderer/common/uploader.cppm`, `engine/renderer/passes/quad_pass.cppm`, `engine/rhi/gpu_pointer.cppm`, `engine/core/types/shared_blob.cppm` |
| Change | `engine/jobs/{job,job_system}.*`, `docs/jobs/job_system.md`, `benchmarks/src/jobs/job_system_benchmarks.cpp`, `engine/vulkan/vulkan_{descriptor_heap,context,device_selection,pipeline_builder,command_list,types}.*`, `engine/renderer/common/{upload_ring,device,deletion_queue}.cppm`, `engine/rhi/{backend_concepts,device_creation_info}.cppm`, `engine/core/status_codes.cppm`, `cmake/Shaders.cmake`, the mocks |

## Steps

### 1. Turn on the features, and check for them

**Status: done**, 2027-01-01.

**Why this step is needed:** Vulkan only allows a feature if it was turned on when the device was created. The texture table
in step 2 and the shaders in step 5 use eight features that the engine doesn't turn on yet.

**What to do:**

1. **Read two features that `QueryDevice` doesn't read yet.** They belong to Vulkan 1.0, so they come from `core` and not
   from `f12`. Add `SampledImageDynamicIndexing` and `StorageImageDynamicIndexing` to `VulkanDeviceDescriptorCapabilities`
   (`vulkan_types.cppm`), print them in its `ToString` (`vulkan_types.cpp`), and fill them in `QueryDevice`
   (`vulkan_device_selection.cpp`):

   ```cpp
   di.SampledImageDynamicIndexing = core.shaderSampledImageArrayDynamicIndexing;
   di.StorageImageDynamicIndexing = core.shaderStorageImageArrayDynamicIndexing;
   ```

   `QueryDevice` already reads the other six.

2. **Add one row per feature to `kRequiredDeviceFeatures`** (`vulkan_device_selection.cpp`). A row both rejects a GPU without
   the feature and turns the feature on:

   | Feature | Vulkan version | Turn it on in | Check it in | Needed for |
   |---|---|---|---|---|
   | `shaderSampledImageArrayDynamicIndexing` | 1.0 | `chain.Core.features` | `caps.Descriptors.SampledImageDynamicIndexing` | Choosing a texture or sampler by a number that isn't a constant |
   | `shaderStorageImageArrayDynamicIndexing` | 1.0 | `chain.Core.features` | `caps.Descriptors.StorageImageDynamicIndexing` | The same for storage images |
   | `shaderInt64` | 1.0 | `chain.Core.features` | `caps.Features.ShaderInt64` | The 64-bit address in `GpuPtr<T>` |
   | `descriptorBindingPartiallyBound` | 1.2 | `chain.Vulkan12` | `caps.Descriptors.PartiallyBound` | Leaving slots of the table empty |
   | `descriptorBindingSampledImageUpdateAfterBind` | 1.2 | `chain.Vulkan12` | `caps.Descriptors.UpdateAfterBindSampledImages` | Adding a texture or sampler after the table was bound |
   | `descriptorBindingStorageImageUpdateAfterBind` | 1.2 | `chain.Vulkan12` | `caps.Descriptors.UpdateAfterBindStorageImages` | The same for storage images |
   | `descriptorBindingUpdateUnusedWhilePending` | 1.2 | `chain.Vulkan12` | `caps.Descriptors.UpdateUnusedWhilePending` | Changing an unused slot while the GPU still draws a frame |
   | `scalarBlockLayout` | 1.2 | `chain.Vulkan12` | `caps.Features.ScalarBlockLayout` | Shader structs with the same layout as in C++ |

   For example:

   ```cpp
   RequiredDeviceFeature{ "shaderInt64",
                          [](const VulkanDeviceCapabilities &caps) { return caps.Features.ShaderInt64; },
                          [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Core.features.shaderInt64; } },
   ```

3. **Remove the `descriptorBindingVariableDescriptorCount` row.** It only allows [the last binding of a
   set](https://docs.vulkan.org/refpages/latest/refpages/source/VkDescriptorBindingFlagBits.html) to have a variable size, and
   all three arrays in step 2 have a fixed size. Requiring it could reject a GPU for a feature that nothing uses.

4. **Require room for 65,536 textures.** Add `u32 MinimumBindlessTextures = 65'536;` to `DeviceRequirements`
   (`vulkan_types.cppm`). At the end of `MissingRequirements`, compare it with `Descriptors.MaxBindlessTextures`, which
   `QueryDevice` already fills:

   ```cpp
   if (requirements.MinimumBindlessTextures > capabilities.Descriptors.MaxBindlessTextures) {
       missing.push_back(std::format("{} bindless textures", requirements.MinimumBindlessTextures));
   }
   ```

5. **Update `tests/src/vulkan/device_selection_tests.cpp`:**
   - Add the eight features to `kFeatureCases` and remove the variable-size one. The order must be the same as in
     `kRequiredDeviceFeatures`.
   - Set the eight new values in `SuitableDevice`, and set `MaxBindlessTextures` to 65,536. Otherwise the tests reject their
     own GPU.
   - Test that 65,536 textures are enough and that 65,535 aren't.

**Don't require `shaderStorageImageArrayNonUniformIndexing`.** It lets each pixel use a different storage image. The only
storage images in this plan are the levels of phase 10's [depth
pyramid](10-hidden-objects-and-frame-budget.md#3-the-depth-pyramid), and each dispatch writes one level. Sampled images do
need their version of this feature, which the table already has.

Your GPU and the software driver support everything in this step.

### 2. The descriptor heap

**Status: done**, 2027-01-02.

**Why this step is needed:** shaders choose textures and samplers by number, so all of them must be in one table that stays
bound. `VulkanDescriptorHeap` is that table.

**What to do:**

1. **Add the settings** (`engine/rhi/device_creation_info.cppm`). Lower `MaxTextures` from 262,144 to 65,536, and add
   `u32 MaxStorageTextures{ 1024 };` after it. AMD's Linux driver keeps the table [in GPU memory that the CPU can
   write](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/amd/vulkan/radv_descriptor_pool.c), with 32 or 64 bytes
   per texture. At 64 bytes, 65,536 textures take 4 MB, and 262,144 would take 16 MB.

2. **Add three status codes** after `FailedToCreateVulkanSampler` (`engine/core/status_codes.cppm`):
   `FailedToCreateVulkanDescriptorSetLayout`, `FailedToCreateVulkanDescriptorPool` and
   `FailedToAllocateVulkanDescriptorSet`.

3. **Write `DescriptorSlots`** (`vulkan_descriptor_heap.cppm`), which assigns the slots of one array and never calls Vulkan, so
   its tests need no GPU:

   ```cpp
   explicit DescriptorSlots(u32 capacity);   // reserves the memory for the free slots
   [[nodiscard]] u32 Allocate();             // the slot that was freed last, or 0 if the array is full
   void Free(u32 slot);                      // ignores slot 0
   ```

   - Both functions are O(1) and never allocate memory.
   - **Slot 0 of each array is reserved for the fallback,** so `Allocate` never assigns it. Step 9 fills it.
   - `Free` must ignore slot 0. Every object that was created while the array was full has it, so freeing one of them would
     otherwise give the fallback's slot to another texture.

4. **Write `VulkanDescriptorHeap`.** It owns a set layout, a pool and one set, and has one `DescriptorSlots` per array:

   ```cpp
   explicit VulkanDescriptorHeap(VulkanContext *context);
   [[nodiscard]] StatusCode Initialize(const DeviceCreationInfo &info);
   void Release();
   [[nodiscard]] u32 AllocateTexture(VkImageView view);
   [[nodiscard]] u32 AllocateSampler(VkSampler sampler);
   [[nodiscard]] u32 AllocateStorageTexture(VkImageView view);
   void FreeTexture(u32 slot);
   void FreeSampler(u32 slot);
   void FreeStorageTexture(u32 slot);
   [[nodiscard]] VkDescriptorSetLayout Layout() const noexcept;
   ```

   | Binding | Descriptor type | Setting | GPU limit in `Descriptors` |
   |---|---|---|---|
   | 0 | `SAMPLED_IMAGE` | `MaxTextures` | `MaxBindlessTextures` |
   | 1 | `SAMPLER` | `MaxSamplers` | `MaxBindlessSamplers` |
   | 2 | `STORAGE_IMAGE` | `MaxStorageTextures` | `MaxBindlessStorageImages` |

   - The size of each array is the smaller of the setting and the GPU's limit, but at least 1. Buffers aren't in the table,
     because shaders reach them by address.
   - Every binding needs `UPDATE_AFTER_BIND`, `UPDATE_UNUSED_WHILE_PENDING` and `PARTIALLY_BOUND`.
     **`UPDATE_UNUSED_WHILE_PENDING` is what allows writing an unused slot while a frame in flight uses the set.**
     `UPDATE_AFTER_BIND` [only covers the
     time](https://docs.vulkan.org/refpages/latest/refpages/source/VkDescriptorBindingFlagBits.html) between binding the set
     and submitting the command buffer.
   - `UPDATE_AFTER_BIND` also needs `VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT` [on the
     layout](https://docs.vulkan.org/refpages/latest/refpages/source/VkDescriptorSetLayoutCreateInfo.html) and
     `VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT` [on the
     pool](https://docs.vulkan.org/refpages/latest/refpages/source/VkDescriptorSetAllocateInfo.html).
   - The functions take a view and not a `VulkanImage`, because phase 10's [depth
     pyramid](10-hidden-objects-and-frame-budget.md#3-the-depth-pyramid) needs one storage slot per mip.
   - Write textures with the layout of `ImageLayout::ShaderReadOnly` and storage textures with `ImageLayout::General`, both
     through `ToVkImageLayout`, which the barriers use too.
   - If an array is full, log it once and return slot 0 without writing anything.
   - Assert that only the thread that called `Initialize` allocates and frees.

5. **Let `VulkanContext` own the heap.** `Heap()` returns a reference and not a copy. `Initialize` creates the heap after the
   memory allocator, and the destructor releases it after the pipeline builder.

6. **Simplify `getOrCreateLayout`** (`vulkan_pipeline_builder.cpp`). The heap's layout always exists now, so remove
   `namesSetZero` and always pass one set layout.

7. **Add `tests/src/vulkan/descriptor_heap_tests.cpp`:**
   - Without a GPU: slots are reused in the right order, a full array returns slot 0, freeing slot 0 changes nothing, and
     nothing allocates memory.
   - With a GPU: the three bindings with their flags and sizes, each object is written into its own array, a full array
     writes nothing, and each failure of the driver returns its own status code.

### 3. Put textures and samplers in the heap

**Status: done**, 2027-01-02.

**Why this step is needed:** step 2 creates the table, but puts nothing in it. A texture or sampler needs a slot
from the moment it's created until the GPU has finished with it, so that shaders can find it by number.

**What to do:**

1. **Add `u32 StorageBindlessIndex{ kInvalidRendererIndex };` to `VulkanImage`** (`vulkan_types.cppm`), after `BindlessIndex`.
   Shaders can both sample and write the same image, and the two arrays assign their slots separately.

2. **Add the status code `DescriptorHeapFull`** after `FailedToAllocateVulkanDescriptorSet` (`engine/core/status_codes.cppm`).

3. **Take the slots at the end of `CreateImage`** (`vulkan_context.cpp`), once the view exists:

   ```cpp
   if (HasFlag(descriptor.Usage, TextureUsage::Sampled)) {
       image.BindlessIndex = mHeap.AllocateTexture(image.ImageViewHandle);
   }

   if (HasFlag(descriptor.Usage, TextureUsage::Storage)) {
       image.StorageBindlessIndex = mHeap.AllocateStorageTexture(image.ImageViewHandle);

       if (kFallbackDescriptorSlot == image.StorageBindlessIndex) {
           DestroyImage(image);

           return std::unexpected(StatusCode::DescriptorHeapFull);
       }
   }
   ```

   If the heap is full, a sampled image shows the fallback. A storage image has no fallback, so creating it must fail. The
   frame graph already drops a frame whose textures can't be created.

4. **Free the slots in `DestroyImage`,** before it destroys the view. Skip an index that is `kInvalidRendererIndex`: depth
   targets, and images that are only copied, never had a slot.

5. **Do the same for samplers.** `CreateSampler` always takes a slot, and `DestroySampler` always frees it. Say in the
   comments of all four functions that only the thread that called `Initialize` may call them.

6. **Change the message for a full heap** (`vulkan_descriptor_heap.cpp`) so that it only says which setting to raise. Not
   every array has a fallback.

7. **Update the tests:**
   - `resource_tests.cpp` checks that a new sampler has no slot. It must now check that it has one.
   - Add to `descriptor_heap_tests.cpp`: which descriptors each usage writes, destroying frees the slots, a full array of each
     kind, and that `DeletionQueue` keeps a slot until its frame comes round again.

**Rules that this step relies on:**

- **A descriptor names a layout, and the image must [be in that
  one](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDraw.html) when a shader reads it.** The heap names
  `ShaderReadOnly` for sampled images and `General` for storage images, so the [barriers of phase 3, step
  2](03-frame-graph-on-vulkan.md#2-barriers-that-name-real-resources) must change the image to that layout first.
- **`DestroyImage` frees the slots, so it may only run once the GPU has finished with the image.** `DeletionQueue` ensures
  that. `RendererImpl` also calls it directly for the headless image, but only after the GPU has finished. So a slot is
  never reused while a frame in flight can read it.
- **Images and samplers are created and destroyed on the main thread,** so that the heap's free lists need no lock. Vulkan
  itself [allows several threads to write different
  descriptors](https://docs.vulkan.org/refpages/latest/refpages/source/VkDescriptorBindingFlagBits.html) of one set at the
  same time, because of the flags from step 2.
- **Textures of every shape share one array.** Vulkan only requires the view to match the shader's declaration [when a
  shader reads it](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDraw.html). `bindless.slang` declares
  `Texture2D`, so the first shader that reads a cube map needs a second declaration for the same binding. Check then that
  Slang accepts it.

The fixed set of samplers comes in [phase 6](06-renderer-api-and-meshes.md#6-textures-and-materials), with `SamplerPreset`.
Until then, step 9's linear sampler is enough.

### 4. One pipeline layout

- Every pipeline uses the heap's set and 128 bytes of push constants visible to all stages. `getOrCreateLayout` shrinks
  to one layout, and the pipeline cache's key loses `PushConstantBytes`.
- `BindHeap` runs once per command list, right after `Begin`. The graph does it for each [group of
  passes](03-frame-graph-on-vulkan.md#6-parallel-recording-thats-correct), so passes can't forget.
- `BindHeap` needs the descriptor set, so add a getter for it to `VulkanDescriptorHeap`. Also add `Device::Heap()`, which
  returns the context's heap, and add the heap to the backend concept and the mocks.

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
- **Stay inside 128 MB of `DeviceUpload` memory in total,** this ring included. Your GPU has 256 MB that the CPU can
  write directly, and the driver uses some of it too. AMD gives [the same
  advice](https://gpuopen.com/learn/rdna-performance-guide/). When it's full, `CreateBuffer` falls back to `HostUpload`.
- Flush memory that isn't coherent before submitting (`vmaFlushAllocation`).

### 7. Job priorities

The next step starts jobs that copy 100 MB. Today a thread that waits for a job runs *any* other job meanwhile
(`JobSystem::Wait`), so the main thread could pick up one of those in the middle of a frame.

The [new functions](../api-design.md#job-priorities) take a `JobPriority`: `Frame`, `Simulation` or `Background`.

1. **Each worker gets one queue per priority.** A worker looks for `Frame` work in every queue first, its own and then
   the others', then for `Simulation`, then for `Background`.
2. **A waiting thread runs only jobs at least as urgent as the one it waits for.** This one rule covers every case: a
   `ParallelFor` in the frame runs only frame work, and a loading screen that waits for a background job helps with
   background jobs.
3. **A job inherits the priority of the job that creates it.** Outside jobs the default is `Frame`. The current priority
   is one value per thread, set around each job.
4. **A job can't depend on a less urgent one.** `AddDependency` asserts it in Debug. Rule 2 needs this: a thread waiting
   for the first job may not run the second, so nobody might.
5. **At most half of the workers run `Background` jobs at once,** at least one. `JobSystemConfig::MaxBackgroundWorkers`
   changes that. Otherwise 15 workers unpacking files would leave the frame's `ParallelFor` to the main thread alone. A
   job that a waiting thread runs because of rule 2 doesn't count.

**Why priorities add no new way to lock up.** Follow any waiting thread to the job it waits for. That job is queued, or
waits for others, or runs on a thread that is waiting itself. Rule 4 keeps every step of that chain at least as urgent,
and the chain ends at a queued job. The last thread in the chain is allowed to run it, by rule 2.

**Three details to get right:**

- **When the pools for jobs or dependencies are full, the creating thread runs other jobs too.** Limit those by its own
  priority, or the main thread picks up background work there.
- **A worker decides whether to sleep by asking for work it may take.** With the limit in rule 5 reached, queued
  background jobs don't count as work, or it would spin.
- **Finishing a `Background` job wakes one worker if more are queued.** Its own worker may turn to frame work next, and
  the others are asleep because of the limit.

**The cost:** one more byte in `Job`, which has room for it, and one comparison when a job starts. A frame job is
pushed, popped and stolen as before. A worker with nothing to do looks through three times as many queues before it
sleeps. The queues take 3 MB for 16 threads instead of 1. Run the job benchmarks before and after: frame jobs shouldn't
get slower.

With no workers, every job still runs at once on the calling thread, in the same order as today.

Update `docs/jobs/job_system.md`: the public functions, "Dispatch", "`Wait`: assisting instead of blocking" and "Idle
workers".

### 8. `Uploader`: data that stays

```cpp
struct UploadTicket final { u64 Value = 0; };     // on the transfer queue's timeline

UploadTicket UploadBuffer(const typename B::Buffer &target, u64 offset, SharedBlob data);
UploadTicket UploadImage(const typename B::Image &target, std::span<const SharedBlob> mips);
[[nodiscard]] bool IsComplete(UploadTicket ticket) const;
void Flush();                                      // once per frame, main thread
void WaitForAll();                                 // blocks; for loading screens, tools and tests
```

1. **Cut every item into pieces of at most 1 MB.** Buffers are cut anywhere; images between rows of blocks. A 4096×4096
   BC7 texture is 22 MB with its mips, and copying that in one go would take most of a frame by itself.
2. Reserve space for the piece in a 64 MB staging ring. If it's full, the piece waits in a queue until the GPU has
   finished with older space. **Never block the main thread for it.**
3. A `Background` job copies the piece in.
4. `Flush` records copy commands for the pieces whose jobs have finished, oldest item first, **at most 4 MB per frame**,
   and submits them on the transfer queue. That's still the main thread: one thread per queue.
5. The ticket holds the value of the item's last piece. When the transfer queue's timeline passes it, the item is ready.
   Items become ready in the order they were queued.

**4 MB per frame is 1.2 GB per second at 300 FPS.** It's a setting, `UploadBytesPerFrame`. `Uploader::WaitForAll`
ignores the limit and blocks until everything is on the GPU: a loading screen has no frame rate to protect. Phase 6
makes it public as `Renderer::WaitForUploads`.

**Move the transfer role off the graphics queue.** On your RX 6900 XT no queue family is for copying alone, so
`AssignQueueFamilies` gives transfer the graphics family, and every copy would sit in the middle of a frame's drawing.
Choose in this order: a family for copying alone, a compute family without graphics, then the graphics family. A compute
family [can always copy](https://docs.vulkan.org/guide/latest/queues.html), even where Vulkan 1.3 lets it not say so.
`SupportsAsyncTransfer` becomes true whenever the chosen family isn't the graphics one. `HasDedicatedTransferQueue`
keeps its meaning: a family for copying alone.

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

### 9. The textured quad

Four vertices reached by `GpuPtr`, one texture, both uploaded with `Uploader`. Until they're ready, nothing draws and
the texture is the fallback.

**Fill slot 0 of the textures and samplers here,** because this is the first step that can upload pixels and the first one
whose shaders sample a texture:

- The texture is a magenta and black checkerboard, and the sampler is linear. An index of 0 in a zeroed struct then shows
  something obviously wrong. Wait for the checkerboard's upload at startup, so that it's ready before the first frame.
- In Debug, `FreeTexture` overwrites the freed slot with the fallback, so using a freed texture is visible at once.
- Storage textures need no fallback, because only the engine's own passes use them. Slot 0 stays empty there, so those
  passes must never use it.

First make the triangle read its colour from a buffer whose address arrives in a push constant. It tests steps 1, 4 and
5 alone, before uploads are involved.

## Common mistakes

| Mistake | Result |
|---|---|
| Freeing a table slot immediately | A frame in flight shows the wrong texture for one frame |
| `float3` in a struct without the scalar layout flag | Every field after it is off by 4 bytes |
| Trusting `IsComplete` without the GPU wait | Works on your GPU, garbage on another |
| Reading from `UploadAllocation::Cpu` | 100 times slower than writing. It isn't cached |
| Updating descriptors on a worker | A data race in the heap's free lists, which the validation layer can't see |
| Blocking when staging is full | Loading a level freezes the window |
| Submitting a whole texture's copy at once | One slow frame per texture |
| Starting a long job without a priority | It's `Frame`, so the main thread may run it in the middle of a frame |

## Cost

| Change | Cost | Allocates | Debug cost |
|---|---|---|---|
| Table slot | O(1) | No | One extra descriptor write on free |
| `UploadRing::Allocate` | One atomic add | No | One comparison |
| Queuing an upload | O(pieces) on the main thread, plus a job for each | One small object | None |
| `Flush` | O(pieces finished), at most 4 MB | No | None |
| Job priorities | One byte and one comparison per job | No | An assert per dependency |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/common/upload_ring_tests.cpp` | Alignment, exact fit, overflow, slots don't overlap, 16 threads allocating at once |
| `tests/src/jobs/job_priority_tests.cpp` | Urgent jobs run first; a thread waiting for a frame job never runs a background one, for 1, 2 and 15 workers; a thread waiting for a background job does; children inherit, also through `ParallelFor`; the limit holds, and is exempt for waiters; a full job pool doesn't make the main thread run background work; nested waits at every mix of priorities finish; no workers: same order as without priorities; a dependency on a less urgent job asserts |
| `tests/src/vulkan/device_selection_tests.cpp` | Add: each feature from step 1 is required and turned on; 65,536 bindless textures are enough and 65,535 aren't; transfer prefers copying alone, then compute without graphics, then graphics; the RX 6900 XT's five families give the compute one |
| `tests/src/renderer/common/uploader_tests.cpp` | Full ring waits; an item larger than the ring; pieces cover every byte once, for buffers and for each block size; never more than the limit per frame; order of values; ready only after the last piece; the owner is released after the last copy, and not before |
| `tests/src/vulkan/descriptor_heap_tests.cpp`, partly `[gpu]` | Allocate, free, reuse order, full, slot 0 reserved and never freed, no allocations, array sizes, bindings and flags, what is written for each object, driver failures, the slots of images and samplers, a full heap, no reuse while a frame is in flight |
| `tests/src/renderer/shaders/shader_rules_tests.cpp` | No raw pointers or direct table access in shaders |
| `tests/src/vulkan/upload_tests.cpp` `[gpu]` | Random bytes go up and come back equal, for buffers and for each texture format; 1,000 small uploads; one of 200 MB, during which no frame takes more than twice as long as without it |
| `tests/src/vulkan/bindless_tests.cpp` `[gpu]` | Two textures chosen per pixel; destroying one while a frame uses it |
| Golden image | `textured_quad.png`, `fallback_texture.png` |

Run the `[gpu]` tests once with GPU-assisted validation: it catches bad table indices and addresses.

## Done when

- [ ] The triangle reads its colour from a buffer through a push constant
- [ ] A quad draws with a texture uploaded on the transfer queue, with the window responsive throughout
- [ ] There's one pipeline layout
- [ ] On the RX 6900 XT, uploads run on the compute family's queue, not on the graphics queue
- [ ] The job benchmarks are no slower than before, with both results recorded here
- [ ] Validation, synchronisation and GPU-assisted runs report nothing
