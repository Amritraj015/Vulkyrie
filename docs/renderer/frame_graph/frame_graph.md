# The Frame Graph

## What this is

A frame graph is a to-do list for one frame of rendering, plus the bookkeeping that makes the list
run correctly.

You describe your frame as a set of **passes** — shadow map, g-buffer, lighting, bloom, tonemap. For
each pass you write down two things:

1. **What it needs and what it produces.** "I read the depth buffer, I write the HDR target."
2. **The GPU work it records.** The actual draw calls.

You do *not* write down what order the passes run in, which render targets are allowed to share
memory, when a texture can be thrown away, or where the synchronisation goes. The graph works all of
that out for you, from your declarations, every frame.

```mermaid
flowchart LR
    subgraph You["You write this"]
        direction TB
        Y1["A list of passes"]
        Y2["What each pass reads"]
        Y3["What each pass writes"]
    end

    subgraph Derived["The graph figures out this"]
        direction TB
        G1["The order passes run in"]
        G2["Which passes nobody needs<br/>(they get skipped)"]
        G3["When each texture is acquired<br/>and handed back"]
        G4["Which textures can share<br/>the same GPU memory"]
        G5["Which synchronisation<br/>barriers to emit"]
    end

    You ==> Derived
```

If you have used a build system like `make`, this will feel familiar. You declare which files a rule
reads and writes; the build system derives the order, skips work nothing needs, and never asks you to
maintain a dependency list by hand. A frame graph does the same job for rendering passes.

### Why bother

| Doing it by hand                                                                            | With the frame graph                                                     |
| ------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------- |
| You call passes in a fixed order and hope it is still right after someone adds a pass.      | Order is derived from the data. Add a pass anywhere; the order follows.  |
| Turning off a debug feature means remembering to also skip the three passes that fed it.    | Work nothing consumes is detected and skipped automatically.             |
| Every render target is allocated for the whole frame, so peak GPU memory is the sum of all. | Targets whose lifetimes do not overlap share the same bytes.             |
| You hand-place barriers, and a missing one is a corruption bug you find three weeks later.  | Transitions are derived from what each pass declared.                    |
| Recording passes on several threads means auditing every pass for order dependencies.       | Recording is order-independent by construction, so it can be fanned out. |

This is the engine's single render-pass organiser. Graphics backends do not build their own — a
backend supplies **resource types** (what a texture actually is) and consumes the plan the graph
produces. The graph is templated on the backend trait struct, `FrameGraph<B>`, so everything it hands
a pass — the device, the command list, the resources — is a concrete type rather than something to
cast out of a `void *`.

This document explains the API, the vocabulary, and — in detail, with a worked example — what
happens when you call `Compile()`. It is meant to be read alongside the modules; the modules are the
source of truth.

## Table of contents

