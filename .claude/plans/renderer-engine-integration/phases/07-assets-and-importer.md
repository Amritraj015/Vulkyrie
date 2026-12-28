# Phase 7: Assets, importer and hot reload

**Goal:** models and textures are imported once into engine files, loaded in the background, and updated in the running
editor when their source changes.

**You'll see:** your backpack model and a glTF sample model in the sandbox, in less detail the further away they are.
Edit a texture while the editor runs, save, and it changes.

**Needs first:** phase 6.

File layouts and rules are in [asset-pipeline.md](../asset-pipeline.md). This page is the order to build them in.

## Files

| Action | Files |
|---|---|
| Add | `engine/assets/` (`asset_id`, `asset_ref`, `asset_server`, `asset_file_reader`, `asset_file_writer`, `asset_manifest`, `mesh_asset`, `texture_asset`, `material_asset`, `model_asset`), `engine/asset_import/` (`importer`, `model_importer`, `texture_importer`, `asset_meta`, and private files), `engine/shader_compiler/` (`shader_compiler`), `engine/world/render_asset_cache.{cppm,cpp}`, `editor/src/asset_watcher.{cppm,cpp}`, `vulky-cli/src/import_command.{cppm,cpp}` |
| Change | `vulky-cli/src/main.cpp` and `CMakeLists.txt`, `engine/application/application.*`, `engine/CMakeLists.txt`, `engine/renderer/CMakeLists.txt` (assimp and stb leave), `vcpkg.json`, `cmake/Dependencies.cmake`, `docs/architecture.md`, `examples/sandbox/` |

New packages: `zstd`, `meshoptimizer`, `mikktspace`, `basisu`, `nlohmann-json`, `efsw`. All are in vcpkg. `shader-slang`
came in phase 2.

## Steps

### 1. Libraries and links

- Create the libraries with `vulkyrie_add_library`, each with its umbrella module (`engine/assets.cppm` and so on),
  following "Adding a library" in [docs/architecture.md](../../../../docs/architecture.md).
- **`asset_import` and `shader_compiler` must not be in `Vulkyrie::Engine`,** which every app links. The editor,
  `vulky-cli` and `tests` link them directly.
- `world` starts here with only `RenderAssetCache`. Phase 8 fills it.
- Add a test build that links the sandbox and checks that no assimp symbol is in it.

### 2. The file format

- `AssetFileWriter` and `AssetFileReader`, with the header, chunk table and checksums.
- The reader takes bytes, not a path, so tests need no disk.
- **Check every number before using it.** Write the check so it can't overflow: `offset <= size && length <= size -
  offset`.
- Read numbers with `std::memcpy`, never by casting a pointer into the file.
- Checksums: use xxHash from zstd's own headers only if it's exported; otherwise a small XXH64 in `engine/core/`. The
  engine must not depend on a library's internals.

### 3. `AssetServer`

- One I/O thread with a request queue. It uses `std::jthread` and stops at shutdown even with requests waiting.
- **The I/O thread doesn't schedule jobs.** The job system runs a job inline when it's submitted from a thread it
  doesn't own, so decoding would happen one file at a time on that thread. Finished reads go to a queue; `Update`, on
  the main thread, schedules the jobs.
- **Every job in this phase is `Background`:** decoding, importing, compiling shaders. Without that, the main thread
  could pick one up while it waits for frame work.
- Assets are stored per type in a hash map from id to entry. `TryGet` returns a pointer that's valid until the next
  `Update`.
- `Load` for something already loading or loaded does nothing, so calling it every frame is harmless.
- Dependencies: a model is `Ready` when it's decoded, not when its textures are. Its parts appear as they arrive.
- A loop in the dependencies is an error. `Load` marks entries before following them, so it can't recurse forever.
- Memory goes to `MemoryTag::Assets`.

### 4. The importer

Build it in this order, testing each: `.vmeta` read and write → texture import → OBJ → glTF → levels of detail →
meshlets → skipping unchanged files.

- Assimp's axis and unit handling differs by format. Set its flags explicitly and check the results with a small model
  whose correct output is known: a cube with a different colour on each face and an asymmetric texture.
- Turn off assimp's own optimisation flags. meshoptimizer does it better and in a known order.
- A mesh with no texture coordinates gets zeros, and no tangents. A mesh with no normals gets generated ones.
- **Assimp and stb parse untrusted files.** They run only in the editor and the CLI. Limit input size (2 GB) and catch
  failures without stopping the program.
- Report problems with the file, the object's name and what to do: `crate.gltf: material "Wood" uses a specular map,
  which isn't supported.`
