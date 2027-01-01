# The frame graph

The frame graph organizes everything the GPU draws in one frame. You describe the frame as a list of passes. A pass is
one step of the work, such as drawing the shadow map or blurring the picture. For each pass, you say which textures and
buffers it reads, which ones it writes, and which commands it records.

From that list, the graph works out the parts that are easy to get wrong by hand:

- It leaves out every pass whose result nobody uses.
- It creates the textures that only exist during the frame, and it reuses their memory.
- It decides whether a texture has to be kept after a pass has drawn into it.
- It tells the GPU when one pass has to wait for another.

The graph runs the passes in the order in which you add them. It never changes that order.

This document first shows how to write a pass. It then follows one example frame through the graph, so that you can see
what the graph does with your passes. The comments in
[`frame_graph.cppm`](../../../engine/renderer/frame_graph/frame_graph.cppm) describe every function in detail.

## Contents

- [Words used in this document](#words-used-in-this-document)
- [Writing your first pass](#writing-your-first-pass)
- [Drawing into images](#drawing-into-images)
- [Using an image that the graph doesn't own](#using-an-image-that-the-graph-doesnt-own)
- [One frame from start to end](#one-frame-from-start-to-end)
- [What `Compile` does: an example](#what-compile-does-an-example)
- [How the passes are recorded](#how-the-passes-are-recorded)
- [When something goes wrong](#when-something-goes-wrong)
- [Adding a new type of resource](#adding-a-new-type-of-resource)
- [What doesn't work yet](#what-doesnt-work-yet)
- [Where to find the code](#where-to-find-the-code)

## Words used in this document

| Word | Meaning |
| --- | --- |
| Pass | A pass is one step of the frame. It has a setup function, which says what the pass uses, and an execute function, which records the commands for the GPU. |
| Resource | A resource is a texture or a buffer that a pass reads or writes. |
| Transient resource | A transient resource belongs to the graph and is only used during one frame. Most textures that a frame draws into are transient. |
| Imported resource | An imported resource belongs to something outside the graph. The image of the window is one. |
| Handle | A handle is a small value that stands for a resource. You work with handles while you build the graph, because the real textures don't exist yet at that point. |
| Attachment | An attachment is an image that a pass draws into. It holds either colors or depth. |
| Layout | The layout is the way in which the GPU stores an image in memory. Drawing into an image and reading it in a shader need different layouts. |
| Barrier | A barrier is a command that makes the GPU finish one use of a resource before it starts the next one. It also changes the layout of an image. |

## Writing your first pass

This pass reads the picture of the scene and draws a blurred copy of it into a new texture. `sceneColor` is the handle
that stands for the picture of the scene. It comes from the pass that drew the scene.

```cpp
// `B` is the graphics backend, such as `VulkanBackend`.
using Texture = FrameGraphTexture<B>;

// This describes how the pass uses its input: the fragment shader reads it as a texture.
constexpr ResourceUsage kSampled{
    .Stages = PipelineStage::FragmentShader,
    .Access = AccessFlags::ShaderSampledRead,
    .Layout = ImageLayout::ShaderReadOnly,
};

// Describe the new texture once at startup, and again when its size changes. The passes only need the id.
const TransientTextureID blurTexture = device.GetTransientRegistry().Register(TextureDescriptor{
    .Extents = Extent3D{ 1920, 1080, 1 },
    .Format = Format::RGBA16Float,
    .Usage = TextureUsage::RenderTarget | TextureUsage::Sampled,
});

// The setup function fills in this struct, and the execute function reads it.
struct BlurData {
    FrameGraphHandle<Texture> Input;
    typename B::Pipeline Pipeline;
};

// The setup function stores the result here, so that later passes can read it.
FrameGraphHandle<Texture> blurred;

graph.AddPass<BlurData>(
    "Blur",

    // This is the setup function. It says what the pass uses.
    [&](FrameGraph<B>::Builder &builder, BlurData &data) {
        data.Input = builder.Read(sceneColor, kSampled);
        data.Pipeline = blurPipeline;

        blurred = builder.Create<Texture>("Blurred", blurTexture);
        blurred = builder.AddColorAttachment(blurred);
    },

    // This is the execute function. It records the commands for the GPU.
    [](const BlurData &data, FrameGraphPassContext<B> &context) {
        // This is how an execute function gets the real texture and its size. The shader will need both, but the
        // command list can't pass them on yet.
        const Texture &input = context.Resources.Get(data.Input);
        const Extent3D size = input.Image().Extents;

        context.Commands.BindPipeline(data.Pipeline);
        context.Commands.Draw(3, 1, 0, 0);
    });
```

The engine has one real pass so far, which draws a triangle. You can find it in
[`triangle_pass.cppm`](../../../engine/renderer/passes/triangle_pass.cppm).

### The setup function

`AddPass` calls the setup function right away, before it returns. No texture exists at that point, so the setup function
only works with handles. It uses the builder to say what the pass does:

| Function | What it says about the pass |
| --- | --- |
| `Create` | The pass needs a new transient resource, and it will be the first one to write it. |
| `Read` | The pass reads a resource. |
| `Write` | The pass changes a resource, for example in a compute shader. |
| `AddColorAttachment` | The pass draws colors into an image. |
| `SetDepthAttachment` | The pass uses an image for its depth test. |
| `MarkSideEffect` | The pass must always run, even if no other pass uses its result. |

The graph knows nothing else about the pass, so what you say here has to be true. Suppose a pass says that its fragment
shader reads a texture, but its vertex shader reads it too. The GPU may then read the texture before it's finished. The
graph can't notice this mistake. Vulkan's validation layer often can, and it's on by default in a Debug build.

### The execute function

The graph calls the execute function later, when it records the frame. By then the real textures exist, and
`context.Resources.Get` returns them. If the graph has left the pass out, its execute function never runs.

The execute function can't capture any variables. If you try, the code doesn't compile. There are two reasons for this
rule. The function runs later than the code around it, so a captured reference could point to a variable that is already
gone. Several execute functions may also run at the same time on different threads, and captured variables would make it
easy for two of them to change the same data.

Instead, the setup function stores everything that the execute function needs in the data struct of the pass. The graph
keeps this struct until the next `Reset`.

### Keep the handle that you get back

`Create`, `Read`, `Write`, `AddColorAttachment` and `SetDepthAttachment` all return a handle. This handle belongs to the
pass that called the function, and the execute function of that pass has to use it. In the example above, the execute
function uses `data.Input` and not `sceneColor`. If a pass uses a handle that belongs to another pass, the graph reports
a mistake.

When a pass writes a resource, its contents change. The old handle stands for contents that don't exist anymore, so you
can't use it after that. Always replace it with the new one:

```cpp
depth = builder.Write(depth, kStorageWrite);
```

This rule also keeps your passes in a working order. A pass can only read a texture if it has the handle, and it only
gets the handle from the pass that wrote the texture. So the pass that writes always comes first. If you use an old
handle after another pass has written the resource, the graph reports a mistake.

## Drawing into images

A pass that draws says which images it draws into, and the graph takes care of the rest:

```cpp
albedo = builder.AddColorAttachment(albedo);
normal = builder.AddColorAttachment(normal);
depth = builder.SetDepthAttachment(depth, { .Load = LoadOp::Load });
```

The graph starts the drawing before it calls the execute function, and ends it afterwards. It also sets the viewport and
the scissor rectangle to the whole image. The execute function only binds a pipeline and draws.

There are three rules:

- Call `AddColorAttachment` in the same order as the outputs of the shader. The first call is for output 0, and the
  second one is for output 1. If the order is different, each output lands in the wrong image.
- Give all attachments of a pass the same size.
- Use at most eight color attachments and one depth attachment in a pass.

The `Load` option says what the image should hold when the pass starts to draw:

| Option | What it does |
| --- | --- |
| `LoadOp::Clear` | The GPU fills the image with one value first. This is the default. Without another value, colors become 0, and depth becomes 0 too. The engine stores depth in reverse, so 0 is the farthest distance. |
| `LoadOp::Load` | The image keeps what was drawn into it before. If nothing has been drawn into it yet, the graph reports a mistake. |
| `LoadOp::DontCare` | The image may hold anything. Only use this if the pass draws over every pixel. |

You don't have to say whether the image should be kept after the pass, which is the store operation in Vulkan. The graph
keeps the image if a later pass uses it, or if it's imported.

## Using an image that the graph doesn't own

The image of the window belongs to the swapchain and not to the graph. `Import` makes such an image available to the
passes. You have to tell the graph how the image was used before, and how it will be used afterwards:

```cpp
target = graph.Import("Window", FrameGraphTexture<B>::Wrap(image), ImportState{
    .Initial = { .Stages = PipelineStage::ColorAttachmentOutput, .Layout = ImageLayout::Undefined },
    .Final = { .Layout = ImageLayout::Present },
});
```

`Initial` describes the last use before the graph gets the image. The first pass that uses the image waits for it. The
layout `Undefined` means that the old contents don't matter and can be thrown away.

`Final` describes the next use after the graph is done. In this example, the window shows the image next. The graph
brings the image into the right layout for that, even if no pass has drawn into it.

Keep these rules in mind:

- If you import the window's image, `Initial` needs the stage that is shown above. The GPU waits at that stage until the
  window has released the image. If you leave it out, the GPU may change the image while the window still shows it, and
  the validation layer doesn't warn you.
- If a resource keeps its contents from one frame to the next, always give it a `Final` state. In the next frame, use
  exactly the same state as `Initial`.
- The graph never leaves out a pass that writes an imported resource, because something outside the graph will use it.

## One frame from start to end

Create one `FrameGraph` at startup and use it for every frame. The graph keeps its memory when you call `Reset`, so
after the first few frames it doesn't allocate anymore. This is what the renderer does in each frame:

```cpp
// The GPU has finished the old frame by now, so its textures can be used again.
device.Transients().ResetFrame();
graph.Reset();
frame.BeginFrame(frameIndex);

// Call `Import` and `AddPass` here.

// This works out what the GPU has to do, and then records it.
graph.Compile();
const bool drawn = graph.Execute(frame);

frame.EndFrame();
queue.Submit(frame.Lists(QueueType::Graphics), waits, signals);
```

`Execute` returns `false` if it couldn't draw the frame. This happens if the graph contains a mistake, or if the GPU has
no memory left for a texture. Submit the frame even then. Its command list doesn't draw anything, but it still prepares
the window's image so that the window can show it.

## What `Compile` does: an example

`Compile` looks at all passes of the frame and plans the work in six steps. This example shows what happens in each of
them. The frame draws a shadow map, a scene with lighting, and a bloom effect. It also has two passes for debugging, and
nobody looks at their result.

| Pass | Reads | Creates or writes |
| --- | --- | --- |
| Shadow | | ShadowMap (16 MB) |
| GBuffer | | Albedo (8 MB) and Depth (8 MB) |
| Lighting | ShadowMap, Albedo and Depth | HDR (16 MB) |
| DebugStats | | StatsBuffer |
| DebugOverlay | StatsBuffer | DebugImage |
| Bloom | HDR | BloomTexture (4 MB) |
| Tonemap | HDR and BloomTexture | Backbuffer, which is the imported image of the window |

The next picture shows the same frame. The boxes are passes, and the rounded shapes are resources. The gray ones are
left out in step 2.

```mermaid
flowchart LR
    Shadow["Shadow"] --> SM(["ShadowMap"])
    GBuffer["GBuffer"] --> AL(["Albedo"])
    GBuffer --> DE(["Depth"])

    SM --> Lighting["Lighting"]
    AL --> Lighting
    DE --> Lighting
    Lighting --> HDR(["HDR"])

    HDR --> Bloom["Bloom"]
    Bloom --> BT(["BloomTexture"])

    HDR --> Tonemap["Tonemap"]
    BT --> Tonemap
    Tonemap --> BB(["Backbuffer"])

    DebugStats["DebugStats"] --> SB(["StatsBuffer"])
    SB --> DebugOverlay["DebugOverlay"]
    DebugOverlay --> DI(["DebugImage"])

    classDef dead fill:#f0f0f0,stroke:#b0b0b0,color:#8a8a8a,stroke-dasharray: 4 3
    class DebugStats,SB,DebugOverlay,DI dead
```

### Step 1: Count the readers

The graph counts how many passes read each resource. The code calls this number the reference count.

| Resource | Passes that read it | Number |
| --- | --- | --- |
| ShadowMap | Lighting | 1 |
| Albedo | Lighting | 1 |
| Depth | Lighting | 1 |
| HDR | Bloom and Tonemap | 2 |
| BloomTexture | Tonemap | 1 |
| StatsBuffer | DebugOverlay | 1 |
| DebugImage | None | 0 |
| Backbuffer, after Tonemap has written it | None | 0 |

### Step 2: Leave out the passes that nobody needs

The graph starts with the resources that nobody reads. The code calls this step culling.

1. Nobody reads DebugImage, and DebugOverlay has no other result. The graph leaves out DebugOverlay.
2. DebugOverlay was the only pass that read StatsBuffer, so now nobody reads StatsBuffer either. The graph leaves out
   DebugStats too.
3. Nobody reads Backbuffer, but it is imported, and the window will show it. The graph keeps Tonemap.

The two passes that are left out never run, and the graph never creates StatsBuffer or DebugImage. This is why you can
turn off one debug pass without having to think about the passes that only worked for it.

### Step 3: Number the passes

The remaining passes get a number, in the order in which they were added:

| Position | 0 | 1 | 2 | 3 | 4 |
| --- | --- | --- | --- | --- | --- |
| Pass | Shadow | GBuffer | Lighting | Bloom | Tonemap |

The graph doesn't need to sort them. A pass can only read what an earlier pass has written, as
[explained above](#keep-the-handle-that-you-get-back), so the order is already right.

### Step 4: Find out how long each resource is needed

For each resource, the graph notes the first and the last pass that uses it. This range is the lifetime of the
resource.

```
 Position                0         1         2         3         4
 Pass                  Shadow   GBuffer   Lighting   Bloom    Tonemap

 ShadowMap     16 MB     ●━━━━━━━━━━━━━━━━━━━●
 Albedo         8 MB               ●━━━━━━━━━●
 Depth          8 MB               ●━━━━━━━━━●
 HDR           16 MB                         ●━━━━━━━━━━━━━━━━━━━●
 BloomTexture   4 MB                                   ●━━━━━━━━━●
```

The graph uses this in two ways. It knows which textures are never needed at the same time, such as ShadowMap and
BloomTexture, so they can use the same memory. It also knows that the GPU has to keep what a pass has drawn only if a
later pass uses it.

### Step 5: Plan the memory

Vulkan doesn't use this step yet, because the engine can't place two different textures in the same memory there. Until
it can, textures are only reused as a whole. If two textures have the same description and are never needed at the same
time, the graph uses one image for both of them.

On a backend that supports memory aliasing, different resources can use the same memory at different times. The graph
then plans one large block of memory for all transient resources. It starts with the largest resource and gives each one
the lowest free offset. An offset is free if no resource with an overlapping lifetime already uses that memory.

| Resource | Size | Needed at positions | Starts at | Reason |
| --- | --- | --- | --- | --- |
| ShadowMap | 16 MB | 0 to 2 | 0 MB | The block is still empty. |
| HDR | 16 MB | 2 to 4 | 16 MB | ShadowMap is needed at position 2 too, so HDR starts where ShadowMap ends. |
| Albedo | 8 MB | 1 to 2 | 32 MB | ShadowMap and HDR are both needed at position 2 too. |
| Depth | 8 MB | 1 to 2 | 40 MB | The first 40 MB are all in use at position 2. |
| BloomTexture | 4 MB | 3 to 4 | 0 MB | ShadowMap isn't needed anymore at position 3, so its place is free. |

This is what the block of memory holds at each position:

```
              0 MB         16 MB        32 MB      40 MB      48 MB
              ├────────────┼────────────┼──────────┼──────────┤
 Position 0   │ ShadowMap  │            │          │          │
 Position 1   │ ShadowMap  │            │ Albedo   │ Depth    │
 Position 2   │ ShadowMap  │ HDR        │ Albedo   │ Depth    │
 Position 3   │ Bloom      │ HDR        │          │          │
 Position 4   │ Bloom      │ HDR        │          │          │
              └────────────┴────────────┴──────────┴──────────┘
```

Without sharing, the five textures would take 52 MB. With this plan, they take 48 MB. No plan could do better here,
because 48 MB are needed at the same time at position 2. A frame with a long chain of effects saves much more, because
each effect only needs the result of the one before it.

### Step 6: Plan the barriers

The graph goes through the passes once more and remembers how each resource was used last. It plans a barrier whenever a
pass uses a resource in a different way than before. Two passes that write the same resource also get a barrier between
them, even if both write it in the same way.

| Pass | Resource | Used before as | Used now as | Barrier |
| --- | --- | --- | --- | --- |
| Shadow | ShadowMap | New in this frame | Depth attachment | Yes |
| GBuffer | Albedo | New in this frame | Color attachment | Yes |
| GBuffer | Depth | New in this frame | Depth attachment | Yes |
| Lighting | ShadowMap | Depth attachment | Texture in a shader | Yes |
| Lighting | Albedo | Color attachment | Texture in a shader | Yes |
| Lighting | Depth | Depth attachment | Texture in a shader | Yes |
| Lighting | HDR | New in this frame | Color attachment | Yes |
| Bloom | HDR | Color attachment | Texture in a shader | Yes |
| Bloom | BloomTexture | New in this frame | Color attachment | Yes |
| Tonemap | HDR | Texture in a shader | Texture in a shader | No |
| Tonemap | BloomTexture | Color attachment | Texture in a shader | Yes |
| Tonemap | Backbuffer | The `Initial` state of the import | Color attachment | Yes |
| After the last pass | Backbuffer | Color attachment | The `Final` state of the import | Yes |

Tonemap needs no barrier for HDR. Bloom has already read HDR in the same way, and two passes may read a texture at the
same time.

A resource that is new in this frame still gets a barrier, because its memory isn't new. Another texture may have used
it earlier in this frame, or the GPU may still be working on the frame before. The barrier waits for that work and
throws away the old contents. This is why a transient texture never holds what it held in the last frame.

## How the passes are recorded

`Execute` first gets all textures and buffers that the frame needs. Then it does the following for each pass:

1. It records all barriers of the pass.
2. It starts the drawing, if the pass has attachments.
3. It calls the execute function.
4. It ends the drawing.

`RecordParallel` does the same work on several threads. It splits the passes into groups, and each group gets a command
list of its own. The GPU receives the same commands in the same order as with `Execute`. The renderer uses `Execute`
today.

Write every execute function so that it also works with `RecordParallel`. This means that it must not change any data
that another pass uses. If it needs separate memory for each thread, use `JobSystem::CurrentWorkerIndex()` to choose it.

In a Debug build, tools such as RenderDoc show the name of each pass. In a Release build, start the program with
`--debug-names=on` to get the names. The profiler measures how long each pass takes, and [its
document](../../core/profiler.md) explains how to look at the times.

## When something goes wrong

If the graph finds a mistake in your passes, it writes a message to the log. The message names the pass and the resource
and says what is wrong. A Debug build stops at that point. A Release build goes on, but it doesn't draw anything until a
frame comes without the mistake.

Some problems don't cause a message:

| What you see | What the reason usually is |
| --- | --- |
| A pass never runs. | No other pass reads its result. If the result is used outside the graph, call `MarkSideEffect`. |
| Several passes in a row never run. | Nobody uses the result of the last one, so the graph has left out the others as well. |
| A texture contains garbage. | The pass uses `LoadOp::DontCare` but doesn't draw over every pixel. |
| The picture is wrong on one GPU, or only sometimes. | A pass uses a resource in a different way than its setup function says. Run a Debug build and look for messages of the validation layer. |
| An imported resource loses its contents between two frames. | Its `Initial` state has the layout `Undefined`, or it isn't the same as the `Final` state of the frame before. |
| Two attachments have swapped pictures. | The calls of `AddColorAttachment` are in a different order than the outputs of the shader. |

To see what the graph has done, call `ToDot` after `Compile`. It describes the whole graph as text, and a GraphViz
viewer turns that text into a picture. Passes that were left out are gray.

## Adding a new type of resource

The engine already has `FrameGraphTexture` and `FrameGraphBuffer`, so you rarely need this. A new type needs two
functions. `Acquire` gets the real image or buffer for this frame, and `AppendBarrier` adds a barrier for it:

```cpp
template <RendererBackend B> struct MyTexture {
    using Descriptor = TransientTextureID;

    void Acquire(const Descriptor &descriptor, const TransientRequest &request, const FrameGraphContext<B> &context) {
        const auto acquired = context.Device.Transients().Acquire(descriptor, request);

        mImage = acquired.Image;
        mLastUsage = acquired.LastUsage;
    }

    void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) const {
        ResourceUsage before = barrier.Before;

        // `Before` is empty the first time a frame uses the texture. The graph doesn't know who used the image
        // last, but the pool does. The old contents aren't needed, so the layout is `Undefined`.
        if (ResourceUsage{} == before) {
            before = mLastUsage;
            before.Layout = ImageLayout::Undefined;
        }

        batch.ImageBarriers.push_back({ .Image = mImage, .Before = before, .After = barrier.After });
    }

private:
    typename B::Image mImage;
    ResourceUsage mLastUsage;
};
```

If passes should be able to draw into the new type, give it an `Image` function as well. Also add a `template class`
line for it in [`vulkan_renderer.cpp`](../../../engine/vulkan/vulkan_renderer.cpp). The compiler then checks the whole
type, and not only the functions that something already calls. The comments in
[`frame_graph_concepts.cppm`](../../../engine/renderer/frame_graph/frame_graph_concepts.cppm) describe everything else
that a type can have.

## What doesn't work yet

- An execute function can only bind a pipeline and draw. The command list can't copy anything, start compute work, or
  pass a texture or a value to a shader. Phases 4 and 6 of [the renderer
  plan](../../../.claude/plans/renderer-engine-integration/README.md) add this.
- All passes run on the graphics queue, even if a pass names another queue.
- Vulkan can't place two different textures in the same memory yet. [Step 5](#step-5-plan-the-memory) explains what
  happens instead.
- `GetDescriptor` returns an empty description for an imported resource. Ask the resource itself for its size.

## Where to find the code

| File | What you find there |
| --- | --- |
| [`frame_graph.cppm`](../../../engine/renderer/frame_graph/frame_graph.cppm) | This file contains the functions that you call to build and record a graph. |
| [`frame_graph_core.cpp`](../../../engine/renderer/frame_graph/frame_graph_core.cpp) | This file contains the six steps of `Compile`. |
| [`renderer_impl.cppm`](../../../engine/renderer/renderer_impl.cppm) | The `Render` function in this file runs the whole frame. |
| [`transient_pool.cppm`](../../../engine/renderer/common/transient_pool.cppm) | This file contains the pool that the transient textures and buffers come from. |
| [`tests/src/renderer/frame_graph/`](../../../tests/src/renderer/frame_graph/) | These tests contain many small graphs that you can use as examples. |
