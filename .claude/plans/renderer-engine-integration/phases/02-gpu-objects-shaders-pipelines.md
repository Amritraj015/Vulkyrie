# Phase 2: GPU objects, shaders and pipelines

**Goal:** every GPU object is created and destroyed in one place, shaders compile as part of the build, and pipelines
come from a cache that survives restarts.

**You'll see:** the same triangle. Change its shader, build, and it changes. The second start is faster than the first.

**Needs first:** phase 1.

**Bugs fixed:** the `ShaderModuleCache` part of [12](../known-bugs.md#12-templates-that-dont-compile-once-used),
[15](../known-bugs.md#15-default-textures-are-estimated-at-zero-bytes),
[16](../known-bugs.md#16-the-transient-registry-reserves-17-mb),
[19](../known-bugs.md#19-pipelinecache-trusts-the-hash).

## Files

| Action | Files |
|---|---|
| Add | `cmake/Shaders.cmake`, `engine/renderer/shaders/triangle.slang`, `engine/renderer/shaders/shader_library.{cppm,cpp}`, `engine/renderer/math/projection.cppm`, `tests/src/support/golden_image.{cppm,cpp}` ([golden images](../testing.md#golden-images)) |
| Change | `engine/vulkan/vulkan_{types,context,pipeline_builder}.*`, `engine/rhi/{backend_concepts,resource_types,shader_types,pipeline_types}.cppm`, `engine/renderer/common/{shader_module_cache,pipeline_cache,device}.cppm`, the mocks, `vcpkg.json` |
| Delete | The checked-in `.spv` files, the shader copy steps at the end of `editor/CMakeLists.txt` and `tests/CMakeLists.txt`, `triangle.slang` in the sandbox, `engine/renderer/shaders/glsl/` (ask Raj first, who keeps old shaders for reference), `shader_compiler.{cppm,cpp}` (its job moves to the `shader_compiler` library in phase 7) |

## Steps

### 1. Give the empty types real members

**Status: done**, 2026-12-25.

The members of `VulkanBuffer` and `VulkanSampler`:

```cpp
struct VulkanBuffer final {
    VkBuffer BufferHandle{ VK_NULL_HANDLE };
    VmaAllocation BufferAllocation{ VK_NULL_HANDLE };
    std::byte *Mapped{ nullptr };          // null unless the CPU can access it
    VkDeviceAddress Address{ 0 };          // 0 unless created with BufferUsage::DeviceAddress
    u64 Size{ 0 };
};

struct VulkanSampler final {
    VkSampler SamplerHandle{ VK_NULL_HANDLE };
    u32 BindlessIndex{ kInvalidRendererIndex };
};
```

Both must stay trivially copyable; the concept checks.

### 2. Create buffers

**Status: done**, 2026-12-26.

`CreateImage` and `DestroyImage` come from [phase 1, step
7](01-foundation-and-frame-loop.md#7-move-the-swapchain-and-depth-image-into-rendererimpl).

- `CreateBuffer`: `vmaCreateBuffer`. Map it for its whole life when the memory domain is CPU-visible.
  `Mapped` is null for `DeviceLocal`, and never null for the other three.
- `DestroyBuffer`: `vmaDestroyBuffer`. A null buffer is ignored.

| `MemoryDomain` | VMA flags |
|---|---|
| `DeviceLocal` | `AUTO_PREFER_DEVICE` |
| `HostUpload` | `AUTO_PREFER_HOST` + `HOST_ACCESS_SEQUENTIAL_WRITE` + `MAPPED` |
| `HostReadback` | `AUTO` + `HOST_ACCESS_RANDOM` + `MAPPED` |
| `DeviceUpload` | `AUTO_PREFER_DEVICE` + `HOST_ACCESS_SEQUENTIAL_WRITE` + `MAPPED` |

- **`HostUpload` must not use plain `AUTO`.** For a buffer the GPU reads directly, such as a uniform or storage buffer,
  `AUTO` prefers the GPU memory that the CPU can write to. There may be only 256 MB of it, and [phase 4, step
  6](04-bindless-and-uploads.md#6-uploadring-data-that-changes-every-frame) keeps it for `DeviceUpload`.
- **`DeviceUpload` must not set `HOST_ACCESS_ALLOW_TRANSFER_INSTEAD`.** With it, VMA may choose memory the CPU can't
  see, and `Mapped` would be null. Phase 4's `UploadRing` and [phase 6's
  `MirroredBuffer`](06-renderer-api-and-meshes.md#4-mirroredbuffert-mesh-and-material-records) write straight through
  `Mapped`. Without it, VMA falls back to system memory when the CPU-writable GPU memory is full. The GPU reads that more
  slowly, but the CPU can always write it.
- VRAM is already reported to the `GpuVram` tag through VMA's callbacks. Extend phase 1's test, that it returns to zero
  after shutdown, to buffers.

### 3. Samplers, shader modules, pipelines

**Status: done**, 2026-12-26.

- `CreateSampler`: anisotropic filtering is on when `MaxAnisotropy` is above 1, and capped at what the GPU allows.
  `BindlessIndex` stays unset until phase 4.
- `CreateShaderModule`: rejects a blob with no bytes, a size that isn't a multiple of 4, or no entry point name.
- `Create*Pipeline` go through `VulkanPipelineBuilder`. The builder owns the layouts, so `DestroyPipeline` never destroys one.
- **Who turns shader keys into modules?** `PipelineCache`. A pipeline description holds keys, but the builder needs
  modules. The cache looks them up in `ShaderModuleCache` and passes them in ([step
  8](#8-finish-the-caches)), so the concept has
  `CreateGraphicsPipeline(descriptor, std::span<const ShaderModule>)` and
  `CreateComputePipeline(descriptor, const ShaderModule &)`. The context never needs to know the cache.
- `ShaderBlob` and `VulkanShaderModule` carry the entry point name, because Slang files here hold several entry points and
  are compiled with `-fvk-use-entrypoint-name`. The name isn't copied: whoever creates the blob keeps it alive for as long
  as the module.

### 4. Memory requirements

**Status: done**, 2026-12-26.

`GetBufferMemoryRequirements` uses `vkGetDeviceBufferMemoryRequirements`, as the image version uses its counterpart.
Both answer from a description without creating anything.

### 5. Destroy everything, name everything

- Implement every other `Destroy*`. Destroying a null handle does nothing.
- Every `Create*` takes a name and calls `SetDebugName`, which works in every build, with validation on or off. It costs
  about 0.1 µs per object in Release and 0.6 µs in Debug (RX 6900 XT), including freeing the name with the object.
  **Name an object once, when it's created**: the driver allocates a copy each time, so naming every frame would break
  the no-allocation rule.
- In Debug, count live objects per type. Shutdown logs any that remain, by name.

### 6. Compile shaders during the build

`cmake/Shaders.cmake`:

```cmake
# vulkyrie_add_shaders(<target> SOURCES <file.slang>...)
# Compiles every entry point of each file to SPIR-V beside the target's binary.
add_custom_command(
    OUTPUT ${output}
    COMMAND ${SLANGC} ${source}
            -target spirv -profile spirv_1_6
            -fvk-use-entrypoint-name -fvk-use-scalar-layout -matrix-layout-column-major
            -DVE_TARGET_SPIRV
            -I ${shader_include_dir}
            -depfile ${output}.d -reflection-json ${output}.json
            $<$<CONFIG:Debug>:-g> $<IF:$<BOOL:${VULKYRIE_UNOPTIMIZED_SHADERS}>,-O0,-O2>
            -o ${output}
    DEPENDS ${source}
    DEPFILE ${output}.d
    COMMENT "Compiling ${name}"
    VERBATIM)
```

- **Shaders are optimised in Debug builds too.** The Debug build has its own [speed
  target](../README.md#the-speed-target), and the GPU does most of the work. `-g` stays on, so RenderDoc still shows the
  source. Set the CMake option `VULKYRIE_UNOPTIMIZED_SHADERS` (off by default) while stepping through a shader, when
  optimised code would skip lines.
- `-depfile` lists the source and every imported file, so editing a shared file rebuilds what uses it. I tested both
  that and that `slangc` returns an error code, which stops the build.
- **Get `slangc` from vcpkg** (`shader-slang`, which installs it under `tools/shader-slang`), so everyone compiles with
  one version. Your Vulkan SDK's copy is newer.
- Copy the outputs next to each app and the tests.
- Check generated SPIR-V with `spirv-val --target-env vulkan1.3 --scalar-block-layout` when it's installed.
- Shaders move to `engine/renderer/shaders/`: they belong to the renderer, not to the sandbox.

### 7. Real shader keys

- `SourceHash` is a hash of the compiled bytes and the entry point's name. It changes exactly when the shader does,
  whatever file the change was in. The triangle uses a made-up value of 1.
- `ShaderLibrary` loads all compiled shaders at startup into a map from name (`"triangle.vertexMain"`) to `ShaderBlob`
  and key. Passes ask for shaders by name.
- Remove `ShaderTarget::GlslEs`. Add `Dxil` and `MetalLib` when a backend uses them.

### 8. Finish the caches

`ShaderModuleCache`:
- Add `Get(const ShaderKey &)`. On a miss it creates the module from `ShaderLibrary`.
- `Insert` takes a `const ShaderBlob &`. Fix `Push` in `Invalidate`.

`PipelineCache`:
- `Get` resolves shader keys through `ShaderModuleCache`.
- Store the description beside each pipeline and compare it on a hit. Never store a failed pipeline.
- `InvalidateShader(key)` rebuilds the pipelines that use it. `mShaderToPipelines` is there for this and is never
  filled.
- `PreCompile(span)` builds many at once through `ParallelFor`; `vkCreateGraphicsPipelines` may be called from several
  threads with one `VkPipelineCache`.
- In Debug, assert if `Get` misses while a frame is recording. That's a hitch waiting to happen.

### 9. Save the pipeline cache

- At startup, read `pipeline_cache.bin` from the user's cache folder (`XDG_CACHE_HOME`, or `LOCALAPPDATA` on Windows)
  and pass it to `vkCreatePipelineCache`. `mVkPipelineCache` exists but is never created.
- **Before using the file, check its header:** size, version, vendor id, device id and the cache UUID against the
  current GPU. Any difference, or a file shorter than its header, means starting empty.
- At shutdown, write `vkGetPipelineCacheData` to a temporary file and rename it. Don't write if nothing changed.

### 10. Y up and reversed depth

Do this together with rebuilding the triangle, so the picture is checked once.

- `VulkanCommandList::SetViewport` sets `y = height` and a negative height. This flips Y inside the backend only. Front
  faces stay counter-clockwise.
- Flip the triangle's positions: they were written for Y down.
- Clear depth to 0, not 1. `DepthStencilState` already defaults to `GreaterEqual`.
- Add `MakePerspective(verticalFov, aspect, nearPlane)`: infinite far plane, 1 at near, 0 at infinity.

```cpp
[[nodiscard]] inline glm::mat4 MakePerspective(f32 verticalFieldOfView, f32 aspect, f32 nearPlane) {
    const f32 f = 1.0f / std::tan(verticalFieldOfView * 0.5f);
    glm::mat4 result{ 0.0f };
    result[0][0] = f / aspect;
    result[1][1] = f;
    result[2][3] = -1.0f;
    result[3][2] = nearPlane;
    return result;
}
```

### 11. Rebuild the triangle through these calls

Take the pipeline's colour format from `mSwapchain->ImageFormat()`. The swapchain may choose `RGBA8Unorm` where the
window system doesn't offer `BGRA8Unorm`, and [the two must match when
drawing](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDraw.html).

Then delete the context's own shader modules, pipeline and `createGraphicsPipeline()`.

## Common mistakes

| Mistake | Result |
|---|---|
| Hashing the source text only | Editing an imported file doesn't rebuild the pipeline |
| Hashing a whole struct as bytes | Padding is random, so equal descriptions get different hashes. Hash field by field, as `HashDescriptor` does |
| Reading CPU-visible memory that's meant for writing | Very slow. Copies to write-combined memory should be `memcpy`, front to back |
| Trusting a cache file from another driver version | Some drivers crash |
| `glm::perspective` | Depth from −1 to 1, not reversed |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| `Create*` | None: load time only | Yes | One name per object |
| Optimised shaders in Debug | None | — | None. Shaders take longer to compile |
| Pipeline lookup | None: load time only | No, on a hit | One comparison |
| Shader build | None: build time. The test shader took 0.17 s | — | — |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/common/pipeline_cache_tests.cpp` | Hit, miss, forced hash collision, failure retried, shader invalidation rebuilds only its users |
| `tests/src/renderer/common/shader_module_cache_tests.cpp` | Get, insert, invalidate, deletion goes through the queue |
| `tests/src/renderer/shaders/shader_library_tests.cpp` | Finds entry points; missing file; key changes with contents |
| `tests/src/renderer/math/projection_tests.cpp` | Near is 1, far tends to 0, Y is up, aspect |
| `tests/src/rhi/resource_types_tests.cpp` | Bug 15; every field of a description changes its hash |
| `tests/src/vulkan/pipeline_cache_file_tests.cpp` | Header check: wrong vendor, device, UUID, version, short file |
| `tests/src/vulkan/buffer_conversion_tests.cpp` | Each buffer usage sets its own Vulkan flag |
| `tests/src/vulkan/resource_tests.cpp` `[gpu]` | Create and destroy every type; mapped memory works; `GpuVram` returns to zero |
| Golden image | `triangle.png` |

## Done when

- [ ] No `vkCreate*` or `vmaCreate*` remains outside `VulkanContext::Create*`, apart from the instance, device,
      swapchain, command pools and the pipeline builder
- [ ] No `.spv` file is in git, and editing a shader rebuilds only what uses it
- [ ] The temporary shader copy steps are gone from `editor/CMakeLists.txt` and `tests/CMakeLists.txt`, and the editor
  still starts
- [ ] The second start loads its pipelines from the cache file
- [ ] The log reports no live objects at shutdown