- [Quick start](#quick-start)
- [The vocabulary](#the-vocabulary)
- [Writing a pass](#writing-a-pass)
  - [Setup and execute run at different times](#setup-and-execute-run-at-different-times)
    - [Why pass bodies cannot capture](#why-pass-bodies-cannot-capture)
  - [Declaring what a pass touches](#declaring-what-a-pass-touches)
  - [Versions: why `Write` hands you a new handle](#versions-why-write-hands-you-a-new-handle)
- [The frame loop](#the-frame-loop)
- [How compilation works](#how-compilation-works)
  - [The example we will follow](#the-example-we-will-follow)
  - [Step 1 — Count who uses what](#step-1--count-who-uses-what)
  - [Step 2 — Cull the passes nobody needs](#step-2--cull-the-passes-nobody-needs)
  - [Step 3 — Decide the execution order](#step-3--decide-the-execution-order)
  - [Step 4 — Work out resource lifetimes](#step-4--work-out-resource-lifetimes)
  - [Step 5 — Plan the shared memory](#step-5--plan-the-shared-memory)
  - [Step 6 — Build the barriers](#step-6--build-the-barriers)
  - [What you can inspect afterwards](#what-you-can-inspect-afterwards)
  - [When compilation does something you did not expect](#when-compilation-does-something-you-did-not-expect)
- [Running the compiled frame](#running-the-compiled-frame)
- [API reference](#api-reference)
  - [`FrameGraphHandle<T>`](#framegraphhandlet)
  - [`FrameGraph<B>::Builder`](#framegraphbbuilder)
  - [`FrameGraph<B>`](#framegraphb)
  - [`FrameGraphResources<B>`](#framegraphresourcesb)
  - [`FrameGraphConfig`](#framegraphconfig)
  - [`FrameGraphContext<B>` and `FrameGraphPassContext<B>`](#framegraphcontextb-and-framegraphpasscontextb)
  - [`ResourceUsage` and `ResourceBarrier`](#resourceusage-and-resourcebarrier)
  - [`TransientRequest`, `ResourceMemoryRequirements` and `ResourcePlacement`](#transientrequest-resourcememoryrequirements-and-resourceplacement)
    - [The two kinds of aliasing](#the-two-kinds-of-aliasing)
  - [`FrameGraphAliasingReport`](#framegraphaliasingreport)
  - [`FrameGraphBlackboard`](#framegraphblackboard)
- [Adding your own resource type](#adding-your-own-resource-type)
- [Under the hood](#under-the-hood)
  - [The core and the typed facade](#the-core-and-the-typed-facade)
  - [Three levels: node, entry, storage](#three-levels-node-entry-storage)
  - [Where the memory comes from](#where-the-memory-comes-from)
- [Rules of thumb](#rules-of-thumb)
- [Known limitations](#known-limitations)
- [See also](#see-also)

## Quick start

A complete frame, start to finish:

```cpp
using Texture = FrameGraphTexture<B>;          // B is your backend trait struct

FrameGraph<B> graph{ device };                 // create once, keep it, reuse it every frame

// --- every frame from here ---
graph.Reset();                                 // empty the graph, keep its memory

struct BlurData {
    FrameGraphHandle<Texture> Input;
    FrameGraphHandle<Texture> Output;
};

const BlurData &blur = graph.AddPass<BlurData>(
    "Blur",

    // SETUP - runs right now, inside AddPass. Declare what the pass touches. May capture freely.
    [sceneColor](FrameGraph<B>::Builder &builder, BlurData &data) {
        TextureDescriptor target;
        target.Width  = 1920;
        target.Height = 1080;
        target.Format = Format::RGBA16Float;

        data.Input  = builder.Read(sceneColor, SAMPLED);
        data.Output = builder.Create<Texture>("BlurTarget", target, COLOR_ATTACHMENT);
    },

    // EXECUTE - runs later, during Execute(). Records the GPU work. Must NOT capture.
    [](const BlurData &data, FrameGraphPassContext<B> &ctx) {
        const Texture &input  = ctx.Resources.Get(data.Input);
        const Texture &output = ctx.Resources.Get(data.Output);

        ctx.Commands.BindRenderTarget(output.Image());
        // ... record the blur ...
    });

// ... more AddPass calls ...

graph.Compile();                               // work out order, culling, memory, barriers
graph.Execute(frame);                          // run it, against this frame in flight
```

Four things to notice, because they surprise people:

- **The setup function has already run by the time `AddPass` returns.** It is not stored for later.
- **The execute function runs much later**, and does not run at all if the pass turns out to be
  unnecessary.
- **The execute function cannot capture.** It has to convert to a plain function pointer, so
  everything it needs travels in the pass data struct. See
  [why pass bodies cannot capture](#why-pass-bodies-cannot-capture).
- **`Create` returns a handle, not a texture.** Nothing is acquired during setup. The real texture
  appears just before the pass runs.

## The vocabulary

These words appear throughout the code, its comments, and the rest of this document.

| Term                   | What it means                                                                                                                                                       |
| ---------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Pass**               | One unit of rendering work: a setup function that declares dependencies, and an execute function that records the GPU work.                                       |
| **Resource**           | Something a pass reads or writes — a texture, a buffer. Either *transient* or *imported*.                                                                         |
| **Transient**          | Acquired and released by the graph inside a single frame. Most render targets are transient. Only transients can share memory with each other.                    |
| **Imported**           | Owned by someone else — the swapchain image, a persistent scene buffer. The graph schedules around it but never acquires or releases it.                          |
| **Resource type**      | The C++ type that knows how to take the thing from the transient pool (`FrameGraphTexture<B>`). Not the same as a *backend*, which means a graphics API: Vulkan. |
| **Version**            | Every write to a resource produces a new version of it, as a new `ResourceNode` on the same entry. A version is identified by that node's id, not by a counter.    |
| **Rename**             | Writing a resource you did not create. The pass consumes the current version and produces the next one. This is what puts two passes that modify the same resource in a defined order. |
| **Culling**            | Skipping passes whose output nothing uses — and then the passes that only existed to feed *those*.                                                                |
| **Side effect**        | A pass whose result leaves the graph: presenting to the screen, reading back to the CPU. These are never culled.                                                  |
| **Usage**              | How a pass touches a resource, expressed as masks the backend defines (pipeline stage, access, layout, queue). The graph never interprets them.                   |
| **Barrier**            | The synchronisation the GPU needs when a resource changes how it is being used — written as a render target, then read as a texture, for example.                 |
| **Aliasing**           | Letting two resources whose lifetimes do not overlap occupy the same GPU memory. Two mechanisms do this — see [the two kinds of aliasing](#the-two-kinds-of-aliasing). |
| **Lifetime**           | The execution-order interval `[FirstUse, LastUse]` a resource is live over. What both aliasing mechanisms key off.                                                |
| **Placement**          | The byte offset the aliasing plan assigned to a resource inside the shared block of memory.                                                                       |
| **Discard**            | The barrier at the first use of a resource that inherited another one's memory. It tells the GPU: whatever is in these bytes is rubbish, do not preserve it.      |
| **Execution position** | A pass's slot in the compiled order — 0, 1, 2… This is *not* its `FrameGraphPassID`, which is the order you declared it in.                                       |

## Writing a pass

### Setup and execute run at different times

This is the single most important thing to internalise. The two lambdas you hand to `AddPass` live in
different worlds.

```mermaid
flowchart TB
    subgraph Phase1["Declaration phase - you are building the graph"]
        direction LR
        A1["AddPass: Shadow<br/><b>setup runs now</b>"] --> A2["AddPass: GBuffer<br/><b>setup runs now</b>"] --> A3["AddPass: Lighting<br/><b>setup runs now</b>"]
    end

    Phase1 --> C["Compile<br/>the graph works everything out"]

    C --> Phase2

    subgraph Phase2["Execution phase - the graph is driving"]
        direction LR
        B1["Shadow<br/><b>execute runs</b>"] --> B2["GBuffer<br/><b>execute runs</b>"] --> B3["Lighting<br/><b>execute runs</b>"]
    end
```

| | Setup function | Execute function |
| --- | --- | --- |
| **When** | Immediately, inside `AddPass` | During `Execute` / `Record` |
| **Runs if the pass is culled?** | Yes — culling has not happened yet | No |
| **What it is for** | Declaring reads, writes and creates | Recording GPU commands |
| **Can it touch a real texture?** | No, nothing exists yet | Yes, via `ctx.Resources.Get` |
| **Runs in declaration order?** | Yes, always | No — in the *compiled* order |
| **May it capture?** | Yes — it runs immediately and is never stored | **No** — it must be a plain function pointer |

Anything the execute function needs must be stored in the pass data struct by the setup function. The
graph keeps that struct alive for you until the next `Reset()`.

#### Why pass bodies cannot capture

`AddPass` requires the execute function to convert to
`void (*)(const TPassData &, FrameGraphPassContext<B> &)`. A capturing
lambda cannot, so it fails a `static_assert` with a message saying so. This is not stylistic:

- **Under `RecordParallel`, pass bodies run concurrently.** A captured reference to shared state is a
  data race the graph has no way to see. With captures gone, the only things a body can touch are its
  own pass data and its own per-worker context.
- **A pass body outlives the scope that declared it.** Setup runs inside `AddPass`; the body runs at
  `Execute`, potentially much later. A captured reference to a local is a dangling one by then.

The pass data struct is the channel that replaces captures, and it is the struct that exists for
exactly this. Setup *may* capture, so wiring it up is a one-liner:

```cpp
struct BlurData {
    FrameGraphHandle<Texture> Target;
    const FramePacket *Packet = nullptr;      // what a capture would have carried
};

graph.AddPass<BlurData>("Blur",
    [&](FrameGraph<B>::Builder &builder, BlurData &data) {
        data.Target = builder.Create<Texture>("BlurTarget", desc);
        data.Packet = &packet;                 // setup captures; the body reads it back out
    },
    [](const BlurData &data, FrameGraphPassContext<B> &ctx) {
        for (const DrawItem &item : data.Packet->Opaque) { /* ... */ }
    });
```

### Declaring what a pass touches

Inside setup you have a `Builder`. It has four methods, and they are the *only* thing the graph ever
learns about your pass.

```cpp
data.Shadow = builder.Create<Texture>("ShadowMap", desc, DEPTH_ATTACHMENT);
data.Scene  = builder.Read(sceneColor, SAMPLED);
data.Target = builder.Write(backbuffer, COLOR_ATTACHMENT);
builder.MarkSideEffect();
```

- **`Create`** makes a new transient resource *and* registers this pass as the thing that produces it.
  Creating already counts as writing, so a `Create` is one output, not two.
- **`Read`** says "I need this as an input". It gives you the same handle back, so you can chain.
- **`Write`** says "I modify this". It gives you a **new handle** — see the next section, this one
  catches people out.
- **`MarkSideEffect`** says "keep me even if my output looks unused". You need this for presenting,
  readbacks, and anything else whose real effect is invisible to the graph.

If you declare the same resource twice in one pass, the usages are merged rather than counted twice.

Because the graph only ever sees these calls, **a wrong declaration is the one failure mode to look
for**. If a pass mysteriously vanishes or a texture is released too early, the bug is almost always
a missing `Read`, a missing `MarkSideEffect`, or a dropped `Write` handle.

### Versions: why `Write` hands you a new handle

When a pass writes a resource it did not create, the graph treats it as a **rename**: the pass
consumes the current version and produces the next one.

```mermaid
flowchart LR
    P0["<b>P0</b><br/>Create(Depth)"] -->|produces| V1(["Depth v1"])
    V1 -->|consumed by| P1["<b>P1</b><br/>Write(Depth v1)"]
    P1 -->|produces| V2(["Depth v2"])
    V2 -->|consumed by| P2["<b>P2</b><br/>Read(Depth v2)"]
```

Two useful things follow from this, and they are the whole reason it works this way:

1. **Order comes for free.** P1 must run after P0, because it consumes what P0 produced. Nothing else
   in the system puts those two passes in order.
2. **Stale handles become detectable.** The graph tracks which node is an entry's current version, so
   once P1 has written it the `v1` handle no longer refers to the current version of Depth. Using it
   afterwards trips an assertion in Debug builds — which is
   telling you that two passes were declared writing the same resource with no defined order between
   them.

So always assign the returned handle back over the old one:

```cpp
depth = builder.Write(depth, DEPTH_ATTACHMENT);   // correct
builder.Write(depth, DEPTH_ATTACHMENT);           // wrong: `depth` is now stale
```

Dropping the returned handle does not undo the write — the new version still exists inside the graph.
It just leaves you holding a handle to the *old* one. A later pass that reads it trips the stale-handle
assertion in Debug, and in a Release build it silently orders itself against the wrong producer, so it
may run before the write it was supposed to see.

## The frame loop

```mermaid
flowchart LR
    R["<b>Reset()</b><br/>empty the graph,<br/>keep its memory"]
    D["<b>AddPass() × N</b><br/>declare the frame"]
    C["<b>Compile()</b><br/>six derivation steps"]
    E["<b>Execute()</b><br/>run it"]

    R --> D --> C --> E
    E -->|next frame| R
```

Create one `FrameGraph` and reuse it forever. Rebuilding the graph from scratch every frame is the
intended usage — after the first few frames it stops calling the allocator entirely, because every
internal buffer has grown to its high-water mark and `Reset` keeps that capacity.

## How compilation works

`Compile()` is where the graph earns its keep. It runs six steps, in this order, and each one feeds
the next:

```mermaid
flowchart TB
    A["<b>1. Count who uses what</b><br/>how many passes consume each resource"]
    B["<b>2. Cull</b><br/>drop passes whose output nobody needs"]
    C["<b>3. Order</b><br/>sort the survivors so producers run before consumers"]
    D["<b>4. Lifetimes</b><br/>first and last use of every resource"]
    E["<b>5. Memory plan</b><br/>pack resources with non-overlapping lifetimes together"]
    F["<b>6. Barriers</b><br/>work out every transition, batched per pass"]

    A --> B --> C --> D --> E --> F
```

The order matters. You cannot know a resource's lifetime until you know the execution order, and you
cannot know which resources need a discard barrier until you know which ones inherited someone
else's memory — which is why the memory plan comes before the barriers.

Calling `Compile()` a second time without a `Reset()` in between does nothing; the graph notices it
is already compiled and returns immediately.

### The example we will follow

Rather than describe each step abstractly, here is one frame that we will run through all six steps.
It is a small deferred renderer with a bloom pass and two debug passes that turn out to be
unnecessary.

| Pass | Declares | Notes |
| --- | --- | --- |
| **P0 Shadow** | creates `ShadowMap` (16 MB) | |
| **P1 GBuffer** | creates `Albedo` (8 MB), `Depth` (8 MB) | |
| **P2 Lighting** | reads `ShadowMap`, `Albedo`, `Depth`; creates `HDR` (16 MB) | |
| **P3 DebugStats** | creates `StatsBuf` | |
| **P4 DebugOverlay** | reads `StatsBuf`; creates `DebugImage` | nothing ever reads `DebugImage` |
| **P5 Bloom** | reads `HDR`; creates `BloomTex` (4 MB) | |
| **P6 Tonemap** | reads `HDR`, `BloomTex`; writes `Backbuffer` | `Backbuffer` is imported |

As declared, it looks like this. Rectangles are passes, ovals are resources:

```mermaid
flowchart LR
    P0["P0 Shadow"] --> SM(["ShadowMap"])
    P1["P1 GBuffer"] --> AL(["Albedo"])
    P1 --> DE(["Depth"])

    SM --> P2["P2 Lighting"]
    AL --> P2
    DE --> P2
    P2 --> HDR(["HDR"])

    P3["P3 DebugStats"] --> SB(["StatsBuf"])
    SB --> P4["P4 DebugOverlay"]
    P4 --> DI(["DebugImage"])

    HDR --> P5["P5 Bloom"]
    P5 --> BT(["BloomTex"])

    HDR --> P6["P6 Tonemap"]
    BT --> P6
    P6 --> BB(["Backbuffer<br/>imported"])

    style DI fill:#ffd7d7,stroke:#c04040,color:#1a1a1a
```

`DebugImage` is highlighted because it is a dead end: it is produced, and then nothing consumes it.
That single fact is enough for the graph to delete two passes.

### Step 1 — Count who uses what

The graph counts two independent things.

First, for each **pass**, how many of its outputs are still considered useful — its *live output
count*. It starts as simply the number of resources the pass writes:

```
 P0 Shadow        1        P4 DebugOverlay  1
 P1 GBuffer       2        P5 Bloom         1
 P2 Lighting      1        P6 Tonemap       1
 P3 DebugStats    1
```

Second, for each **resource version**, how many passes read it:

```
 ShadowMap  v1    1        BloomTex    v1   1
 Albedo     v1    1        Backbuffer  v1   1
 Depth      v1    1        Backbuffer  v2   0   ← nobody
 HDR        v1    2        DebugImage  v1   0   ← nobody
 StatsBuf   v1    1
```

Two versions have no consumers at all, and both are therefore candidates for deletion. One of them
survives anyway — that is the next step.

> **Why "live outputs" and not "number of writes"?** Because `Create` already registers a write. If
> creates were counted separately, every pass that creates something would start with a count of at
> least 2 and could never reach zero — which would silently make culling do nothing at all.

### Step 2 — Cull the passes nobody needs

Every resource version with zero consumers goes on a worklist. The graph drains it:

```mermaid
flowchart TB
    W1["<b>Backbuffer v2</b> has no consumers<br/>→ produced by P6 Tonemap"] --> W2{"Does P6 have<br/>side effects?"}
    W2 -->|"Yes — it writes an<br/>imported resource"| W3["<b>Keep P6.</b><br/>Stop here."]

    W4["<b>DebugImage</b> has no consumers<br/>→ produced by P4 DebugOverlay"] --> W5{"Does P4 have<br/>side effects?"}
    W5 -->|No| W6["P4's live outputs: 1 → 0<br/><b>Cull P4</b>"]
    W6 --> W7["P4 was the only reader of StatsBuf,<br/>so StatsBuf drops to 0 consumers"]
    W7 --> W8["→ produced by P3 DebugStats<br/>live outputs: 1 → 0<br/><b>Cull P3</b>"]

    style W3 fill:#d7f2d7,stroke:#40a040,color:#1a1a1a
    style W6 fill:#ffd7d7,stroke:#c04040,color:#1a1a1a
    style W8 fill:#ffd7d7,stroke:#c04040,color:#1a1a1a
```

Notice what happened in each branch:

- **`Backbuffer v2` is unread, but Tonemap survives.** Writing an imported resource makes a pass
  side-effecting automatically — an imported resource is visible outside the graph, so writing one
  *is* the point of the pass. This is why you rarely need `MarkSideEffect()` by hand: it is implied
  whenever you write something you imported.
- **Culling cascades.** Deleting `P4` did not just remove one pass. It released `P4`'s inputs, which
  left `StatsBuf` unread, which deleted `P3` too. Whole dead branches collapse, not just dead leaves.

The graph after culling:

```mermaid
flowchart LR
    P0["P0 Shadow"] --> SM(["ShadowMap"])
    P1["P1 GBuffer"] --> AL(["Albedo"])
    P1 --> DE(["Depth"])
    SM --> P2["P2 Lighting"]
    AL --> P2
    DE --> P2
    P2 --> HDR(["HDR"])
    HDR --> P5["P5 Bloom"]
    P5 --> BT(["BloomTex"])
    HDR --> P6["P6 Tonemap"]
    BT --> P6
    P6 --> BB(["Backbuffer"])

    P3["P3 DebugStats"] --> SB(["StatsBuf"])
    SB --> P4["P4 DebugOverlay"]
    P4 --> DI(["DebugImage"])

    classDef dead fill:#f0f0f0,stroke:#b0b0b0,color:#8a8a8a,stroke-dasharray: 4 3
    class P3,SB,P4,DI dead
```

The two greyed-out passes will never have their execute function called, and `StatsBuf` and
`DebugImage` will never be allocated.

### Step 3 — Decide the execution order

Now the graph puts the surviving passes in an order where every producer runs before its consumers.

It builds the ordering constraints from the reads, in two directions:

| Constraint | Meaning | Example here |
| --- | --- | --- |
| **Read-after-write** | Whoever produced this version must run first. | Lighting reads `ShadowMap`, `Albedo` and `Depth`, so Shadow and GBuffer must both run before Lighting. |
| **Write-after-read** | Whoever produces the *next* version must run after this reader, or the reader would see data that has already been overwritten. | None in this frame, but this is what protects a pass reading `Depth v1` from a later pass overwriting it into `v2`. |

That gives these edges:

```mermaid
flowchart LR
    P0["P0 Shadow"] --> P2["P2 Lighting"]
    P1["P1 GBuffer"] --> P2
    P2 --> P5["P5 Bloom"]
    P2 --> P6["P6 Tonemap"]
    P5 --> P6
```

The graph then repeatedly takes a pass with no unsatisfied dependencies left, appends it to the
order, and removes its edges. Passes that are ready are kept in a **min-heap keyed on declaration
index**, so when several passes are ready at once the earliest-declared one goes first:

```
 ready set        picked      execution order so far
 ────────────────────────────────────────────────────────
 {P0, P1}         P0          [Shadow]
 {P1}             P1          [Shadow, GBuffer]
 {P2}             P2          [Shadow, GBuffer, Lighting]
 {P5}             P5          [Shadow, GBuffer, Lighting, Bloom]
 {P6}             P6          [Shadow, GBuffer, Lighting, Bloom, Tonemap]
```

The min-heap is not a performance trick — it is a readability one. Many orders would be valid here;
picking the one closest to the order you declared means a frame written top-to-bottom compiles to
exactly the order you wrote, so a debug dump looks like your code instead of an arbitrary
permutation.

From here on, passes are identified by their **execution position** (0…4), not by the `P0`…`P6`
declaration ids. The two are different numbers and mixing them up is a real source of confusion:

```
   execution position    0        1        2        3        4
   pass                Shadow  GBuffer  Lighting  Bloom   Tonemap
   declaration id        P0       P1       P2       P5       P6
```

If the constraints ever contained a cycle, the graph logs an error and appends the unorderable passes
in declaration order rather than silently dropping them. You cannot build a cycle through the
`Builder` — handles only ever flow forwards — but the check is there anyway.

### Step 4 — Work out resource lifetimes

The graph walks the execution order and records, for each resource, the first and last position that
touches it.

```
  position              0        1        2        3        4
  pass                Shadow  GBuffer  Lighting  Bloom   Tonemap
                     ───────────────────────────────────────────
 ShadowMap  (16 MB)     ●━━━━━━━━━━━━━━━━━●
 Albedo     ( 8 MB)              ●━━━━━━━━●
 Depth      ( 8 MB)              ●━━━━━━━━●
 HDR        (16 MB)                       ●━━━━━━━━━━━━━━━━━●
 BloomTex   ( 4 MB)                                ●━━━━━━━━●
 Backbuffer (imported)                                      ●

 ● = used by this pass     ━ = must stay alive in between
```

Two things fall out of this table:

- **When each transient can be released.** `ShadowMap`, `Albedo` and `Depth` are all finished with
  after Lighting, so they are released the moment position 2 completes. `HDR` and `BloomTex` are
  released after Tonemap. `Backbuffer` is imported, so the graph never destroys it.
- **Which resources are never alive at the same time.** `ShadowMap` (dies at 2) and `BloomTex` (born
  at 3) never coexist. That is what the next step exploits.

The releases are bucketed per pass, so at run time each pass has a small list of "release these now"
rather than the graph rescanning every resource after every pass.

### Step 5 — Plan the shared memory

Every transient that can report a size becomes a candidate for **aliasing**: sharing bytes with
another transient whose lifetime does not overlap it.

Candidates are sorted **largest first**, and each is placed at the lowest offset in one shared block
of memory that does not collide with an already-placed resource whose lifetime overlaps it.

```
 sorted by size      lifetime    placed at    reasoning
 ──────────────────────────────────────────────────────────────────────────────────
 ShadowMap  16 MB      0 → 2       0 MB       first one placed, goes at the bottom
 HDR        16 MB      2 → 4      16 MB       overlaps ShadowMap at position 2
 Albedo      8 MB      1 → 2      32 MB       overlaps both of the above
 Depth       8 MB      1 → 2      40 MB       overlaps all three
 BloomTex    4 MB      3 → 4       0 MB       ← ShadowMap is dead by then. Reuse its bytes.
```

Drawn as a memory map, one row per execution position:

```
 offset       0 MB        16 MB       32 MB     40 MB     48 MB
              ├───────────┼───────────┼─────────┼─────────┤
 position 0   │ ShadowMap │           │         │         │   16 MB live
 position 1   │ ShadowMap │           │ Albedo  │  Depth  │   32 MB live
 position 2   │ ShadowMap │    HDR    │ Albedo  │  Depth  │   48 MB live  ← peak
 position 3   │Bloom│ ▒▒▒ │    HDR    │         │         │   20 MB live
 position 4   │Bloom│ ▒▒▒ │    HDR    │         │         │   20 MB live
              └───────────┴───────────┴─────────┴─────────┘

 ▒▒▒ = the rest of ShadowMap's old space, unused after position 2
```

The report for this frame:

```
 UnaliasedBytes   52 MB     every transient allocated separately
 AliasedBytes     48 MB     what the plan actually needs
 PeakLiveBytes    48 MB     the most that is ever simultaneously alive
 SavedBytes()      4 MB
```

`AliasedBytes == PeakLiveBytes` means **the plan is optimal** — no packer could do better, because
you can never need less memory than the most you have alive at one moment. The report is
self-checking in this way: if the two numbers diverge, the gap is what a smarter packer could still
recover. (`AliasedBytes` can exceed `PeakLiveBytes` slightly, by the padding that alignment
requires.)

The saving is modest in this small example because position 2 has almost everything alive at once.
Frames with long post-process chains — where each step's output dies as soon as the next step has
consumed it — save far more.

#### Why offsets, and not one region per resource

The obvious simpler scheme is to hand each resource a *region* that a later resource can reuse whole.
The problem is that a region holds one resource at a time — it cannot be subdivided — so any two
resources that are alive together need two regions, however much spare room the first one has.

Take three resources, where the two small ones are alive at the same time as each other but only
after the big one has died:

```
   Shadow  32 MB   alive at positions 0 → 1
   BlurA    8 MB   alive at positions 2 → 3
   BlurB    8 MB   alive at positions 2 → 3     (BlurA and BlurB overlap each other)
```

```
 Region-based: a region holds one resource at a time.

   region 0  │████████████ Shadow 32 MB █████████████│   ← BlurA reuses this later
   region 1  │ BlurB 8 MB │                              ← but it cannot share with BlurA
                                                            total: 40 MB

 Offset-based: both small ones fit side by side in the space Shadow vacated.

             0        8 MB     16 MB                  32 MB
             ├────────┼────────┼──────────────────────┤
   pos 0-1   │███████████ Shadow 32 MB ███████████████│
   pos 2-3   │ BlurA  │ BlurB  │                      │
             └────────┴────────┴──────────────────────┘
                                                            total: 32 MB
```

32 MB is also the peak-live figure here, so the offset-based plan is optimal and the region-based one
wastes 8 MB. The gap widens as a frame gains more transients of mixed sizes, which is exactly what
post-process chains produce.

Placing the big resources first is what makes offsets work in practice: a large resource laid down
early leaves gaps beside it that the small ones can fill. Walking the candidates in lifetime order
instead would scatter the small ones first and leave no contiguous room for the big ones.

### Step 6 — Build the barriers

A **barrier** tells the GPU that a resource is about to be used differently — written as a render
target and then sampled as a texture, for example — and that it needs to finish the first use before
starting the second.

The graph walks the execution order tracking, for each resource, the usage it is currently in. Every
time a pass wants it in a different usage, that is a barrier. Same usage as last time means no
barrier at all.

For our example, with reads processed before writes within each pass:

| Position | Pass | Resource | From | To | Emitted? |
| --- | --- | --- | --- | --- | --- |
| 0 | Shadow | ShadowMap | — | depth attachment | yes |
| 1 | GBuffer | Albedo | — | colour attachment | yes |
| 1 | GBuffer | Depth | — | depth attachment | yes |
| 2 | Lighting | ShadowMap | depth attachment | sampled | yes |
| 2 | Lighting | Albedo | colour attachment | sampled | yes |
| 2 | Lighting | Depth | depth attachment | sampled | yes |
| 2 | Lighting | HDR | — | colour attachment | yes |
| 3 | Bloom | HDR | colour attachment | sampled | yes |
| 3 | Bloom | BloomTex | *(discard)* | colour attachment | yes — **aliasing** |
| 4 | Tonemap | HDR | sampled | sampled | **no** — already correct |
| 4 | Tonemap | BloomTex | colour attachment | sampled | yes |
| 4 | Tonemap | Backbuffer | — | colour attachment | yes |

All the barriers for one pass are collected into a single batch, so the backend gets **one call per
pass** carrying every transition, not one call per resource.

One access is deliberately invisible here. Writing a resource the pass did not create registers a
read of the previous version — that read is what forces the two writers into an order — but no stage
of the pass actually reads anything, and the usage attached to it is empty. It is flagged
`ResourceAccess::OrderingOnly`, and both barrier generation and the resource types' access hooks skip
it. Treating it as a real access would transition the resource to a null state and then back out of
it, which on an explicit API means transitioning *from* undefined: the read-modify-write pass would
discard the very contents it was about to modify.

#### The aliasing discard

Look at `BloomTex` at position 3. It was placed at offset 0 — the bytes `ShadowMap` was using until
position 2. Those bytes still contain shadow map data, which is meaningless to `BloomTex`.

So its first use is flagged `AliasingTransition = true`, and the backend must treat it as a
**discard**: transition from *undefined*, not from whatever layout the previous occupant left behind.

```mermaid
flowchart LR
    A["<b>position 0-2</b><br/>ShadowMap owns<br/>bytes 0-16 MB"] --> B["<b>position 2 ends</b><br/>ShadowMap released"]
    B --> C["<b>position 3</b><br/>BloomTex's first use<br/>of bytes 0-4 MB"]
    C -.->|"AliasingTransition = true<br/>Before = ShadowMap's last stages/access<br/>Layout = 0 (undefined)"| D["Backend transitions from<br/><b>UNDEFINED</b>, not from<br/>ShadowMap's layout"]

    style C fill:#ffe9c0,stroke:#d08000,color:#1a1a1a
```

Handling this properly is not optional bookkeeping — it both avoids a validation error and lets the
driver skip a pointless decompress of data you are about to overwrite.

Two details worth knowing:

- **`Before` carries the stages and access masks of the previous occupants, but the layout is left at
  zero.** The scope has to be waited on; the layout is meaningless because those contents were never
  this resource's to transition from.
- **If several earlier resources occupied those bytes, *all* of them are named**, not just the most
  recent. Suppose a large resource takes over space that three small, non-overlapping resources used
  in turn. Nothing ordered those three against each other, so naming only the last of them would
  leave the other two without a source scope to synchronise against.

A discard is emitted even when nothing else about the usage changed. "These bytes now hold something
else" is not something the backend could work out for itself.

### What you can inspect afterwards

All of these are valid once `Compile()` has returned:

| Call | Gives you |
| --- | --- |
| `GetExecutionOrder()` | The compiled order, as pass indices |
| `GetAliasingReport()` | The memory numbers from step 5 |
| `GetPassNode(id)` / `GetResourceNode(id)` | Per-node detail, including whether a pass was culled |
| `GetPassName(id)` / `GetResourceName(id)` | Names, for logging |
| `ToDot()` | A GraphViz rendering of the whole compiled graph — culled passes greyed out, edges labelled by access. Paste it into any `.dot` viewer. |

`ToDot()` is the fastest way to answer "why did that pass not run?".

### When compilation does something you did not expect

| Symptom | Almost always because |
| --- | --- |
| A pass never runs. | Nothing reads its output, and it is not marked `MarkSideEffect()`. Check `ToDot()` — culled passes are greyed out. |
| A whole chain of passes vanished. | The pass at the *end* of the chain got culled, and the cascade took the rest with it. Fix the last one. |
| A pass runs in the wrong order. | It has no declared dependency forcing it later. Declaration order is not execution order; only reads and writes create ordering. |
| A later pass reads stale data. | A `Write` handle was dropped instead of being assigned back, so later passes are reading the version before the write. |
| A texture contains garbage on its first use. | Its bytes were aliased from another resource and the backend is not honouring `AliasingTransition` as a discard. |
| A resource is released while still in use. | The pass using it never declared the read, so the lifetime ended earlier than reality. |
| An assertion fires about a stale handle. | Two passes were declared writing the same resource with no ordering between them. |

## Running the compiled frame

There are two ways to run a compiled graph, and the second one has a parallel variant.

```mermaid
flowchart TB
    subgraph Fused["Execute() — one thread, everything interleaved"]
        direction LR
        E1["acquire the<br/>resources<br/>this pass makes"] --> E2["emit its<br/>barriers"] --> E3["run access<br/>hooks"] --> E4["run the<br/>pass body"] --> E5["release what<br/>dies here"]
        E5 -.->|next pass| E1
    end

    subgraph Split["Record() + Submit() — recording split from submission"]
        direction LR
        S1["acquire <b>all</b><br/>resources"] --> S2["run all access hooks<br/>on the calling thread"] --> S3["run all pass bodies<br/>serially, or fanned out<br/>across the job system"] --> S4["<b>Submit:</b> barriers in<br/>order, then release<br/>everything"]
    end
```

- **`Execute(frame)`** is the unsplit form, for a caller with no use for parallel
  recording. Everything happens on the calling thread, one pass at a time, in order.
- **`Record(frame)` then `Submit(frame)`** separates recording commands from submitting them.
- **`RecordParallel(frame)`** is `Record` with the pass bodies fanned out across the job system.

Recording is order-independent — only *submission* is ordered — which is what makes the fan-out
legal in the first place.

On a backend that can't record on several threads (`B::kRecordsInParallel == false`)
`RecordParallel` *is* `Record`. There is no parallel path to take, and pretending otherwise would hand
every worker the same command list.

If you use `RecordParallel`, three rules apply:

1. **Pass bodies run concurrently.** They cannot capture, so the only shared state one can reach is
   what its own pass data points at — keep that per-pass, or make it atomic.
2. **Access hooks stay on the calling thread**, even here. They are resource-state bookkeeping;
   running them concurrently would force every resource type to be thread-safe just to be usable from
   the parallel path.
3. **Anything a pass body needs to allocate must come from per-worker storage**, reached through the
   `FrameGraphPassContext` it is handed — which already carries that worker's own command list, and
   its `WorkerIndex` for partitioning anything else. The graph deliberately offers no allocator here.
   This is also why `GetFrameArena()` returns a `const` reference: allocating from it inside a pass
   body would be a data race, so it is a compile error instead.

## API reference

### `FrameGraphHandle<T>`

A handle to one *version* of a resource, tagged with the resource type it was created with.

```cpp
template <typename TResource> struct FrameGraphHandle final {
    FrameGraphResourceID ID{};
    [[nodiscard]] constexpr bool IsValid() const noexcept;
};
```

`TResource` is a phantom type — it appears in no data member, so a handle is exactly one `u32`,
trivially copyable and passed in a register. It exists purely so that a buffer handle cannot be
passed where a texture is expected, and so `GetResource` cannot hand you back the wrong type.

`FrameGraphPassID`, `FrameGraphResourceID` and `FrameGraphResourceEntryID` apply the same idea to
indices: distinct one-`u32` types that will not implicitly convert into one another.

### `FrameGraph<B>::Builder`

Handed to your setup function. These calls are the only thing the graph learns about a pass.

| Method | Effect |
| --- | --- |
| `Create<T>(name, descriptor, usage = {})` | Declares a new transient resource and registers this pass as its producer. Creating implies writing, so this is exactly one output. |
| `Read(handle, usage = {})` | Registers a read. Returns the same handle, so calls can be chained. |
| `Write(handle, usage = {})` | Registers a write. **Returns a new handle** — see [versions](#versions-why-write-hands-you-a-new-handle). |
| `MarkSideEffect()` | Exempts the pass from culling. Returns the builder, so calls can be chained. |

`builder.Write(builder.Create<T>(...))` behaves identically to a bare `Create` — the create already
registered the write, so this does not count as two outputs.

Declaring the same resource twice in one pass merges the usages instead of adding a second access:
stage and access masks are unioned, and layout and queue take the last value explicitly given.

### `FrameGraph<B>`

Templated on the backend trait struct. Everything that works purely in ids — culling, ordering,
lifetimes, the aliasing plan, the barrier batches — lives in a non-template core that is compiled
once rather than instantiated per backend; this layer owns the frame arena, the typed resource
objects and the pass bodies. See [under the hood](#the-core-and-the-typed-facade).

| Method | Effect |
| --- | --- |
| `AddPass<TPassData>(name, setup, execute)` | Adds a pass and runs `setup` immediately. Returns a reference to the pass data, valid until `Reset`. |
| `Import<T>(name, descriptor, T&&)` | Brings an externally owned resource into the graph. Any pass that writes it becomes side-effecting automatically. |
| `Compile()` | Runs the six steps above. Takes nothing: what a transient costs comes from the device the graph was constructed with. Calling it twice without a `Reset()` does nothing. |
| `Execute(frame)` | Runs the compiled graph on the calling thread. |
| `Record(frame)` / `RecordParallel(frame)` | Materialise everything, then run the pass bodies — serially, or fanned out across the job system. |
| `Submit(frame)` | Emits the batched barriers in execution order, then releases every transient. Pairs with `Record`. |
| `Reset()` / `Reset(frame)` | Returns the graph to empty, keeping its capacity and arena chunks. |
| `GetResource<T>(handle)` | Resolves a handle to the resource object, as `const T &`. For the graph's owner and for tooling — a pass body uses `ctx.Resources` instead. |
| `GetDescriptor<T>(handle)` | The descriptor a resource was declared with. |

Use `Reset(frame)` — the overload that takes a frame — if a frame was compiled but never
executed, so that resources which were already materialised get released rather than leaked. The
no-argument `Reset()` asserts that nothing is still live, because with a typed context there is no
zeroed context it could fabricate to release them with.

**There is no non-const `GetResource`.** Resource lifetime is the graph's, and `Acquire`/`Release`
are non-const members of every resource type, so handing out a mutable reference would let a pass
tear down a resource the plan still expects to exist. Both halves of that door are shut: no mutable
accessor exists at all, and what a pass body *is* given is const.

### `FrameGraphResources<B>`

The read-only view of a compiled graph's resources, and the only part of the graph a pass body ever
sees. It reaches a body as `FrameGraphPassContext<B>::Resources` rather than as its own parameter.

```cpp
template <FrameGraphResourceType<B> T> const T &Get(FrameGraphHandle<T>) const;
template <FrameGraphResourceType<B> T> const typename T::Descriptor &GetDescriptor(FrameGraphHandle<T>) const;
template <typename T> StaticString GetName(FrameGraphHandle<T>) const;
```

That is the whole surface. No `AddPass`, no `Compile`, no mutable resource access. Binding a resource
only needs to read its handle, so the constness costs a pass nothing.

Names are `StaticString`, whose constructor is `consteval`: it accepts string literals and nothing
else. There is deliberately no escape hatch. A name that varies comes from a table of literals
(`MIP_NAMES[level]`), which means names cost a pointer, never an allocation, and can never dangle.

### `FrameGraphConfig`

```cpp
struct FrameGraphConfig {
    u32    ExpectedPasses    = 64;
    u32    ExpectedResources = 128;
    size_t InitialArenaBytes = 64 * 1024;
};
```

These are hints, not limits. They only affect how many frames it takes to reach the allocation-free
steady state — undersizing costs a few allocations until the high-water mark is reached, and the
arena grows by adding chunks rather than failing.

### `FrameGraphContext<B>` and `FrameGraphPassContext<B>`

Two contexts, because a resource and a pass need different things.

```cpp
template <RendererBackend B> struct FrameGraphContext {      // frame-scoped: acquire and release
    Device<B>       &Device;
    FrameContext<B> &Frame;
};

template <RendererBackend B> struct FrameGraphPassContext {  // per-pass: recording
    Device<B>                    &Device;
    const FrameGraphResources<B> &Resources;
    typename B::CommandList      &Commands;
    u32                           WorkerIndex = 0;
};
```

`FrameGraphContext` is what a resource type's `Acquire` and `Release` receive; the graph assembles it
from the device it was constructed with and the `FrameContext` you hand to `Execute` / `Record` /
`Submit` / `Reset`. It builds a `FrameGraphPassContext` per pass and hands *that* to the body, taking
the command list from `FrameContext<B>::AcquireCommandList(workerIndex, queueType)` — which is why
`RecordParallel` is safe: each worker records into its own list, never a shared one. Call
`FrameContext<B>::Initialize()` once and `BeginFrame()` every frame before handing it to the graph.

A pass body therefore takes two parameters, not three: its own data, and this one context carrying
everything ambient it can reach.

Three properties worth calling out:

- **Neither is default-constructible.** They hold references, so there is no zeroed context to
  fabricate, and no way to hand a resource type something it will dereference into nothing.
- **Resource acquisition gets no command list.** Materializing a resource must not be able to record
  commands; that is a pass's job.
- **Barriers go through the command list**, not a function pointer. `B::CommandList::EmitBarriers` is
  part of the `RendererBackend` concept, so dispatch is resolved at compile time. A backend without
  barrier objects (`B::kHasExplicitBarriers == false`) implements it as an empty body:
  the graph still computes every transition, it simply has nowhere to send them.

### `ResourceUsage` and `ResourceBarrier`

These live in [`rhi/barrier_types.cppm`](../../../engine/rhi/barrier_types.cppm) rather than with the frame
graph: barriers are an RHI concept that the frame graph *produces*, and the RHI must be able to
consume them without depending on the frame graph.

```cpp
struct ResourceUsage {
    PipelineStage Stages;  // flags: which stages touch the resource
    AccessFlags   Access;  // flags: what kind of access they make
    ImageLayout   Layout;  // value: an image is in exactly one layout
    QueueType     Queue;   // graphics / async-compute / transfer
};
```

All four are engine-side enums, not a mirror of any one API's bits. The graph compares usages for
equality and unions the two flag sets; it never interprets what a stage or an access *means*. A
Vulkan backend maps them onto `VkPipelineStageFlags2`, `VkAccessFlags2` and `VkImageLayout`, which is
a translation table rather than a cast — deliberately, because those types are 64 bits wide and
sparsely populated, and a dense engine enum both packs better and survives the next time that API
grows a bit. A backend without barriers can leave every usage defaulted, in which case none are ever
produced and that part of compilation costs nothing.

The underlying width is an implementation detail: if the engine ever outgrows 32 stages, widening
`PipelineStage`'s underlying type changes no call site.

`Layout` is a single value rather than a set, which is what lets a pass declaring two conflicting
layouts for one resource be an assertion rather than a silent last-one-wins.

```cpp
struct ResourceBarrier {
    BarrierResourceID Entry;    // the frame graph passes its resource-entry ids through here
    ResourceUsage     Before;
    ResourceUsage     After;
    bool              AliasingTransition;
};
```

See [the aliasing discard](#the-aliasing-discard) for what `AliasingTransition` obliges the backend
to do.

### `TransientRequest`, `ResourceMemoryRequirements` and `ResourcePlacement`

```cpp
struct ResourceLifetime { u32 FirstUse; u32 LastUse; };
struct TransientRequest { ResourceLifetime Lifetime; ResourceUsage FinalUsage; };    // graph -> resource type, always
struct ResourceMemoryRequirements { u64 Size; u64 Alignment; u32 MemoryTypeBits; };  // backend -> graph
struct ResourcePlacement { u64 Offset; u32 BlockIndex; bool IsAliased; };    // graph -> resource type
```

`Acquire` always receives the `TransientRequest` the graph derived: when the resource is used, and
what its last pass in the frame does with it. Pass it on to the pool unchanged, because the resource's
next user waits for that last use. `Acquire` also receives a `ResourcePlacement` if the type takes the
placed overload. Which of those actually does anything is the subject of the next section.

`ResourceMemoryRequirements` comes from the **backend**, not from arithmetic over the descriptor:
`GetMemoryRequirements(descriptor, device)` forwards to
`Device::GetRegistry().Requirements(descriptor)`, which a Vulkan backend answered with
`vkGetDeviceImageMemoryRequirements` — a query that needs no image to exist, so it is usable while
the graph is still planning. Summing a mip chain by hand ignores optimal-tiling padding, mip-tail
packing and alignment rounding, and reads 20-50% low; for the report that is merely imprecise, but
for a packer it is unsound, because two resources then get placed overlapping when their real extents
do not fit.

`Device` caches the answer per descriptor, so the driver is asked once and every later frame declaring
the same resource pays a hash lookup. A descriptor's cost is a property of the descriptor and the
device, and neither changes, so nothing invalidates the cache short of losing the device.

`MemoryTypeBits` is why the plan is not one flat block. An allocation is made from one memory type,
so two resources whose masks do not intersect cannot share bytes however disjoint their lifetimes
are — packing a host-visible readback buffer onto device-local render-target memory produces a plan
nothing can be bound to. The packer therefore buckets candidates by mask and packs each bucket into
its own block; `BlockIndex` says which one a placement is an offset into, and
`FrameGraphAliasingReport::BlockCount` says how many there were.

`IsAliased` is false for imported resources, for types that report no requirements, for resources no
surviving pass touches, **and on any backend where `B::kHasMemoryAliasing` is false**. In each of
those cases the resource type should take its storage however it normally would.

#### The two kinds of aliasing

Two independent mechanisms let transients share memory, and they answer different questions:

| | Graph byte packing | `TransientPool` reuse |
| --- | --- | --- |
| **Unit of sharing** | A byte range inside one shared allocation | A whole `B::Image` / `B::Buffer` |
| **Reaches the resource type as** | `ResourcePlacement` | `TransientRequest` |
| **Can share between different descriptors?** | Yes | No — the pool buckets by descriptor hash |
| **Works on which backends?** | Only `B::kHasMemoryAliasing` | All of them |
| **Discard signalled by** | `ResourceBarrier::AliasingTransition` | `ImageAcquisition::RequiresDiscard` |

The plan is computed on **every** backend, because what it publishes in `GetAliasingReport` is what a
real packer would save — worth knowing even where the offsets cannot be honoured. What varies is
whether those offsets are handed over: a backend that cannot bind two resources to one allocation is
given an unplaced `ResourcePlacement`, so a type taking the placed `Acquire` falls back to taking its
own storage and the pool does the reuse instead.

`FrameGraphTexture<B>` and `FrameGraphBuffer<B>` branch on it: `if constexpr (B::kHasMemoryAliasing)`
is where binding at `placement.BlockIndex` / `placement.Offset` goes, and the other arm calls
`TransientPool<B>::Acquire(descriptor, request)` and lets the pool do whole-resource reuse.

That branch currently asserts rather than binds, because heaps do not exist in the RHI yet —
`HeapDescriptor` in [`rhi/memory_types.cppm`](../../../engine/rhi/memory_types.cppm) is still commented out. So
on a backend with the flag set, a planned transient trips the assertion; it is a placeholder for the
heap-binding code, not a working path.

### `FrameGraphAliasingReport`

```cpp
struct FrameGraphAliasingReport {
    u64 UnaliasedBytes;      // every transient allocated separately
    u64 AliasedBytes;        // what the plan actually needs
    u64 PeakLiveBytes;       // the floor: no packer can beat this
    u32 ResourceCount;
    u64 SavedBytes() const;  // UnaliasedBytes - AliasedBytes
};
```

Compare `AliasedBytes` against `PeakLiveBytes`: equal means the plan is optimal, and the gap between
them is what a better packer could still recover.

### `FrameGraphBlackboard`

Type-keyed storage for data shared *between* passes — a g-buffer's handles, the shadow atlas — so
that passes can find each other's outputs without the graph needing to know about them.

```cpp
blackboard.Set<GBufferData>(albedo, normal, depth);
const GBufferData &gbuffer = blackboard.Get<GBufferData>();
```

The full API is `Set` / `Get` / `TryGet` / `Contains` / `Clear` / `Size`. Entries live in an internal
bump arena. It is a flat array searched linearly rather than a hash map, because a blackboard holds a
handful of entries and a linear scan over a handful of entries wins on every axis that matters.

## Adding your own resource type

A resource type is any type satisfying the `FrameGraphResourceType<T, B>` concept:

```cpp
template <RendererBackend B> struct MyTexture {
    using Descriptor = TextureDescriptor;

    void Acquire(const Descriptor &, const TransientRequest &, const FrameGraphContext<B> &);  // or placed, below
    void Release(const FrameGraphContext<B> &);
};
```

plus default-constructible and move-constructible.

**The verbs are `Acquire` and `Release`, not create and destroy**, because that is what actually
happens. These resources come from `TransientPool<B>`, which hands out `B::Image` / `B::Buffer`
objects it already has and reclaims them all at frame end. Nothing is built or torn down per frame,
and calling it creation invited exactly the wrong mental model.

`Release` takes no descriptor. A resource that has been acquired already knows what it is, and the
pool needs nothing to take one back. The hook exists so a pool-backed type can **clear its handle**,
which turns a use-after-release into an obvious zero rather than a bind of whatever image took it
over.

Everything beyond the two verbs is opt-in, detected by concept and resolved at compile time:

| Concept | Method to implement | What it buys you |
| --- | --- | --- |
| `HasPlacedAcquire` | `Acquire(descriptor, request, ResourcePlacement, context)` | The offset the byte-packing plan assigned. Take this *instead of* the plain `Acquire`. |
| `HasPreRead` | `PreRead(usage, context)` | A notification before each declared read. |
| `HasPreWrite` | `PreWrite(usage, context)` | A notification before each declared write. |
| `HasMemoryRequirements` | `GetMemoryRequirements(descriptor, device)` | Inclusion in the aliasing plan. Without it, your resource is simply left out of it. Forward to the backend rather than sizing the descriptor yourself. |

Types that implement none of the optional hooks pay nothing for their existence: the graph stores a
null function pointer and skips the call rather than dispatching into an empty function body.

> **If you take the placement, you must honour it — where it is set.** The graph guarantees that two
> resources given overlapping byte ranges have **disjoint lifetimes**. It does *not* guarantee they
> are never simultaneously *materialised* — `Record` acquires everything up front, before any pass
> runs — so treat the placement as a binding, and expect two live objects to legitimately share
> bytes. On a backend without `kHasMemoryAliasing` the placement always arrives unset, so the same
> type must also work by taking its own storage.

`FrameGraphTexture<B>` and `FrameGraphBuffer<B>` in [`resources/`](../../../engine/renderer/frame_graph/resources/) are the worked
examples, and are what the two real backends are `static_assert`ed against.

## Under the hood

You do not need this section to use the frame graph. It is here for anyone modifying it.

### The core and the typed facade

The graph is split in two, along the line of what actually needs to know about a backend:

```mermaid
flowchart TB
    subgraph Facade["FrameGraph&lt;B&gt; — module, instantiated per backend"]
        F1["AddPass / Import / Builder"]
        F2["ResourceEntry&lt;B&gt; — the typed resource objects"]
        F3["Execute / Record / Submit loops"]
        F4["the frame arena"]
    end

    subgraph Core["detail::FrameGraphCore — one .cpp, compiled once"]
        C1["PassNode / ResourceNode / EntryState"]
        C2["cull · order · lifetimes · aliasing plan · barriers"]
        C3["ToDot"]
    end

    Facade -->|ids in, plan out| Core
```

`FrameGraphCore` works entirely in ids. It never sees a resource object, a pass body or a backend,
which is what lets ~800 lines of graph algorithms stay a single translation unit instead of being
instantiated once per backend. The facade hands it a span of `ResourceMemoryRequirements` before
`Compile` and reads back lifetimes, placements, release ranges and barrier batches afterwards.

The compile-only fields live in a packed `detail::EntryState` POD rather than on `ResourceEntry`, so
the compile walks scan 24 bytes per entry instead of dragging six trampoline pointers through cache
for data they never read. Pass bodies are split the same way: `PassNode` is topology only, and the
`{ pass data, function pointer }` half lives in a side array indexed by pass id.

### Three levels: node, entry, storage

Three distinct objects sit between a handle and the resource object:

```mermaid
flowchart LR
    H["FrameGraphHandle&lt;T&gt;<br/>one u32"]

    subgraph Versions["ResourceNode — one per version"]
        RN1["node 0 · producer P0<br/>consumer count"]
        RN2["node 1 · producer P3"]
        RN3["node 2 · producer P7"]
    end

    RE["ResourceEntry — one per resource<br/>transient or imported<br/>first and last use<br/>alias offset<br/>type-erased hooks"]
    M["FrameGraphResourceStorage&lt;T&gt;<br/>descriptor + resource object<br/>in the frame arena"]

    H --> RN1
    RN1 --> RE
    RN2 --> RE
    RN3 --> RE
    RE --> M
```

- **`ResourceNode`** is one *version*. Several nodes point at the same entry. This is the dataflow
  graph that culling and ordering operate on.
- **`detail::EntryState`** is the *resource* as `Compile` sees it: whether the graph owns it, when it
  is first and last used, and where the plan put it. A packed 24-byte POD in the core.
- **`ResourceEntry<B>`** is the *resource* as execution sees it: the type-erased trampolines that
  reach the resource type, and whether it is currently live. In the facade, at the same index.
- **`FrameGraphResourceStorage<T>`** is the arena block holding the descriptor and the object itself.

Type erasure is done with function pointers rather than virtual dispatch, with unimplemented hooks
left null.

`PassNode` is equally frugal: it holds **no containers at all**. Everything a pass creates, reads and
writes lives in graph-level arrays, and the node stores a `(begin, count)` range into each:

```
 _creates:  [ P0's | P1's |     P2's      | P3's | ... ]
              ^begin ^count
 _reads:    [ P0's |    P1's    | P2's | ...          ]
 _writes:   [ P0's | P1's | P2's | ...                ]
```

This works because a pass's setup runs to completion before the next pass begins, so every append
belonging to one pass is contiguous — an invariant that is asserted, not assumed. It removes three
heap allocations per pass and turns the compile and execute walks into linear scans over packed
arrays. Names live in separate side arrays indexed by id, so the hot walks never drag debug-only data
through the cache.

One implementation detail that surprises readers of the code: a **rename registers a read**. When a
pass writes a resource it did not create, `writeImpl` first registers a read of the current version
(with an empty usage) and then a write of the newly created version. That read is what produces the
ordering edge.

### Where the memory comes from

| What | Where it lives |
| --- | --- |
| Pass data + execute function pointer | One `{ TPassData, ExecuteFn }` block in the frame arena, per pass |
| Resource descriptor + resource object | One `FrameGraphResourceStorage<T>` block in the frame arena, per resource |
| Access lists, barriers, release lists, execution order, scratch | Graph-level `std::vector`s that `Reset` clears but never shrinks |
| Names | Side arrays of `StaticString` — a pointer and a length into static storage |

`Reset` runs the destructors of every payload and resource object, clears every vector's size while
keeping its capacity, and rewinds the arena while keeping its chunks. After the first frame, a graph
of stable shape allocates nothing at all.

There is no cap on payload size, and none is needed: a payload is the pass data struct plus one
function pointer, so its size is something the pass author chose deliberately rather than something a
capture can inflate behind their back.

## Rules of thumb

**Do**

- **Reuse one graph across frames.** Call `Reset()` and rebuild; do not construct a new `FrameGraph`
  each frame. Reuse is the entire basis of the allocation-free steady state.
- **Assign the handle `Write` returns back over the old one.** Dropping it silently disconnects the
  pass from everything downstream.
- **Mark passes whose result leaves the graph with `MarkSideEffect()`** — present, readback, anything
  touching external state. Otherwise culling is quite right to delete them.
- **Implement `GetMemoryRequirements`** by forwarding to the backend if you want a transient in the plan, and take the placed
  `Acquire` if you want the byte packing to be real rather than merely reported — on a backend that
  can honour it. Everywhere else the saving comes from `TransientPool` reuse instead, which needs
  nothing from you beyond passing the lifetime through.
- **Put everything a pass body needs in its pass data.** Setup may capture; the body may not.
- **Treat `AliasingTransition` as a discard** — transition from undefined. It avoids a validation
  error and lets the driver skip a decompress.
- **Use `Reset(frame)`** if a frame was compiled but never executed, so still-materialised
  transients are released rather than leaked.
- **Read `GetAliasingReport()`** when tuning memory. `AliasedBytes` against `PeakLiveBytes` tells you
  immediately whether the plan is optimal.
- **Size `FrameGraphConfig` for your real workload.** Overshooting costs nothing.

**Don't**

- **Don't call `AddPass` after `Compile()`**, or re-entrantly from inside a setup function. Both are
  asserted; the second would interleave the graph-level access ranges and corrupt every pass's
  `(begin, count)` bookkeeping.
- **Don't use a handle after writing it.** It refers to a superseded version. Asserted in Debug.
- **Don't read a resource in the same pass that creates it.** Asserted — creating already implies
  producing it, and reading it back would make the pass its own predecessor.
- **Don't try to capture anything in an execute lambda.** It is a compile error with a message
  saying why. Route it through the pass data struct.
- **Don't mutate shared state from a pass body under `RecordParallel`.** Bodies run concurrently.
  With captures gone the only route to shared state is a pointer you put in the pass data yourself,
  so if you do that, make it atomic.
- **Don't call `Reset()` without a context after a frame you compiled but never executed.** It
  asserts; use `Reset(frame)` so the still-live transients are released.
- **Don't try to allocate from the frame arena in a pass body.** `GetFrameArena()` is `const`
  precisely so that this is a compile error rather than a race.
- **Don't build names at runtime.** `StaticString` is `consteval`; a name that varies comes from a
  table of literals.
- **Don't assume a transient's contents survive from last frame.** Its bytes were very likely
  something else entirely, and the discard barrier says so.
- **Don't confuse execution positions with `FrameGraphPassID`s.** Lifetimes, release ranges and alias
  intervals are all in execution positions; names and nodes are indexed by declaration id.

## Known limitations

- **`Import` takes no current state.** Every imported resource starts at a zeroed usage, so the first
  barrier on it transitions from a state it may not actually be in. That is harmless where zero means
  "undefined" — a freshly acquired swapchain image — but wrong for a resource that persists across
  frames in a known layout. Fixing it needs a usage parameter on `Import` that seeds the tracked
  state.
- **Queues are carried but not scheduled.** `ResourceUsage::Queue` reaches the backend, but
  nothing assigns passes to queues or derives cross-queue dependencies. Async compute is not
  implemented.
- **Byte-offset placement has nothing to bind to yet.** `FrameGraphTexture<B>` and
  `FrameGraphBuffer<B>` take the placed `Acquire`, but honouring an offset needs RHI heap support that
  does not exist (`HeapDescriptor` in `rhi/memory_types.cppm` is still commented out), so that branch
  asserts rather than binding. Until it lands, all real aliasing comes from `TransientPool` reuse.
- **Pass bodies cannot record much.** `B::CommandList` requires only `Begin`, `End` and
  `EmitBarriers`; there is no `BindPipeline` / `Draw` / `Dispatch` surface yet, so a pass can reach
  its command list but has almost nothing to say to it.
- **Barriers name a resource the backend cannot resolve.** `ResourceBarrier::Entry` is the graph's
  entry id, not a handle, so a backend receiving a batch has no way to get from a barrier to the
  `B::Image` it applies to. That mapping has to exist before barriers can actually be emitted.

## See also

- [`frame_graph.cppm`](../../../engine/renderer/frame_graph/frame_graph.cppm), [`frame_graph_types.cppm`](../../../engine/renderer/frame_graph/frame_graph_types.cppm),
  [`frame_graph_concepts.cppm`](../../../engine/renderer/frame_graph/frame_graph_concepts.cppm), [`frame_graph_context.cppm`](../../../engine/renderer/frame_graph/frame_graph_context.cppm),
  [`frame_graph_resources.cppm`](../../../engine/renderer/frame_graph/frame_graph_resources.cppm), [`pass_node.cppm`](../../../engine/renderer/frame_graph/pass_node.cppm),
  [`resource_node.cppm`](../../../engine/renderer/frame_graph/resource_node.cppm), [`resource_entry.cppm`](../../../engine/renderer/frame_graph/resource_entry.cppm),
  [`frame_graph_blackboard.cppm`](../../../engine/renderer/frame_graph/frame_graph_blackboard.cppm) — the public modules this document
  describes.
- [`frame_graph_core.cppm`](../../../engine/renderer/frame_graph/frame_graph_core.cppm) and
  [`frame_graph_core.cpp`](../../../engine/renderer/frame_graph/frame_graph_core.cpp) — the
  backend-agnostic half, commented at the point of every non-obvious decision.
- [`resources/`](../../../engine/renderer/frame_graph/resources/) — the concrete resource types, `FrameGraphTexture<B>` and
  `FrameGraphBuffer<B>`, both backed by `TransientPool<B>`.
- [`rhi/barrier_types.cppm`](../../../engine/rhi/barrier_types.cppm) — `ResourceUsage` and `ResourceBarrier`, and
  [`rhi/memory_types.cppm`](../../../engine/rhi/memory_types.cppm) — `ResourcePlacement` and
  `ResourceMemoryRequirements`, which the RHI owns rather than the graph.
- [`renderer/common/resource_lifetime.cppm`](../../../engine/renderer/common/resource_lifetime.cppm) — `ResourceLifetime` and
  `TransientRequest`, which the graph and `TransientPool` share.
- [`renderer/common/transient_pool.cppm`](../../../engine/renderer/common/transient_pool.cppm) — where transients actually come
  from, and the other half of the aliasing story.
- [`tests/src/renderer/frame_graph/`](../../../tests/src/renderer/frame_graph/) — correctness
  tests covering culling, ordering, lifetimes, barriers and aliasing, plus a deferred-renderer-shaped
  integration test. These double as worked examples.
- [`benchmarks/src/renderer/frame_graph/`](../../../benchmarks/src/renderer/frame_graph/) and
  [`benchmarks/README.md`](../../../benchmarks/README.md) — declare, compile and execute
  measurements.
- [`docs/jobs/job_system.md`](../../jobs/job_system.md) — the job system that `RecordParallel` fans out
  across.
