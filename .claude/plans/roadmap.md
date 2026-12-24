# Vulkyrie: roadmap

Which plan to follow, and where the plans depend on each other.

## The plans

| Plan | Covers | Status |
|---|---|---|
| [Renderer and engine integration](renderer-engine-integration/README.md) | Vulkan frame loop, frame graph, bindless, UI layer, model loading, scene, physics sync, lighting, editor | **Next.** Its README has the status of each phase |
| [Physics performance and parallelism](physics-performance-parallelism-architecture.md) | Fixed steps, parallel collision and solving, SIMD | Its Phase 2, the job system, is done |
| [Memory subsystem](memory-subsystem-architecture.md) | Tracking, allocators, budgets, leak detection | Phase 0 done |
| [Shared job system](shared-job-system-implementation-plan.md) | Engine-wide jobs | Done: [docs/jobs/job_system.md](../../docs/jobs/job_system.md) |
| [Library split](engine-library-split-plan.md), [physics module split](physics-module-split-plan.md), [C++ modules](cpp-modules-migration-plan.md) | How the code is organised | [docs/architecture.md](../../docs/architecture.md) describes the result |

The frame graph has no plan here: [its document](../../docs/renderer/frame_graph/frame_graph.md) is the reference, and
[phase 3](renderer-engine-integration/phases/03-frame-graph-on-vulkan.md) of the renderer plan connects it to Vulkan.

## How they depend on each other

```mermaid
graph TD
    M0["Memory P0: tracker ✔"] --> R2["Renderer P2: GPU objects"]
    JOBS["Job system ✔"] --> R3["Renderer P3: frame graph on Vulkan"]
    JOBS --> PP3["Physics P3: parallel collision"]
    FG["Frame graph ✔"] --> R3
    R3 --> R5["Renderer P5: UI layer"]
    R5 --> M5["Memory P5: memory panel"]
    R5 --> R8["Renderer P8: scene, world, physics"]
    PP1["Physics P1: fixed steps"] -.overlaps.-> R8
    M2["Memory P2: allocators"] --> PP5["Physics P5: SIMD and arenas"]

    classDef done fill:#d7f2d7,stroke:#40a040,color:#1a1a1a
    class M0,JOBS,FG done
```

- **Physics Phase 1 and renderer phase 8 overlap.** Both need the simulation to run in fixed steps. Phase 8 does that outside `PhysicsWorld`, in `World::Update`.
  Whichever comes first, the other reuses it.
- **From renderer phase 8 on, a physics step runs as a job with priority `Simulation`,** beside the frames. Parallel loops
  that physics Phase 3 adds inside the step get that priority by themselves
  ([phase 4, step 7](renderer-engine-integration/phases/04-bindless-and-uploads.md#7-job-priorities)). They make steps
  shorter, not frames.
- **Physics Phase 3 can call collision listeners from several threads.** Phase 8's bridge implements one, so check it if physics is parallelised later.
- **Renderer phase 8 renames `Entity` in 59 physics files.** Don't have large physics changes open at the same time.

## Order

1. **Renderer phases 1–5.** They end with timings and memory on screen, which the other plans can use too.
2. **Renderer phases 6–10.** They end with a million objects at 300 FPS.
3. **Renderer phases 11 and 12.** They end with a working editor and worlds that load around you.
4. **Physics from Phase 3, or renderer phase 13.** By then real scenes show whether physics or drawing is the slower one.
5. **Memory Phases 1–5** as they become useful. Nothing waits for them, apart from physics Phase 5.

Physics Phases 0 and 1 are single-threaded and small, so they fit anywhere.
