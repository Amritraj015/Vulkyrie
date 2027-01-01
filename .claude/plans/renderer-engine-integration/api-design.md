# API design

Every public type and function, with an example for each area. Signatures are the target; a phase may adjust one when
the code shows a better shape, and then updates this file.

- [Principles](#principles)
- [A complete example](#a-complete-example)
- [Handles](#handles)
- [Renderer](#renderer)
- [Meshes](#meshes) · [Textures](#textures) · [Materials](#materials) · [Scenes and instances](#scenes-and-instances) ·
  [Viewports](#viewports)
- [Frame packet](#frame-packet)
- [UI](#ui)
- [Assets](#assets)
- [Scene](#scene) · [World](#world)
- [Engine, application and layers](#engine-application-and-layers)
- [Job priorities](#job-priorities)
- [The backend interface](#the-backend-interface)
- [What the GPU sees](#what-the-gpu-sees)

## Principles

1. **An app never sees a graphics API, a frame index or a barrier.**
2. **The easy call is the safe call.** Creating returns a handle at once and loading happens in the background. Drawing
   something that isn't ready shows a fallback, not a crash.
3. **Reading and changing are different calls.** `Get` returns `const`. `Edit` records that something changed, which is
   how physics and the GPU stay in step with the scene.
4. **Parameters are structs with defaults,** built with designated initialisers. A new option doesn't break callers.
5. **Changing an object keeps its handle.** Hot reload never has to find and fix references.
6. **Calls about objects take lists.** One call moves 10,000 objects, so the cost of a virtual call never grows with the
   scene.

## A complete example

```cpp
import vulkyrie;
using namespace Vulkyrie;

class GameLayer final : public Layer {
public:
    void OnAttached() override {
        Engine &engine = Engine::GetSingleton();
        AssetServer &assets = engine.GetAssets();

        Scene scene;

        const Entity camera = scene.CreateEntity("Camera");
        scene.Add<CameraComponent>(camera, { .VerticalFieldOfView = glm::radians(60.0f) });
        scene.SetLocalTransform(camera, { .Position = { 0.0f, 2.0f, 8.0f } });

        const Entity sun = scene.CreateEntity("Sun");
        scene.Add<DirectionalLightComponent>(sun, { .Illuminance = 100'000.0f });

        const Entity crate = scene.CreateEntity("Crate");
        scene.SetLocalTransform(crate, { .Position = { 0.0f, 5.0f, 0.0f } });
        scene.Add<MeshComponent>(crate, { .Model = assets.Load<ModelAsset>("models/crate") });
        scene.Add<RigidBodyComponent>(crate, { .Mass = 2.0f });
        scene.Add<BoxColliderComponent>(crate, { .HalfExtents = glm::vec3(0.5f) });

        mWorld = CreateScope<World>(std::move(scene), engine.GetRenderAssets());
        mCamera = camera;
    }

    void OnUpdate(Timestep deltaTime) override {
        mWorld->Update(deltaTime);
    }

    void OnRender(FramePacketBuilder &frame) override {
        mWorld->Extract(frame, ViewportHandle::MainWindow(), mCamera);
    }

private:
    Scope<World> mWorld;
    Entity mCamera;
};
```

## Handles

`engine/renderer/renderer_types.cppm` (new), built on `GenerationalHandle` from `engine/core/types/handle.cppm`.

```cpp
using MeshHandle     = GenerationalHandle<struct MeshTag>;
using TextureHandle  = GenerationalHandle<struct TextureTag>;
using MaterialHandle = GenerationalHandle<struct MaterialTag>;
using ViewportHandle = GenerationalHandle<struct ViewportTag>;
using SceneHandle    = GenerationalHandle<struct SceneTag>;

/** @brief One object in one scene. */
struct InstanceHandle final {
    u32 Index = kInvalidRendererIndex;
    u32 Generation = 0;
};
```

- 32 bits: 20 of index (about one million live objects of each kind) and 12 of generation.
- `HandlePool<T, Tag>` (`engine/renderer/common/handle_pool.cppm`, new) stores the objects. Insert, look up and remove
  are O(1). Freed indices are reused oldest first.
- **A slot whose generation reaches the maximum is retired, not wrapped.** Wrapping would make a 4,096-deletions-old
  handle valid again.
- **`InstanceHandle` is its own 8-byte type** because 20 bits stop at 1,048,575. A million objects need more: an object
  whose model has three parts uses three instances. Its generation can't run out in practice, so no slot is retired.

| Using a handle | Debug | Release |
|---|---|---|
| Never set | No assert: "nothing here yet" is normal. A mesh isn't drawn, a texture is neutral, a material is plain grey | Same |
| Still loading | Same as never set | Same |
| Failed to load | Draws a magenta cube or a magenta and black checkerboard | Same |
| Destroyed | Asserts, naming the object | Same as failed. A removed instance is ignored |

"Neutral" depends on the slot: white for base colour, flat for a normal map, black for emissive. **Fallback** in these
documents means whichever row applies.

## Renderer

`engine/renderer/renderer.cppm`. The engine's only virtual interface. **Call it from the main thread.**

```cpp
/** @brief What happened to one frame. */
enum class FrameResult : u8 {
    Rendered,
    Skipped,     // Nothing to draw into right now: minimised, or the swapchain is being rebuilt. Not an error.
    DeviceLost,  // The GPU is gone. Save and stop.
};

class Renderer {
public:
    [[nodiscard]] virtual StatusCode Initialize() = 0;
    [[nodiscard]] virtual FrameResult Render(const FramePacket &packet) = 0;
    virtual void WaitIdle() = 0;

    /** @brief Blocks until everything created so far is on the GPU. For loading screens, tools and tests. */
    virtual void WaitForUploads() = 0;

    virtual void OnFrameBufferResized(Extent2D extents) noexcept = 0;
    virtual void SetVSync(bool enable) noexcept = 0;
    virtual void SetGeometryPath(GeometryPath path) = 0;   // phase 13

    // Meshes, textures, materials, scenes, viewports: see the sections below.

    [[nodiscard]] virtual GraphicsAPI BackendType() const noexcept = 0;
    [[nodiscard]] virtual const DeviceCapabilities &QueryCapabilities() const = 0;
    [[nodiscard]] virtual const RendererStatistics &GetStatistics() const noexcept = 0;
};
```

`Render` returns a result, so `DeviceLost()` and `ContextCreated()` leave the interface.

**Creating never blocks and never throws.** `Create*` returns a valid handle immediately. The data is copied to the GPU
in the background, and until then draws use the fallback. If creation fails, the error is logged with the object's name
and the handle keeps showing the fallback.

### Statistics

`engine/renderer/renderer_statistics.cppm`: what the last frame consisted of. [Phase
3](phases/03-frame-graph-on-vulkan.md#11-count-the-work) fills it in. Later phases add memory use and object counts. How
long a frame took is in [`Profiler`](#profiler).

```cpp
// In engine/rhi/rendering_types.cppm, because every command list returns one.
struct CommandStatistics final {
    u32 DrawCalls = 0, BarrierBatches = 0, PipelineBinds = 0;
};

// In engine/renderer/frame_graph/frame_graph_types.cppm. `FrameGraph::GetStatistics()` returns it.
struct FrameGraphStatistics final {
    u32 PassesDeclared = 0, PassesCulled = 0;
};

struct RendererStatistics final {
    u64 FrameIndex = 0;                  // how many frames were submitted

    // The last of them.
    FrameGraphStatistics Graph;
    u64 TransientBytes = 0;              // the frame graph's own images and buffers, also those it didn't use
    CommandStatistics Commands;          // over all command lists
};
```

### Profiler

`engine/core/debug/profiler.cppm` and `profile_times.cppm`. It isn't part of the renderer: one table holds the times of
the whole engine and of the app, on the CPU and on the GPU. [Phase
3](phases/03-frame-graph-on-vulkan.md#10-time-and-label-every-pass) adds it, and
[`profiler.md`](../../../docs/core/profiler.md) says how to use it.

```cpp
VE_PROFILE_SCOPE("Physics - Broadphase");    // measures from here to the end of the block. Any thread
VE_PROFILE_WAIT("Physics - Wait for jobs");  // the same for a block that only waits, which doesn't count as work

struct TimeSummary final { f32 Average = 0.0f; f32 Percentile99 = 0.0f; f32 Worst = 0.0f; };   // milliseconds

/** @brief The last 1,000 times of one thing, in milliseconds. */
class TimeHistory final {
public:
    [[nodiscard]] u32 Count() const noexcept;
    [[nodiscard]] f32 At(u32 index) const noexcept;    // 0 is the oldest
    [[nodiscard]] f32 Latest() const noexcept;         // 0 if empty
    [[nodiscard]] TimeSummary Summarize() const;
};

struct ProfileRow final { StaticString Name; TimeHistory Cpu; TimeHistory Gpu; u32 Calls = 0; };   // Calls in the last frame

struct FrameTimes final {
    TimeHistory Total;                       // from the end of one frame to the end of the next
    TimeHistory Cpu;                         // the same, without waiting for the GPU or for the window's next image
    TimeHistory Gpu;                         // from the start of the first pass to the end of the last
};

class Profiler final {
public:
    static void SetEnabled(bool enable);                        // off at first. True forgets all earlier times
    [[nodiscard]] static bool Enabled() noexcept;
    [[nodiscard]] static std::span<const ProfileRow> Rows();    // in the order they first ran. Valid until the frame ends
    [[nodiscard]] static const FrameTimes &Frame() noexcept;
    static void BeginTrace();                                   // starts a timeline of every scope
    static bool EndTrace(const std::filesystem::path &file);    // saves it. False if it couldn't be saved

    // `Engine` ends each frame with one of these, through `VE_PROFILE_END_FRAME()` or `VE_PROFILE_SKIP_FRAME()`, outside
    // of every scope. A program without a main loop does it itself.
    static void EndFrame();
    static void SkipFrame();                                    // drops what was measured since the last one
};
```

- **Nothing is measured until `SetEnabled(true)`,** so a frame costs nothing extra while nobody looks. After
  `SetEnabled(false)`, the times so far can still be read.
- **A Release build has no profiler,** because its presets set `VE_PROFILING` to 0. The macros are empty then, and none of
  these classes exists, so code that uses them directly needs `#if VE_PROFILING` around it. To measure in Release, use a
  preset that ends in `release-profiling`.
- **Call `Rows` and `Summarize` at most [once in 150 frames](phases/05-ui-layer.md#8-the-overlay).** They go through the
  last 1,000 frames, which takes 0.37 ms for 100 rows, and 6 ms in Debug.
- The GPU's times arrive two frames late, when it has finished. They count for the frame that ends then.
- `Gpu` stays empty on a GPU that can't write timestamps.

### `SharedBlob`: handing over data without copying it

`engine/core/types/shared_blob.cppm` (new).

```cpp
/** @brief Bytes plus whatever keeps them alive. */
struct SharedBlob final {
    std::span<const std::byte> Bytes;
    Ref<const void> Owner;

    [[nodiscard]] static SharedBlob Copy(std::span<const std::byte> bytes);
    [[nodiscard]] SharedBlob Slice(usize offset, usize size) const;
};
```

A loaded asset file is one allocation. The mesh's positions, attributes and indices are slices of it. The upload job
holds `Owner` until its copy finishes, so the main thread copies nothing and there's no rule to remember about how long
the data must live.

### Meshes

```cpp
struct BoundingSphere final { glm::vec3 Center{ 0.0f }; f32 Radius = 0.0f; };

/** @brief One level of detail: a range of the mesh's indices. */
struct MeshLod final {
    u32 FirstIndex = 0;
    u32 IndexCount = 0;
    f32 Error = 0.0f;        // how far the surface may be from the original, in the mesh's units; 0 for level 0
};
inline constexpr u32 kMaxMeshLods = 8;

struct MeshDescription final {
    std::string_view Name;
    u32 VertexCount = 0;
    u32 IndexCount = 0;
    SharedBlob Positions;    // glm::vec3 per vertex
    SharedBlob Attributes;   // VertexAttributes per vertex
    SharedBlob Indices;      // u32 per index, for all levels together
    std::span<const MeshLod> Lods;   // finest first; empty means one level with every index
    BoundingSphere Bounds;
    MeshletData Meshlets;    // optional; used from phase 13
};

virtual MeshHandle CreateMesh(const MeshDescription &description) = 0;
virtual void UpdateMesh(MeshHandle mesh, const MeshDescription &description) = 0;
virtual void DestroyMesh(MeshHandle mesh) = 0;
[[nodiscard]] virtual bool IsReady(MeshHandle mesh) const = 0;
```

```cpp
/** @brief Everything about a vertex except its position. 16 bytes. */
struct VertexAttributes final {
    u32 Normal;       // octahedral, 2 x 16-bit signed
    u32 Tangent;      // octahedral, 16 + 15 bits; the last bit is the bitangent's sign
    glm::vec2 UV;
};
static_assert(sizeof(VertexAttributes) == 16);
```

- **Positions are separate** because the depth pass reads only them.
- **All levels of detail use the same vertices.** Only the index ranges differ, so each level costs indices alone.
- `CreateMesh` copies `Lods`. Errors must not get smaller from one level to the next; Debug asserts it.
- A vertex is 28 bytes, against 48 for full-precision normal, tangent and UV.
- `UpdateMesh` uploads the new version beside the old one and switches when it's ready, so nothing flickers. The old
  memory goes through the deletion queue. Both calls are O(1) on the main thread, plus one job.
- `PackNormal`, `PackTangent` and their inverses are in `engine/renderer/math/packing.cppm`, so tests and the importer
  share them with the shader's version.

```cpp
const MeshHandle quad = renderer.CreateMesh({
    .Name = "Quad",
    .VertexCount = 4,
    .IndexCount = 6,
    .Positions = SharedBlob::Copy(std::as_bytes(std::span(positions))),
    .Attributes = SharedBlob::Copy(std::as_bytes(std::span(attributes))),
    .Indices = SharedBlob::Copy(std::as_bytes(std::span(indices))),
    .Bounds = { .Center = glm::vec3(0.0f), .Radius = 0.71f },
});
```

### Textures

```cpp
struct TextureDescription final {
    std::string_view Name;
    u32 Width = 1;
    u32 Height = 1;
    Vulkyrie::Format Format = Format::RGBA8Unorm;
    SamplerPreset Sampler = SamplerPreset::LinearRepeat;
    std::span<const SharedBlob> Mips;   // largest first, tightly packed
};

struct TextureRegion final { u32 X, Y, Width, Height; };

virtual TextureHandle CreateTexture(const TextureDescription &description) = 0;
virtual void UpdateTexture(TextureHandle texture, const TextureDescription &description) = 0;
virtual void UpdateTextureRegion(TextureHandle texture, const TextureRegion &region, const SharedBlob &pixels) = 0;
virtual void DestroyTexture(TextureHandle texture) = 0;
[[nodiscard]] virtual bool IsReady(TextureHandle texture) const = 0;
```

- The renderer never generates mips. The importer does, with correct filtering for colour and for normals.
- `UpdateTextureRegion` exists for the ImGui font texture, which grows while the program runs.
- `SamplerPreset` is a short fixed list: linear or nearest, repeat or clamp, plus anisotropic. All of them are created
  at startup, so choosing one costs nothing.

### Materials

```cpp
enum class AlphaMode : u8 { Opaque, Cutout, Blend };

struct MaterialDescription final {
    std::string_view Name;
    AlphaMode Alpha = AlphaMode::Opaque;
    bool DoubleSided = false;

    glm::vec4 BaseColorFactor{ 1.0f };
    glm::vec3 EmissiveFactor{ 0.0f };
    f32 MetallicFactor = 1.0f;
    f32 RoughnessFactor = 1.0f;
    f32 NormalScale = 1.0f;
    f32 OcclusionStrength = 1.0f;
    f32 AlphaCutoff = 0.5f;

    TextureHandle BaseColor;          // sRGB; alpha in A
    TextureHandle MetallicRoughness;  // linear; roughness in G, metallic in B
    TextureHandle Normal;             // linear; X in R, Y in G
    TextureHandle Occlusion;          // linear; R
    TextureHandle Emissive;           // sRGB
};

virtual MaterialHandle CreateMaterial(const MaterialDescription &description) = 0;
virtual void UpdateMaterial(MaterialHandle material, const MaterialDescription &description) = 0;
virtual void DestroyMaterial(MaterialHandle material) = 0;
```

The parameters and defaults follow [glTF 2.0](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#materials), so a
glTF material maps field by field. `Alpha` and `DoubleSided` choose the pipeline, which is looked up here, once. The
frame loop never hashes a pipeline description. Changing a factor writes 80 bytes and costs nothing else.

### Scenes and instances

A **scene** here is the renderer's side of a `World`: a set of objects that are drawn together. An **instance** is one
mesh with one material at one place. `World` makes these calls; an app only does so if it draws without a `World`.

```cpp
struct SceneDescription final {
    std::string_view Name;
    u32 ExpectedInstances = 1024;      // room to reserve. More still fit; the buffers then double
};

struct InstanceDescription final {
    glm::mat4x3 World{ 1.0f };
    MeshHandle Mesh;
    MaterialHandle Material;
};

virtual SceneHandle CreateScene(const SceneDescription &description) = 0;
virtual void DestroyScene(SceneHandle scene) = 0;            // and every instance in it

/** @brief Adds objects and writes one handle for each into `handles`, in the same order. */
virtual void AddInstances(SceneHandle scene, std::span<const InstanceDescription> instances, std::span<InstanceHandle> handles) = 0;
virtual void MoveInstances(SceneHandle scene, std::span<const InstanceHandle> handles, std::span<const glm::mat4x3> worlds) = 0;
virtual void RemoveInstances(SceneHandle scene, std::span<const InstanceHandle> handles) = 0;
```

- **An object stays until it's removed.** Nothing has to be repeated each frame. Not calling `MoveInstances` means it
  hasn't moved.
- All three calls write to normal memory and are O(objects in the call). `Render` sends the changes to the GPU, at most
  8 MB per frame, which is 131,072 objects. More than that arrive over the next frames, in the order they were changed.
- **Calls made while nothing can be drawn aren't lost.** They're sent with the next frame that is drawn.
- Moving an object several times before a `Render` sends it once.
- **Changing an instance's mesh or material** is a removal and an addition. Changing the *contents* of either goes
  through `UpdateMesh` or `UpdateMaterial` and touches no instance.
- **`UpdateMaterial` that changes `Alpha` or `DoubleSided` goes through every instance,** because it moves them to
  another pipeline. That's for the editor. Loading must not depend on it: add an instance only once its material is
  known ([phase 7, step 6](phases/07-assets-and-importer.md#6-renderassetcache)).

### Viewports

```cpp
struct ViewportDescription final {
    std::string_view Name;
    Extent2D Size;
};

virtual ViewportHandle CreateViewport(const ViewportDescription &description) = 0;
virtual void ResizeViewport(ViewportHandle viewport, Extent2D size) = 0;
virtual void DestroyViewport(ViewportHandle viewport) = 0;
[[nodiscard]] virtual TextureHandle GetViewportTexture(ViewportHandle viewport) const = 0;

/** @brief Asks which object is under a pixel. The answer arrives a frame or two later. */
virtual void RequestPick(ViewportHandle viewport, glm::uvec2 pixel) = 0;
[[nodiscard]] virtual std::optional<PickResult> TakePickResult() = 0;

/** @brief Copies a viewport to the CPU, for screenshots and golden-image tests. */
virtual void RequestCapture(ViewportHandle viewport) = 0;
[[nodiscard]] virtual std::optional<CapturedImage> TakeCapture() = 0;
```

- `ViewportHandle::MainWindow()` always exists, unless the renderer runs without a window.
- `GetViewportTexture` returns the same handle for the viewport's whole life, even after resizing, so an editor panel
  can store it.
- Neither request waits for the GPU.
- `PickResult` holds the viewport, the pixel, the `SceneHandle` and the `InstanceHandle`. An invalid instance means
  background.

```cpp
const TextureHandle texture = renderer.GetViewportTexture(mViewport);
ImGui::Image(UI::ToImGui(texture), panelSize);
```

## Frame packet

`engine/renderer/frame_packet.cppm`, moved from `engine/rhi/`. It describes one frame: the cameras, the lights and
the UI. The objects are already in the renderer, in [scenes](#scenes-and-instances). How to draw them is the renderer's
business, so switching to mesh shaders changes nothing here.

```cpp
struct PointLight final {
    glm::vec3 Position{ 0.0f };
    f32 Range = 10.0f;
    glm::vec3 Color{ 1.0f };
    f32 Intensity = 100.0f;                        // candela
};

struct DirectionalLight final {
    glm::vec3 Direction{ 0.0f, -1.0f, 0.0f };
    f32 Illuminance = 0.0f;                        // lux; 0 is off
    glm::vec3 Color{ 1.0f };
};

struct ViewInfo final {
    glm::mat4 View{ 1.0f };
    glm::mat4 Projection{ 1.0f };                  // from MakePerspective or MakeOrthographic
    glm::vec3 CameraPosition{ 0.0f };
    f32 ExposureEV100 = 15.0f;
    Vulkyrie::DebugView DebugView = DebugView::None;   // show one lighting term alone; phase 9

    f32 MaxLodErrorPixels = 1.0f;                  // how wrong a simpler version of a mesh may be. 0: always the finest
    f32 MinObjectPixels = 1.0f;                    // objects smaller than this aren't drawn. 0: draw everything
    bool OcclusionCulling = true;                  // skip objects hidden behind others; phase 10
};

/** @brief One scene, and its lights this frame. */
struct SceneFrame final {
    SceneHandle Scene;
    std::span<const PointLight> PointLights;
    DirectionalLight Sun;
    glm::vec3 AmbientLuminance{ 0.0f };            // even light from all directions, in nits; about 3,000 outdoors
};

/** @brief One camera looking at one scene. */
struct ViewportRender final {
    ViewportHandle Target;
    ViewInfo View;
    u32 SceneIndex = 0;                            // into FramePacket::Scenes
};

struct FramePacket final {
    std::span<const SceneFrame> Scenes;
    std::span<const ViewportRender> Viewports;
    std::span<const DebugLine> DebugLines;
    const UIDrawData *UI = nullptr;
};
```

`Scenes` is a list so the editor can draw a material preview, which is a different world, beside the main one.

**Golden images set `MaxLodErrorPixels` and `MinObjectPixels` to 0,** except the ones that test them.

`FramePacketBuilder` owns the arena the spans point into. A packet is valid until the builder's next `Begin`. The
builder keeps its memory between frames, so building one stops allocating after warm-up.

## UI

`engine/renderer/ui_draw_data.cppm` (new) defines the format; `engine/ui/` produces it from ImGui. Anything else that
produces it is drawn the same way, which is the hook for a game UI.

```cpp
struct UIVertex final { glm::vec2 Position; glm::vec2 UV; u32 Color; };   // 20 bytes, same layout as ImDrawVert
static_assert(sizeof(UIVertex) == 20);

struct UIDrawCommand final {
    TextureHandle Texture;
    glm::ivec4 ClipRect;       // x, y, width, height in framebuffer pixels
    u32 IndexCount, FirstIndex;
    i32 VertexOffset;
};

struct UIDrawData final {
    std::span<const UIVertex> Vertices;
    std::span<const u16> Indices;
    std::span<const UIDrawCommand> Commands;
    glm::vec2 DisplaySize;
};
```

```cpp
class UIContext final {
public:
    explicit UIContext(Platform &platform, Renderer &renderer);
    void BeginFrame(Timestep deltaTime);
    [[nodiscard]] const UIDrawData &EndFrame();
    [[nodiscard]] bool WantsMouse() const;
    [[nodiscard]] bool WantsKeyboard() const;

    /** @brief Lets input through to layers. An editor sets it while the mouse is over its viewport panel, which ImGui
     * would otherwise claim like any other panel. */
    void SetInputPassthrough(bool enabled);
};
```

## Assets

`engine/assets/`. File layouts are in [asset-pipeline.md](asset-pipeline.md).

```cpp
/** @brief A permanent id. It survives renaming and moving the file. */
struct AssetID final { u64 Value = 0; };

/** @brief A typed reference to an asset. This is what components store and scenes save. */
template <typename T> struct AssetRef final { AssetID ID; };

enum class AssetState : u8 { NotLoaded, Loading, Ready, Failed };

class AssetServer final {
public:
    explicit AssetServer(const AssetServerSettings &settings);

    /** @brief Starts loading if needed. Returns at once. */
    template <typename T> [[nodiscard]] AssetRef<T> Load(std::string_view path);
    template <typename T> void Load(AssetRef<T> asset);

    template <typename T> [[nodiscard]] const T *TryGet(AssetRef<T> asset) const;   // null until Ready
    [[nodiscard]] AssetState GetState(AssetID id) const;

    /** @brief Main thread, once per frame: schedules decoding and publishes finished assets. */
    void Update();

    /** @brief Blocks until everything requested so far has finished. For loading screens, tools and tests. */
    void WaitForAll();

    /** @brief What changed since the last call: loaded, reloaded, failed. */
    [[nodiscard]] std::span<const AssetEvent> TakeEvents();

    /** @brief Frees assets that `isUsed` rejects. Call at level changes. */
    void UnloadUnused(const std::function<bool(AssetID)> &isUsed);
};
```

**Assets aren't reference counted.** They stay loaded until `UnloadUnused`. Counting would have to follow every copy of
a component through undo, Play and saving, and one missed release is a leak nobody notices.

## Scene

`engine/scene/`. Details, and how physics stays in step, are in [scene-and-physics.md](scene-and-physics.md).

```cpp
struct Transform final {
    glm::vec3 Position{ 0.0f };
    glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec3 Scale{ 1.0f };
};

class Scene final {
public:
    [[nodiscard]] Entity CreateEntity(std::string_view name, Entity parent = {});
    void DestroyEntity(Entity entity);                          // and its children
    [[nodiscard]] bool IsAlive(Entity entity) const;

    template <typename T> T &Add(Entity entity, T component = {});
    template <typename T> void Remove(Entity entity);
    template <typename T> [[nodiscard]] bool Has(Entity entity) const;
    template <typename T> [[nodiscard]] const T &Get(Entity entity) const;
    template <typename T> [[nodiscard]] const T *TryGet(Entity entity) const;
    template <typename T> [[nodiscard]] T &Edit(Entity entity);   // records the change

    /** @brief Calls `fn(Entity, const T &...)` for every entity that has all of them. */
    template <typename... T, typename TFunc> void Each(TFunc &&fn) const;

    void SetParent(Entity child, Entity parent, KeepWorldTransform keep = KeepWorldTransform::Yes);
    void SetLocalTransform(Entity entity, const Transform &transform);
    [[nodiscard]] const Transform &GetLocalTransform(Entity entity) const;
    [[nodiscard]] const glm::mat4x3 &GetWorldMatrix(Entity entity) const;

    [[nodiscard]] Scene Clone() const;
    [[nodiscard]] StatusCode Save(const std::filesystem::path &path) const;
    [[nodiscard]] static std::expected<Scene, StatusCode> Load(const std::filesystem::path &path);
};
```

Components in this plan: `MeshComponent`, `CameraComponent`, `DirectionalLightComponent`, `PointLightComponent`,
`RigidBodyComponent`, `BoxColliderComponent`, `SphereColliderComponent`, `CapsuleColliderComponent`.

**A game adds its own the same way the engine does:**

```cpp
struct HealthComponent final { f32 Current = 100.0f; f32 Maximum = 100.0f; };

template <typename V> void Describe(V &visitor, HealthComponent &c) {
    visitor.Field("current", c.Current);
    visitor.Field("maximum", c.Maximum);
}

ComponentRegistry::Register<HealthComponent>("Health");
```

One `Describe` gives saving, loading and an inspector panel. There's no second place to update.

## World

`engine/world/`. A scene that's running.

```cpp
struct WorldSettings final {
    f32 FixedTimestep = 1.0f / 60.0f;
    u32 MaxStepsPerFrame = 4;
    bool PhysicsInBackground = true;      // false: steps run inside Update, and their results are ready when it returns
    bool SimulatePhysics = true;          // false for the editor's edit world
    glm::vec3 Gravity{ 0.0f, -9.81f, 0.0f };
};

class World final {
public:
    World(Scene scene, RenderAssetCache &renderAssets, const WorldSettings &settings = {});
    ~World();                                                   // waits for its physics step, then calls DestroyScene

    void Update(Timestep deltaTime);
    void Extract(FramePacketBuilder &frame, ViewportHandle target, Entity camera);
    void Extract(FramePacketBuilder &frame, ViewportHandle target, const ViewInfo &view);   // editor camera

    [[nodiscard]] Scene &GetScene();
    [[nodiscard]] const Scene &GetScene() const;

    /** @brief Moves a body, and stops it, without passing through what's between. */
    void Teleport(Entity entity, const glm::vec3 &position, const glm::quat &rotation);

    // Both take effect when the next physics step starts.
    void AddForce(Entity entity, const glm::vec3 &force);
    void SetLinearVelocity(Entity entity, const glm::vec3 &velocity);

    [[nodiscard]] glm::vec3 GetLinearVelocity(Entity entity) const;             // from the last finished step

    [[nodiscard]] std::span<const CollisionEvent> GetCollisionEvents() const;   // from the steps finished in this Update
    [[nodiscard]] std::optional<Entity> ResolvePick(const PickResult &pick) const;
};
```

- **`Extract` is called once per viewport.** The first call after an `Update` sends the changed objects; the others only
  add their camera.
- **Physics runs beside the frames,** so nothing outside `World` may hold a `PhysicsWorld`.
  [scene-and-physics.md](scene-and-physics.md#one-world-update) has the order of events.
- A large world is opened with `World::OpenStreamed(path, renderAssets, settings)` instead of a `Scene`. It loads parts
  around the camera that `Extract` was last given ([phase 12](phases/12-large-worlds.md)).

## Engine, application and layers

```cpp
class Layer {
public:
    virtual void OnAttached() {}
    virtual void OnDetached() {}
    virtual void OnUpdate(Timestep) {}               // always runs, even when minimised
    virtual void OnUI() {}                           // ImGui calls are valid here
    virtual void OnRender(FramePacketBuilder &) {}   // say what to draw
    virtual void OnEvent(Event &) {}
};

// Your game, or the editor. Its constructor pushes the first layers, and can use the whole engine.
class Application {
public:
    Application() = default;
    template <typename TLayer, typename... TArgs> void PushLayer(TArgs &&...);   // also PushOverlay, PopLayer, ...
};

struct ApplicationDescription final {
    ApplicationSettings Settings;                                // what the engine starts with
    std::move_only_function<Scope<Application>()> Create;        // called once the window and the renderer run
};

// Every app defines it.
ApplicationDescription DescribeApplication(CommandLineArgs &);

// Runs the application: owns it, the window, the renderer and the frame loop.
class Engine final {
public:
    [[nodiscard]] static StatusCode Run(std::span<const char *const> arguments);   // the whole program; called by main
    [[nodiscard]] static Engine &GetSingleton();
    void Stop(StatusCode result = StatusCode::Successful);       // Run returns it, and main makes it the exit code
    [[nodiscard]] AssetServer &GetAssets();
    [[nodiscard]] RenderAssetCache &GetRenderAssets();
    [[nodiscard]] UIContext &GetUI();
};
```

Events go to ImGui first. If it uses one, layers don't see it.

An app takes its own arguments in `DescribeApplication`. They can change its settings, and `Create` hands them on:

```cpp
ApplicationDescription DescribeApplication(CommandLineArgs &commandLineArgs) {
    const std::string level{ commandLineArgs.Take("--level").value_or("menu") };   // --level=town

    return {
        .Settings = { .GeneralSettings = { .Name = "My Game", .Version = { 1, 0, 0 } } },
        .Create = [level] { return CreateScope<MyGame>(level); },
    };
}
```

If an argument is left afterwards, the program ends before a window opens. The values are unchecked, and can come from a
web page with a link that starts the game.

The application and its layers reach the engine through `Engine::GetSingleton()`, from their constructors to their
destructors. **Engine libraries must not call it;** they get what they need through their constructors. A layer that adds or removes other layers gets
the application through its own constructor.

**Nothing returns the `Renderer`,** because an app could then call `Render` or `Initialize`. Phase 6 has to decide first
how an app reaches the functions that are meant for it: those for meshes, textures, materials, scenes and viewports,
`SetVSync` and `GetStatistics`.

## Job priorities

`engine/jobs/job_system.cppm`, added in [phase 4](phases/04-bindless-and-uploads.md#7-job-priorities).

```cpp
/** @brief How soon a job is needed. Most urgent first. */
enum class JobPriority : u8 {
    Frame,        // this frame waits for it
    Simulation,   // needed within a few frames, such as a physics step
    Background,   // needed eventually, such as unpacking a file
    Count,
};

template <typename TFunc> [[nodiscard]] static JobHandle Create(TFunc &&fn);                        // as today
template <typename TFunc> [[nodiscard]] static JobHandle Create(JobPriority priority, TFunc &&fn);
template <typename TFunc> static JobHandle Run(TFunc &&fn);                                         // as today
template <typename TFunc> static JobHandle Run(JobPriority priority, TFunc &&fn);
```

**Without a priority, a job gets that of the job that creates it,** or `Frame` outside any job. So existing calls behave
as they do now, and a `ParallelFor` inside a background job is background work too.

## The backend interface

`engine/rhi/backend_concepts.cppm`. A backend is a struct of types and constants that satisfies `RendererBackend`.
[portability.md](portability.md) shows how each function maps to Direct3D 12 and Metal.

**Types.** `Context`, `Queue`, `CommandList`, `CommandPool`, `Swapchain`, `DescriptorHeap`, `TimestampPool`, and the
trivially copyable `Image`, `Buffer`, `Sampler`, `Pipeline`, `ShaderModule`, `SemaphoreSubmit`. An `Image` has
`Extents`, its size. Only the profiler uses `TimestampPool` and `WriteTimestamp`, so a build without it has neither.

**Constants.**

| Constant | Meaning |
|---|---|
| `kName`, `kType`, `kFramesInFlight` | |
| `kHasExplicitBarriers` | False if the API tracks hazards itself |
| `kHasMemoryAliasing` | Two resources can share bytes |
| `kRecordsInParallel` | Lists can be recorded on several threads |
| `kTextureRowAlignment`, `kTextureOffsetAlignment` | For texture uploads: 1 and 16 on Vulkan, [256 and 512](https://learn.microsoft.com/en-us/windows/win32/direct3d12/upload-and-readback-of-texture-data) on Direct3D 12 |
| `kShaderTarget` | Which compiled shader format it loads |

Nothing says whether a backend has bindless resources or timelines: Vulkan, Direct3D 12 and Metal all have both, so the
renderer relies on them.

**Functions.**

```cpp
// Context
StatusCode Initialize();
void WaitIdle() const;
const DeviceCapabilities &QueryCapabilities() const;
bool DeviceLost() const;   void MarkDeviceLost();
Queue &GraphicsQueue();    Queue &ComputeQueue();   Queue &TransferQueue();   // may use the same GPU queue
DescriptorHeap &Heap();

// Each Create* returns std::expected<T, StatusCode>. Only T is written here.
Image        CreateImage(std::string_view name, const TextureDescriptor &);
Buffer       CreateBuffer(std::string_view name, const BufferDescriptor &);
Sampler      CreateSampler(std::string_view name, const SamplerDescriptor &);
ShaderModule CreateShaderModule(std::string_view name, const ShaderBlob &);
Pipeline     CreateGraphicsPipeline(std::string_view name, const GraphicsPipelineDescriptor &, std::span<const ShaderModule>);
Pipeline     CreateComputePipeline(std::string_view name, const ComputePipelineDescriptor &, const ShaderModule &);
void         DestroyImage(const Image &);           // and one for each type above

ResourceMemoryRequirements GetImageMemoryRequirements(const TextureDescriptor &) const;
ResourceMemoryRequirements GetBufferMemoryRequirements(const BufferDescriptor &) const;
std::byte  *MappedPointer(const Buffer &) const;    // null unless the CPU can write it
GpuPointer  GetGpuPointer(const Buffer &, u64 offset) const;
MemoryUsage QueryMemoryUsage() const;

// Queue
u64  Submit(std::span<const CommandList *const>, std::span<const SemaphoreSubmit> waits, std::span<const SemaphoreSubmit> signals);
void WaitValue(u64);
u64  CompletedValue() const;
SemaphoreSubmit TimelineWait(u64 value) const;      // lets another queue wait for this one

// CommandPool: one per worker, queue type and frame slot
static std::expected<CommandPool, StatusCode> Create(Context *, QueueType, usize capacity);
CommandList *Acquire();
void ResetAll();

// Swapchain
static std::expected<Swapchain, StatusCode> Create(Context *, Extent2D, bool vsync);
AcquiredImage Acquire();                            // .Valid(), .Image, .AcquireWait(), .PresentSignal(), .SubOptimal
bool          Present(const AcquiredImage &);       // false: recreate soon
StatusCode    Recreate(Extent2D, bool vsync);
Extent2D GetExtents() const;   Format ImageFormat() const;

// CommandList
void Begin();   void End();
void EmitBarriers(std::span<const ImageBarrier<Image>>, std::span<const BufferBarrier<Buffer>>);
void BeginRendering(const RenderingInfo<Image> &);  void EndRendering();
void SetViewport(const ViewportRect &);             void SetScissor(const ScissorRect &);
void BindHeap(const DescriptorHeap &);              // once per list
void BindPipeline(const Pipeline &);
void BindIndexBuffer(const Buffer &, u64 offset, IndexType);
void PushConstants(std::span<const std::byte>);     // at most kMaxPushConstantBytes = 128
void Draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance);
void DrawIndexed(u32 indexCount, u32 instanceCount, u32 firstIndex, i32 vertexOffset, u32 firstInstance);
void DrawIndexedIndirect(const Buffer &commands, u64 offset, u32 drawCount);
void DrawIndexedIndirectCount(const Buffer &commands, u64 offset, const Buffer &count, u64 countOffset, u32 maxDraws);
void Dispatch(u32 x, u32 y, u32 z);
void DispatchIndirect(const Buffer &commands, u64 offset);
void DrawMeshTasksIndirect(const Buffer &commands, u64 offset, u32 drawCount);   // phase 13, only if MeshShaders is supported
void ClearBuffer(const Buffer &, u64 offset, u64 size);                          // to zero
void CopyBuffer(const Buffer &from, u64, const Buffer &to, u64, u64 size);
void CopyBufferToImage(const Buffer &, const Image &, std::span<const BufferImageCopy>);
void CopyImageToBuffer(const Image &, const Buffer &, const BufferImageCopy &);
void WriteTimestamp(const TimestampPool &, u32 index);    // the time when everything before it has finished
void BeginLabel(StaticString);   void EndLabel();
CommandStatistics Statistics() const;               // draws of every kind, pipeline binds, barrier batches since Begin

// TimestampPool: one per frame slot, only while measuring
static TimestampPool Create(Context *, QueueType, u32 capacity);   // never fails, but the pool may never have any times
bool Read(std::span<f32> milliseconds);             // the first ones, since time 0. Never waits. False if one is missing
void Reset(u32 count);                              // forgets the first ones. Only when the GPU has finished with them
```

`GpuPointer` is an opaque 8-byte value. On Vulkan it's an address; on Direct3D 12 it's a table index and an offset. Only
the shader's `GpuPtr<T>` and `GpuRWPtr<T>` read it.

The four mock backends in `tests/support/mock_backend.cppm` satisfy the same concept. **Changing the concept means
changing the mocks in the same commit.**

## What the GPU sees

Each struct exists twice: in `engine/renderer/shaders/shared/gpu_types.slang` and `engine/renderer/gpu_types.cppm`. The
C++ one has `static_assert`s on its size and every offset, and a test compares both sides using Slang's reflection
output.

```cpp
struct GpuInstance final {          // 64 bytes
    glm::mat4x3 World;              // 48
    u32 MeshIndex;
    u32 MaterialIndex;
    u32 DrawGroup;                  // which draws it can end up in: see phase 6, step 7
    u32 Flags;                      // bit 0: in use; bit 1: mirrored; bit 2: see-through
};

struct GpuMesh final {              // 80 bytes
    GpuPointer Positions;
    GpuPointer Attributes;
    glm::vec4 BoundingSphere;
    f32 LodErrors[kMaxMeshLods];
    GpuPointer Meshlets;            // phase 13
    u32 LodCount;                   // 0 until the mesh is on the GPU: its instances are then skipped
    u32 Padding;
};

/** @brief One possible draw: a mesh at one level of detail with one pipeline. */
struct GpuDrawRecord final {        // 16 bytes
    u32 IndexCount;
    u32 FirstIndex;
    u32 Bucket;                     // one per (pipeline, geometry block)
    u32 Padding;
};

struct GpuMaterial final {          // 80 bytes
    glm::vec4 BaseColorFactor;
    glm::vec3 EmissiveFactor;
    f32 MetallicFactor;
    f32 RoughnessFactor, NormalScale, OcclusionStrength, AlphaCutoff;
    u32 BaseColorTexture, MetallicRoughnessTexture, NormalTexture, OcclusionTexture;
    u32 EmissiveTexture;
    u32 SamplerIndex;
    u32 Flags;
    u32 Padding;
};
```

**An instance's number is its place in the instance buffer,** which is also `InstanceHandle::Index`. Picking writes that
number into the image.
