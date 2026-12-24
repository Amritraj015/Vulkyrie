# Phase 12: Large worlds

**Goal:** a world too large to load at once loads around the camera while you move, and no frame is late because of it.

**You'll see:** start the dense world in under two seconds, and fly across it at 300 FPS while the overlay counts the
objects coming and going.

**Needs first:** phases 10 and 11.

## Why

The renderer can hold a million objects from phase 6 on. Three things still can't be done all at once:

- **Loading.** A million entities, from one JSON file of several hundred megabytes, at startup.
- **Assets.** Every mesh and texture of a large world doesn't fit in 16 GB of GPU memory.
- **Physics.** Every wall of a city as a collider, when only those near the player matter.

## Files

| Action | Files |
|---|---|
| Add | `engine/scene/{cell_grid,cell_asset,binary_describe}.cppm`, `engine/world/world_streamer.{cppm,cpp}`, `engine/asset_import/cell_importer.{cppm,cpp}`, `benchmarks/src/world/streaming_benchmarks.cpp`, `vulky-cli/src/split_command.{cppm,cpp}` |
| Change | `engine/scene/{scene,scene_serializer}.*`, `engine/ecs/component_pool.cppm`, `engine/assets/asset_server.*`, `engine/world/{world,physics_bridge,render_asset_cache}.*`, `editor/src/`, `tests/support/dense_scene.cppm`, `docs/architecture.md`, [asset-pipeline.md](../asset-pipeline.md) (the new file type) |

## How it works

**The world is divided into square cells.** A cell is a list of entities, in one file. Cells near the camera are loaded.

**Large things are seen from further away than small ones,** so there are three grids, by size:

| Grid | Holds objects up to | Cell size | Loaded within |
|---|---|---|---|
| 0 | 2 m | 128 m | 1,000 m |
| 1 | 8 m | 512 m | 4,000 m |
| 2 | 32 m | 2,048 m | 16,000 m |
| None: always loaded | larger | — | — |

At those distances the largest object of each grid is two pixels tall (1080p, 60° field of view), so nothing visible
pops in. All the numbers are settings of the scene.

```
WorldStreamer::Update, each frame
  which cells should be loaded, for this camera?        only when it has crossed into another cell
  ask AssetServer for the missing ones, nearest first   I/O thread, then a Background job
  add finished cells to the scene                       main thread, at most 0.2 ms
  remove cells that are too far away                    in the same 0.2 ms
```

## Steps

### 1. The grid

`cell_grid.cppm` is plain functions:

```cpp
struct CellID final { i32 X = 0, Z = 0; u8 Grid = 0; };

[[nodiscard]] std::optional<CellID> CellFor(const glm::vec3 &position, f32 size, const CellGridSettings &);   // null: always loaded
void CellsAround(const glm::vec3 &camera, const CellGridSettings &, std::vector<CellID> &out);                // nearest first
```

- **A cell is unloaded at 1.2 times the distance at which it's loaded.** With one distance, walking along the edge would
  load and unload the same cells over and over.
- An entity belongs to the cell its position is in. **Children go with their root,** and the size is that of the whole
  tree, so a parent is never missing.
- Cameras, the sun and entities marked "always loaded" are in no cell.
- **Worlds reach 8 km from the origin in each direction.** Beyond that, neighbouring `f32` positions are more than a
  millimetre apart, and objects start to shake up close. Log a warning.

### 2. Files

| File | Holds |
|---|---|
| `town.vscene` | Settings, and the entities that are always loaded |
| `town.cells/<grid>_<x>_<z>.vcell` | One cell. The same JSON as a scene |

- A cell's file holds its own ids, 1 to N. Nothing refers to an entity in another cell.
- Saving writes only cells that changed, so a change to one crate is one small file in git.
- A small scene stays one file. `vulky split <scene>` divides one, and the editor offers it above 20,000 entities.

### 3. Import cells

Reading JSON is far too slow for this: it would be most of the loading time. The importer turns each `.vcell` into a
`.vasset` of type 5:

| Chunk | Contents |
|---|---|
| `CELD` | 32 bytes: grid, x, z (`i32` each), entity count, component block count (`u32` each), 12 zero bytes |
| `TREE` | Per entity, 8 bytes: parent, or `0xFFFFFFFF`; flags |
| `CMPN` | One per component type: name hash, layout hash (`u64` each), count (`u32`), 4 zero bytes, then the entity numbers (`u32` each), then the components, packed |
| `JSON` | Components the importer doesn't know, as text: entity number, name, value |

- **`Describe` writes the components,** through a visitor for binary data.
- **`vulky` and the editor don't know a game's own components,** because they aren't linked with the game. Those stay
  text, and the game, which knows them, reads them in the loading job. It's slower, but not on the main thread. A
  component that occurs a hundred thousand times belongs in the engine.
- **The layout hash** covers the names and types of the fields. If it doesn't match the running program, the cell is out
  of date and is imported again.
- The file's dependency list names every model the cell uses.
- `asset_import` now links `scene`, for the components. `scene` doesn't link it back, so games still don't contain an
  importer.