- **Report a mesh that can't be simplified.** If the last level still has more than a quarter of the triangles, warn
  with both counts. It's usually a model where every triangle has its own vertices, or one with many texture seams. A
  few such models, used thousands of times, can cost the whole frame.

### 5. `vulky import`

```
vulky import <file or folder> [--project <folder>] [--force] [--check]
```

`--check` changes nothing and returns an error code if anything is out of date, for automated builds. The build of
`sandbox` runs `vulky import` on its assets before copying them.

### 6. `RenderAssetCache`

- Turns asset events into renderer calls, and keeps `AssetID → handle`.
- `Get(AssetRef<ModelAsset>)` returns the model's parts as `{ MeshHandle, MaterialHandle, glm::mat4x3 }`, valid until
  the next `Update`. Not loaded yet: starts loading and returns an empty list.
- **The list stays empty until every material of the model has been read.** Materials decide the pipeline, and changing
  that later goes through every instance ([api-design.md](../api-design.md#scenes-and-instances)). Materials are tiny
  files. Meshes and textures may still be loading.
- **It keeps a log of models whose part list appeared or changed.** Each `World` remembers how far it has read, so two
  worlds both see every change, and nobody has to look through all entities to find one. An entry is 8 bytes and the log
  is never shortened.
- A reload calls `Update*` on the same handle. If a model's part list changes, only this list changes.
- Slices of the loaded file are passed on as `SharedBlob`, so nothing is copied on the main thread. After upload, the
  CPU copy is freed when the last slice is released.
- At most 64 new objects per frame. How many bytes are copied per frame is [`Uploader`'s
  business](04-bindless-and-uploads.md#8-uploader-data-that-stays).

### 7. Draw the backpack

Add its `.vmeta` with the metal/roughness overrides from [asset-pipeline.md](../asset-pipeline.md#ids-and-vmeta-files).

**Add a glTF sample too:** [Damaged
Helmet](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/DamagedHelmet) uses every texture slot.
Check its licence file before committing it. Your sample models are all OBJ, which can't prove that metal/roughness
works.

### 8. Hot reload

- `AssetWatcher` in the editor wraps efsw. Its callback runs on its own thread; it only adds a path to a queue.
- Follow the five steps in [asset-pipeline.md](../asset-pipeline.md#hot-reload).
- Watch the source folder, never the output folder, or an import would trigger itself.
- A deleted source keeps its last imported version, with a warning.
- Linux limits the number of watched folders (`fs.inotify.max_user_watches`). When adding one fails, say so and keep a
  "re-import" button.

### 9. Shader hot reload

- `shader_compiler` wraps Slang's library: source file in, `ShaderBlob` and a list of imported files out.
- The editor watches `engine/renderer/shaders/`. A change compiles in a `Background` job, then
  `PipelineCache::InvalidateShader` and rebuild, still in a job, then swap at the start of a frame.
- **`InvalidateShader` takes the old key and the new one.** A `ShaderKey` is a hash of the compiled bytes, so an edited
  shader has a new key, and rebuilding with the old key would give the old shader.
- **A rebuilt pipeline stays under the description that passes ask with,** which still holds the first key. Store the
  shader keys each pipeline was last built with beside it, or the second edit of a shader finds no pipelines to rebuild.
- If a rebuild fails, keep the old pipeline.
- `ShaderModuleCache` gets two functions: `Insert` creates a module from a blob that `ShaderLibrary` doesn't have, and
  `Invalidate` hands a replaced module to the deletion queue.
- A module only points at its entry point's name. Keep the compiled blob alive for as long as its module.
- Use the same flags as `cmake/Shaders.cmake`. Keep them in one shared list, or the editor and the game will differ.

## Common mistakes

| Mistake | Result |
|---|---|
| Trusting a size from a file | A damaged file crashes the editor |
| Reading a file as soon as the watcher reports it | Half-saved image, failed import |
| Generating colour mips without converting to linear | Textures darken with distance |
| Compressing normal maps as colour | Blocky highlights |
| Computing tangents after welding | Seams on mirrored parts |
| Simplifying before welding | Nothing can be simplified: no two triangles share a vertex |
| Storing a level's error as meshoptimizer returns it | It's relative to the mesh's size. Large meshes switch far too early |
| Reference counting assets | See [api-design.md](../api-design.md#assets) |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| `AssetServer::Update` | O(finished) | When something finishes | None |
| `RenderAssetCache::Get` | O(1), one hash lookup | No | None |
| Loading | `Background` jobs, on at most half of the workers | One block per file | Checksums are slow unoptimised. Skip data chunks' checksums in Debug if loading takes over a second |
| Importing | Editor and CLI only | Yes | BC7 is slow; compile `texture_importer.cpp` with optimisation in Debug |

## Tests

| File | Covers |
|---|---|
| `tests/src/assets/asset_file_tests.cpp` | Round trip for each type; every header field damaged in turn; cut at every length; unknown chunk; wrong version; overflow values |
| `tests/src/assets/asset_server_tests.cpp` | States, events, missing file, duplicate loads, dependencies, a loop, unload, shutdown while loading |
| `tests/src/assets/asset_manifest_tests.cpp` | Lookup, rename, same name with two types |
| `tests/src/asset_import/asset_meta_tests.cpp` | Created once; ids kept; duplicate id; damaged JSON; unknown fields kept |
| `tests/src/asset_import/model_importer_tests.cpp` | Cube in OBJ and glTF gives the same result; axes; texture direction; node transforms; missing normals; several materials; every triangle in exactly one meshlet of its level. Levels of detail: each has fewer triangles than the one before, errors never shrink, every index is valid, a sphere's measured distance from the original is at most twice the stored error (meshoptimizer calls its error approximate), a cube stays one level, a mesh of separate triangles warns |
| `tests/src/asset_import/texture_importer_tests.cpp` | Each role; sizes 1×1, 3×5, 4096; mips of colour, normal and cut-out; compression error under a limit |
| `tests/src/asset_import/importer_tests.cpp` | Same input gives the same bytes; skip; each kind of change re-imports; failure keeps the old file |
| `tests/src/world/render_asset_cache_tests.cpp` | Reload keeps handles; limits per frame; failed assets; no parts before the last material is read; two readers of the log each see every change once |
| `tests/src/shader_compiler/shader_compiler_tests.cpp` | Compiles; reports errors with the line; lists imports; matches the build's output |
| `tests/src/renderer/common/pipeline_cache_tests.cpp` | An edited shader rebuilds only the pipelines that use it; a second edit works too; a failed rebuild keeps the old pipeline |
| `tests/src/renderer/common/shader_module_cache_tests.cpp` | Insert, invalidate; a replaced module goes through the deletion queue |
| Golden images | `backpack.png`, `damaged_helmet.png` (unlit; phase 9 replaces them) |

Test models are tiny and written by hand, in `tests/src/assets/models/`.

## Done when

- [ ] Saving a texture, a material or a model updates the running editor without a restart
- [ ] A broken file shows an error and keeps the old version
- [ ] `sandbox` contains no assimp, Slang or basisu code
- [ ] Deleting `.vulkyrie/` and importing again gives identical files
- [ ] While a 100 MB model loads, 99 of 100 frames of the dense scene still meet the target
- [ ] The backpack has at least four levels of detail, and you can't see it switch between them while flying past
- [ ] The speed check is run again with the backpack and the helmet among the dense scene's meshes, and recorded here
