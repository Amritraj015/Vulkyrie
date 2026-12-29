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
| Add | `cmake/Shaders.cmake`, `engine/renderer/shaders/triangle.slang`, `engine/renderer/shaders/shader_library.{cppm,cpp}`, `engine/renderer/math/projection.cppm`, `tests/src/support/{golden_image.{cppm,cpp},stb_image_write.cpp}` ([golden images](../testing.md#golden-images)) |
| Change | `engine/vulkan/vulkan_{types,context,pipeline_builder}.*`, `engine/rhi/{backend_concepts,resource_types,shader_types,pipeline_types}.cppm`, `engine/renderer/common/{shader_module_cache,pipeline_cache,device}.cppm`, the mocks, `vcpkg.json` |
| Delete | The checked-in `.spv` files, the shader copy steps at the end of `editor/CMakeLists.txt` and `tests/CMakeLists.txt`, `triangle.slang` in the sandbox, `engine/renderer/shaders/glsl/`, `shader_compiler.{cppm,cpp}` (its job moves to the `shader_compiler` library in phase 7) |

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

**Status: done**, 2026-12-27.

- Implement every other `Destroy*`. Destroying a null handle does nothing.
- Every `Create*` takes a name and calls `SetDebugName`, which works in every build, with validation on or off. It costs
  about 0.1 µs per object in Release and 0.6 µs in Debug (RX 6900 XT), including freeing the name with the object.
  **Name an object once, when it's created**: the driver allocates a copy each time, so naming every frame would break
  the no-allocation rule.
- The engine keeps no list of live objects. With validation on, destroying the device logs every object that is still
  alive, by name (the first 10 by default).
- In Debug, VMA logs a leaked image or buffer instead of stopping the app (`VMA_ASSERT_LEAK` in
  `vulkan/vulkan_memory_allocator_impl.cpp`). Its allocator is destroyed before the device, so stopping there would hide
  the names. A leak can still stop the app after the names are logged, when `HeapAllocator` finds the driver's memory for
  the object.

### 6. Compile shaders during the build

**Status: done**, 2026-12-27.

`cmake/Shaders.cmake` has two functions. `vulkyrie_add_shaders(<target> SOURCES <file.slang>...)` compiles each file, with
all its entry points, to one `.spv` beside the target's binary. The renderer calls it once, for every `.slang` file directly
in `engine/renderer/shaders/`; files in its subfolders are for other shaders to import.
`vulkyrie_copy_shaders(<app>)` copies the results to `assets/shaders/` beside an app or the tests.

```cmake
add_custom_command(
    OUTPUT ${output}
    BYPRODUCTS ${output}.json
    COMMAND slang::slangc ${source}
            -target spirv -profile spirv_1_6
            -fvk-use-entrypoint-name -fvk-use-scalar-layout -matrix-layout-column-major
            -DVE_TARGET_SPIRV
            -I ${shader_include_dir}
            -depfile ${output}.d -reflection-json ${output}.json
            $<$<CONFIG:Debug>:-g> $<IF:$<BOOL:${VULKYRIE_UNOPTIMIZED_SHADERS}>,-O0,-O2>
            -o ${output}
    ${validate}
    DEPENDS ${source}
    DEPFILE ${output}.d
    COMMENT "Compiling shader ${name}"
    COMMAND_EXPAND_LISTS
    VERBATIM)
```

- **Shaders are optimised in Debug builds too.** The Debug build has its own [speed
  target](../README.md#the-speed-target), and the GPU does most of the work. `-g` stays on, so RenderDoc still shows the
  source. Set the CMake option `VULKYRIE_UNOPTIMIZED_SHADERS` (off by default) while stepping through a shader, when
  optimised code would skip lines.
- `-depfile` lists the source and every imported file, so editing a shared file rebuilds what uses it. I tested both
  that and that `slangc` returns an error code, which stops the build.
- **`COMMAND_EXPAND_LISTS` is required.** Outside Debug, `$<$<CONFIG:Debug>:-g>` is an empty argument, and `slangc` 2026.24.2
  crashes on one. This drops it.
- **Get `slangc` from vcpkg** (`shader-slang`, whose CMake package defines `slang::slangc`), so everyone compiles with one
  version, whatever their Vulkan SDK has.
- **Copy the outputs with their own build rule, not a `POST_BUILD` step.** `POST_BUILD` runs only when the app is linked, so
  after editing only a shader the app would keep the old one.
- `${validate}` checks the SPIR-V with `spirv-val --target-env vulkan1.3 --scalar-block-layout` when that's installed. An
  error stops the build.
- Shaders move to `engine/renderer/shaders/`: they belong to the renderer, not to the sandbox. The triangle's entry points
  are `vertexMain` and `fragmentMain`, the names that step 7 looks up.

### 7. Real shader keys

**Status: done**, 2026-12-27.

- `SourceHash` is a hash of the compiled bytes and the entry point's name, so it changes whenever the compiled file does,
  whichever source file the edit was in. Entry points in one file share its bytes, so editing one changes the keys of all.
- `ShaderKey` has no hash of the `#define`s a shader was compiled with. A define that changes the shader changes its
  compiled bytes, and so its `SourceHash`.
- `ShaderLibrary` loads every `.spv` file directly in one folder into a map from name (`"triangle.vertexMain"`) to
  `ShaderBlob` and key. Passes ask for shaders by name. It reads the entry points and their stages with spirv-reflect.
- **`Load` works once.** A second call returns `ShaderLibraryAlreadyLoaded` and keeps the first shaders. The blobs and
  their entry point names point into bytes that the library owns, so replacing them would leave those pointers dangling.
- **spirv-reflect can crash on a file that was cut off partway.** `Load` rejects anything shorter than a SPIR-V header, but
  not a longer file that is cut off.
- `ShaderTarget::GlslEs` is gone. Add `Dxil` and `MetalLib` when a backend uses them.
- The triangle keeps its made-up keys until [step 11](#11-rebuild-the-triangle-through-these-calls) deletes that code.

### 8. Finish the caches

**Status: done**, 2026-12-27.

`ShaderModuleCache`:
- Add `Get(const ShaderKey &)`. On a miss it creates the module from `ShaderLibrary`. Never store a failure.
- It has no way to add or remove a single module. Only hot reload needs that, so [phase 7, step
  9](07-assets-and-importer.md#9-shader-hot-reload) adds it.

`PipelineCache`:
- `Get` resolves shader keys through `ShaderModuleCache`.
- The description itself is the map's key, so two descriptions with the same hash still get a pipeline each. Never store a
  failed pipeline.
- Delete `mShaderToPipelines`, which is never filled. Rebuilding the pipelines of an edited shader is also part of phase 7.
- `PreCompile(span)` takes a debug name and a description for each pipeline and builds them all at once through
  `ParallelFor`; `vkCreateGraphicsPipelines` may be called from several threads with one `VkPipelineCache`. Only that call
  runs in parallel. Finding the modules and storing the pipelines stay on the calling thread, because neither cache takes a
  lock. One failure doesn't stop the others.
- `VulkanPipelineBuilder` locks its list of layouts, which those threads share.
- In Debug, assert if `Get` misses while a frame is recording. That's a hitch waiting to happen, and in Release, where
  nothing checks, a miss on two threads at once would corrupt the cache. `Render` marks the start and the end of recording
  with `PipelineCache::SetRecording`.

### 9. Save the pipeline cache

**Status: done**, 2026-12-28.

What is saved is the driver's own cache, `VkPipelineCache`, so this belongs to `VulkanContext`. The engine's
`PipelineCache<B>` never touches a file.

- At startup, `VulkanContext` reads `pipeline_cache.bin` from the cache folder and passes it to `vkCreatePipelineCache`, before
  it builds any pipeline. A missing or unusable file, or a failed create, never stops startup.
- **Before using the file, check its header:** size, version, vendor id, device id and the cache UUID against the
  current GPU. Any difference, or a file shorter than its header, means starting empty. Compare the vendor's number, not
  `VendorID`: that enum has one value, `Unknown`, for every vendor the engine has no name for.
- **The check covers only the header.** The driver is still given a file that is damaged further in, which the Vulkan
  specification doesn't allow, so a save must never leave a file half-written.
- At shutdown, write `vkGetPipelineCacheData` to a temporary file and rename it. Don't write if nothing changed: the context
  keeps a hash of the file it loaded. The temporary file has a random name, because two copies of the app can close at once.
  A failed save logs a warning and deletes the temporary file.
- **With AMD's Linux driver in Mesa 26.3.2, the file is often written even though no pipeline was added.** For each shader, the
  driver [copies a struct with 4 uninitialised bytes](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.3.2/src/amd/vulkan/radv_pipeline_cache.c#L155)
  into the data, so the hash differs from run to run. It costs one small write at shutdown. Mesa's `main` branch [saves shaders
  without that struct](https://gitlab.freedesktop.org/mesa/mesa/-/commit/7fa11e6e1b00) since October 2026.
- **The cache folder is a setting,** `DirectorySettings::CacheDirectory`. An application may set it. Otherwise
  `MakeDeviceCreationInfo` chooses:

  | Build | Folder |
  |---|---|
  | Debug | `.cache/` beside the executable, so everything an app makes is in one place |
  | Release, Linux | `vulkyrie/<app name>/` in `XDG_CACHE_HOME`, or in `~/.cache` if that is unset, empty or relative |
  | Release, Windows | `vulkyrie/<app name>/` in `LOCALAPPDATA` |
  | Release, if the user has no such folder | `.cache/` beside the executable |

- **A renderer that is given no cache folder saves nothing.** Tests create one directly from a `DeviceCreationInfo`, so they
  never touch the user's files.
- `Platform::GetExecutableDirectory()` returns the folder of the running program, wherever it was started from. The shaders
  are loaded from there too, from [step 11](#11-rebuild-the-triangle-through-these-calls) on.

### 10. Y up and reversed depth

**Status: done**, 2026-12-28.

The picture on screen must stay exactly the same.

- `VulkanCommandList::SetViewport` takes a `ViewportRect` (`engine/rhi/viewport_types.cppm`), whose `Y` is the top edge, and
  gives Vulkan [the bottom edge and a negative
  height](https://docs.vulkan.org/refpages/latest/refpages/source/VkViewport.html). This flips Y inside the backend only. Front
  faces stay counter-clockwise. **Without the flip, the triangle disappears:** upside down, its corners run clockwise, and
  `CullMode::Back` discards it.
- Flip the triangle's positions: they were written for Y down.
- Clear depth to 0, not 1. `DepthStencilState` already defaults to `GreaterEqual`.
- Turn on the triangle's depth test and depth writes. The triangle is at depth 0, so with a wrong clear value it isn't drawn,
  and the headless test fails.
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

**Status: done**, 2026-12-28.

`RendererImpl::createTrianglePipeline()` finds `triangle.vertexMain` and `triangle.fragmentMain` in the shader library and gets
the pipeline from `PipelineCache<B>`. It exists only until the frame graph has real passes, and it does nothing on a backend
that isn't Vulkan.

- **The shader folder is a setting,** `DirectorySettings::ShaderDirectory`. If an application doesn't set it,
  `MakeDeviceCreationInfo` uses `assets/shaders/` beside the executable, so an app can be started from any folder.
- The renderer gets both folders in `DeviceCreationInfo::Directories`, a `DeviceDirectories`. Its paths aren't optional: the
  defaults have been filled in by then. **An empty path means "none".** Without a shader folder nothing is loaded, which is
  what a renderer that draws nothing, such as most tests, needs.
- `InitializeContext` loads the shaders before anything that needs them. If that fails, or if the triangle isn't in the folder,
  the renderer doesn't start, and the log names the folder: `main` only returns an exit code.
- Take the pipeline's colour format from `mSwapchain->ImageFormat()`, or `BGRA8Unorm` if headless. The swapchain may choose
  `RGBA8Unorm` where the window system doesn't offer `BGRA8Unorm`, and [the two must match when
  drawing](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDraw.html).
- **So ask for the pipeline again after every `Recreate`.** The format can change when the window moves to another display. It is
  also unknown until the first `Recreate` of a window that starts hidden: before that, `ImageFormat()` is `Undefined`. If the
  format is the same, this is one lookup in the pipeline cache.
- **In `updateSwapchain`, clear `mSwapchainDirty` only after the pipeline exists.** If it is cleared earlier and the pipeline
  can't be built, only that frame is skipped. The next one draws with the pipeline for the old format.
- Keep the depth test and depth writes on, with `GreaterEqual`: they are what lets a test notice a wrong clear value.
- Then delete the context's own shader modules, pipeline and `createGraphicsPipeline()`.
- `VulkanContext::Initialize()` now succeeds without any shaders, so the tests that use a context directly check for
  `Successful`.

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
| `tests/src/renderer/common/device_tests.cpp` | Bug 16: which limits decide how much memory a device takes |
| `tests/src/renderer/common/pipeline_cache_tests.cpp` | Hit, miss, two descriptions with the same hash, failure retried, modules passed in the builder's order, `PreCompile` with 1 to 16 workers |
| `tests/src/renderer/common/shader_module_cache_tests.cpp` | Hit, miss, unknown key, failure retried, deletion goes through the queue |
| `tests/src/renderer/shaders/shader_library_tests.cpp` | Finds entry points; every stage; missing folder; broken files; key changes with contents; a second `Load` is refused |
| `tests/src/renderer/math/projection_tests.cpp` | Near is 1, far tends to 0, Y is up, field of view, aspect, points too close or behind the camera, precision far away |
| `tests/src/rhi/pipeline_types_tests.cpp` | Every field of a pipeline description changes its hash and what it equals |
| `tests/src/rhi/resource_types_tests.cpp` | Bug 15; every field of a description changes its hash |
| `tests/src/vulkan/pipeline_cache_file_tests.cpp` | Header check: wrong size, vendor, device, UUID, version, short file. `[gpu]`: the second start loads the first one's pipelines; an unchanged cache isn't written again; an unusable file is replaced; a failed save leaves no file behind |
| `tests/src/application/device_creation_info_tests.cpp` | Which cache folder is chosen, in Debug and in Release; which shader folder is chosen |
| `tests/src/renderer/renderer_impl_tests.cpp` | The triangle's pipeline is built once, for the format of the images; a failed one is tried again and the old one isn't used; a window that starts hidden; missing shaders |
| `tests/src/support/golden_image_tests.cpp` | How pictures are compared, the tolerances, and saving and loading a PNG |
| `tests/src/platform/platform_tests.cpp` | The executable's folder |
| `tests/src/vulkan/buffer_conversion_tests.cpp` | Each buffer usage sets its own Vulkan flag |
| `tests/src/vulkan/command_list_tests.cpp` | `SetViewport` flips Y and stays inside the given area |
| `tests/src/vulkan/headless_tests.cpp` `[gpu]` | Every pixel of the triangle: the same picture before and after step 10; the golden image |
| `tests/src/vulkan/resource_tests.cpp` `[gpu]` | Create and destroy every type; mapped memory works; `GpuVram` returns to zero; threads that build pipelines at once share a layout |
| Golden image | `triangle.png`, 256×192 |

## Done when

- [x] No `vkCreate*` or `vmaCreate*` remains outside `VulkanContext::Create*`, apart from what `VulkanContext::Initialize` sets up
      once, the queues' timeline semaphores, the swapchain, the command pools and the pipeline builder
- [x] No `.spv` file is in git, and editing a shader rebuilds only what uses it
- [x] The temporary shader copy steps are gone from `editor/CMakeLists.txt` and `tests/CMakeLists.txt`, and the editor
  still starts
- [x] The second start loads its pipelines from the cache file
- [x] With validation on, the log reports no leaked objects at shutdown
- [x] [Bug 16](../known-bugs.md#16-the-transient-registry-reserves-17-mb) is fixed: creating a device takes 25 KB, not 17 MB