- Update [asset-pipeline.md](../asset-pipeline.md#file-format) in the same commit.

### 4. Add and remove whole cells

- **`Scene::AddCell` appends each component type in one go,** because the file already holds them packed. That's one
  copy per type and one table entry per entity, not one function call per component.
- `Scene::RemoveCell` removes a cell's entities the same way.
- Both record changes as usual, so physics and drawing need no special case.
- **At most 0.2 ms per frame for both,** measured with the clock after every 64 entities. A cell can take several
  frames. Its entities appear as they come, nearest cell first.
- `WaitForCells` ignores the limit, for a loading screen or after a teleport.

### 5. Assets that come and go

Until now, `UnloadUnused` was called when a level changed. Here nothing ever changes the level.

- `RenderAssetCache` counts, for each model, how many loaded cells use it. **It's still not reference counting per
  component** ([why not](../api-design.md#assets)): a cell is added in one place and removed in one place, so no count
  can be missed. The scene's own entities hold their models while the scene is open.
- **A model that no cell uses is kept,** in case you turn round. When GPU memory use passes 80% of what's available, the
  models unused for longest go first. AMD [recommends staying below
  80%](https://gpuopen.com/learn/rdna-performance-guide/).
- If everything in use is above 80%, say so in the overlay. That's the sign that loading textures in parts is needed,
  which isn't in this plan.
- Unloading frees GPU memory through the deletion queue, like every deletion.

### 6. Physics near the player

- Only entities within 200 m have bodies, whatever grid they're in. The bridge creates and destroys them when a step
  starts, at most 256 per step.
- **A dynamic body that leaves that distance keeps its place** and stops. It goes on from there when you come back.
- Always create the floor before what stands on it: static bodies first.
- The bridge's Debug check now expects a body only for entities within the distance.

### 7. Remember what happened

You push a crate, walk away and come back. It must still be where you left it.

- When a cell is removed from a world that's playing, and anything in it has changed, write its entities to memory in
  the format of step 3. Next time, load that instead of the file.
- **An entity that has moved into another cell belongs to that one from then on.** Check when its cell is removed: if
  its new cell is loaded, it stays; if not, it's added to that cell's remembered state.
- A deleted entity is simply not in the remembered state.
- A game that saves its progress saves these blocks.

### 8. In the editor

- The edit world loads around the editor camera, with the same code.
- **A cell you've changed stays loaded until the scene is closed.** So nothing unsaved can be lost, and undo always
  finds its entities.
- Moving an entity across a border moves it to the other cell's file when saving. That changes two files.
- Play starts from the loaded cells as they are, changes included. Other cells come from their files.
- The scene tree shows what's loaded, and says how many cells aren't. Double-clicking a cell in the list flies there.

### 9. Measure

`streaming_benchmarks.cpp` and a new camera path for [the speed check](../testing.md#speed-checks): straight across the
dense world at 100 m/s, a turn, and a jump to the far side.

| Measure | Target | Result |
|---|---|---|
| Frame time while flying, 99 of 100 | The same as standing still: 3.33 ms | |
| Main thread time for adding and removing cells, worst frame | 0.3 ms | |
| Cost per entity added, Release and Debug | Sets how fast you can fly | |
| From start to the first frame | Under 2 s | |
| After a jump: until everything within 200 m is there | Under 0.5 s | |
| Memory after an hour of flying | Doesn't grow | |

## Common mistakes

| Mistake | Result |
|---|---|
| Loading and unloading at the same distance | The same cells come and go forever |
| Limiting by number of cells instead of time | One full cell takes 5 ms |
| Working out the wanted cells every frame | Hundreds of cells checked for nothing |
| Removing a cell while a physics step runs | The bridge must wait for the step to end, as for any change |
| Counting model uses per entity | One missed case leaks GPU memory slowly |
| Letting a dynamic body fall before the floor's cell is there | It falls through the world |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Which cells | O(1); O(cells in range) when the camera enters another cell | No, after warm-up | None |
| Adding and removing | At most 0.2 ms | When a pool grows | Fewer entities fit in the 0.2 ms |
| Reading cells | `Background` jobs | One block per cell | Slower, but beside the frame |
| Model counts | O(models in the cell) per cell | No | None |

## Tests

| File | Covers |
|---|---|
| `tests/src/scene/cell_grid_tests.cpp` | Borders, negative positions, each size limit, order by distance, trees with one large child |
| `tests/src/scene/cell_asset_tests.cpp` | Round trip for every component type; a component the importer doesn't know but the loader does, and one that neither knows; a changed layout; damaged and cut files; an empty cell |
| `tests/src/scene/scene_cells_tests.cpp` | Adding a cell equals adding its entities one by one; removing it leaves the scene as before; parents and children |
| `tests/src/world/world_streamer_tests.cpp` | With a hand-driven clock and loader: load and unload distances; nearest first; the time limit; a cell that's wanted, then not, while loading; a missing file; a jump; two worlds |
| | Push a crate, leave, come back. Move it into another cell, leave, come back to each. Delete it, leave, come back |
| | Model counts return to zero after flying away; the memory limit drops the one unused for longest, and never one in use |
| `tests/src/world/streaming_random_tests.cpp` `[random]` | A random walk with random edits: the loaded part always equals the same part of a world that's fully loaded |
| `tests/src/world/physics_bridge_tests.cpp` | Add: bodies come and go with distance; a dynamic body keeps its place; the floor comes first |
| `tests/src/editor/editor_cells_tests.cpp` | A changed cell stays loaded; saving writes only changed files; moving across a border; Play with unsaved changes |

## Done when

- [ ] The table in step 9 is filled in and its targets are met
- [ ] Flying across the dense world for ten minutes gives no late frame that standing still wouldn't, and memory ends
      where it began
- [ ] Editing one crate in a split scene changes one file in git
- [ ] `docs/architecture.md` describes cells
