# Asset pipeline

How `crate.gltf` becomes something the renderer can draw, and how it updates while the editor runs. Built in [phase
7](phases/07-assets-and-importer.md).

- [Overview](#overview)
- [Folders](#folders)
- [Ids and `.vmeta` files](#ids-and-vmeta-files)
- [Importing](#importing)
- [File format](#file-format)
- [Loading](#loading)
- [Hot reload](#hot-reload)
- [Rules](#rules)

## Overview

```
crate.gltf + crate.gltf.vmeta          you edit these
        │  vulky import, or the editor       asset_import: assimp, meshoptimizer, basisu
        ▼
9f3a….vasset                           ready for the GPU: no parsing, no conversion
        │  AssetServer                       assets: I/O thread + jobs
        ▼
MeshAsset, TextureAsset, …             slices of one memory block
        │  RenderAssetCache                  world: renderer calls
        ▼
MeshHandle, TextureHandle, …
```

**Games load only `.vasset` files.** They don't contain assimp, and a model with 100,000 vertices loads as fast as the
disk can read it.

## Folders

| Path | Holds | In git |
|---|---|---|
| `<project>/assets/` | Sources and their `.vmeta` files | Yes |
| `<project>/.vulkyrie/imported/<id>.vasset` | Import output | No. Deleting it only costs a re-import |
| `<project>/.vulkyrie/imported/manifest.vman` | Binary. Asset name and type → id → file, plus the hash each import was made from | No |

`assets.Load<ModelAsset>("models/crate")` looks up the source's path under `assets/`, without its extension. The type is
part of the key, so `crate.gltf` and `crate.png` don't clash. One source can give several assets;
`models/crate#mesh/Lid` names one of them.

## Ids and `.vmeta` files

Each source has a file beside it, `crate.gltf.vmeta`, created at the first import:

```json
{
  "version": 1,
  "id": "9f3a61c2d47b0e58",
  "importer": "model",
  "settings": {
    "scale": 1.0,
    "generateMeshlets": true
  },
  "subAssets": {
    "mesh/Lid": "0b77d1e9a2c4f613",
    "mesh/Body": "5e20c86f9a1b3d74",
    "material/Wood": "c4418fe0372d95ab",
    "texture/wood_basecolor": "71ad0c35be92f846"
  }
}
```

- **An id is 64 random bits and never changes.** Scenes store ids, so renaming or moving a source with its `.vmeta`
  breaks nothing.
- **Sub-assets are matched by name.** Re-exporting a model keeps the id of every mesh that kept its name.
- **`.vmeta` files belong in git.** Without them, another checkout would create different ids and scenes would lose
  their references.
- **Copying a source together with its `.vmeta` duplicates the id.** The scan detects two paths with one id. The path
  already in the manifest keeps it; the other gets new ids and a warning.

Ids are stored as strings because JSON numbers can't hold 64 bits exactly.

**Texture settings** choose the format:

| `role` | Stored as | Mips filtered as |
|---|---|---|
| `color` (default) | BC7, sRGB | Colour, in linear light |
| `normal` | BC5, two channels; the shader rebuilds Z | Vectors, renormalised |
| `data` | BC7, linear | Plain values |
| `mask` | BC4 | Plain values |
| `ui` | RGBA8, sRGB, no mips | — |

A model importer sets the role of each texture from how its material uses it. A standalone image is `color` unless its
name ends in `_normal` or `_n`.

**Material overrides.** OBJ has no metal/roughness, so its `.vmeta` can supply it:

```json
"materials": {
  "Scene_-_Root": {
    "metallicFactor": 0.0,
    "roughness": "roughness.jpg",
    "occlusion": "ao.jpg"
  }
}
```

Your backpack model needs this: `backpack.mtl` references colour, normal and specular maps, while `roughness.jpg` and
`ao.jpg` sit beside it unused.

## Importing

One function, called by `vulky import` and by the editor:

```cpp
struct ImportResult final {
    std::vector<ImportedAsset> Assets;     // id, type, name, output path
    std::vector<ImportMessage> Messages;   // errors and warnings, with the source path
    bool Skipped = false;                  // nothing had changed
};

[[nodiscard]] ImportResult Import(const std::filesystem::path &source, const ImportContext &context);
```

**When an import is skipped.** The key hashes the source, every file it references (`.mtl`, `.bin`, images), the
settings in `.vmeta`, and the importer's version number. If the manifest has the same key, there's nothing to do.
Modified times are checked first, so an unchanged folder isn't read at all. **Raise the importer's version whenever its
output changes.**

**Writing is atomic.** Write to a temporary file in the same folder, then rename it. A crash or a reader never sees half
a file.

### Models

The order matters; each step needs the one before.

1. **Read** with assimp: triangulate, generate normals where missing, split by material.
2. **Convert to engine axes** (right-handed, Y up, metres). glTF already matches. Apply `scale`.
3. **Normalise texture coordinates** so (0, 0) is the image's upper-left corner, which is [glTF's
   rule](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#images) and Vulkan's. OBJ starts at the lower left. A
   test model with an asymmetric texture checks both formats, because assimp may already flip one of them.
4. **Tangents** with MikkTSpace, where a normal map is used. It works on unindexed triangles, so it runs before welding.
   Normal maps are baked against this exact algorithm; another one shows seams.
5. **Weld** identical vertices.
6. **Optimise** with meshoptimizer, in the order [its documentation
   gives](https://github.com/zeux/meshoptimizer#core-pipeline): vertex cache, overdraw, vertex fetch.
7. **Build meshlets** and their bounds: 64 vertices, 124 triangles, cone weight 0.25. Phase 11 tests other sizes, which
   only needs a re-import.
8. **Pack** attributes into 16 bytes.
9. **Bounds**: a sphere and a box per mesh, and for the whole model.

**Converting an OBJ material:** `Kd` and `map_Kd` become base colour; `map_Bump` becomes the normal map; metallic is 0;
roughness is `sqrt(2 / (Ns + 2))`, a common approximation. `map_Ks` has no equivalent and logs a warning.

### Textures

1. Decode with stb. Reject anything larger than 16,384 on a side.
2. Generate mips with `stb_image_resize2`, filtered by role. For cut-out textures, scale each mip's alpha so the same
   share of pixels passes the cutoff; otherwise foliage thins out with distance.
3. Compress. `basisu` encodes to its UASTC format, which it then converts to BC7, or later to ASTC for Apple GPUs.
   `stb_dxt.h` does BC4 and BC5. Sizes that aren't a multiple of 4 are padded by repeating the edge. In a Debug build
   this step is slow, so jobs handle blocks in parallel and unchanged files are skipped.

## File format

Little-endian. Offsets are from the start of the file.

**Header, 64 bytes**

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Magic: `VASF` |
| 4 | 2 | Asset type: 1 mesh, 2 texture, 3 material, 4 model |
| 6 | 2 | Format version of that type |
| 8 | 8 | Asset id |
| 16 | 8 | Import key (see above) |
| 24 | 8 | File size, to detect a truncated file |
| 32 | 4 | Chunk count |
| 36 | 4 | Dependency count |
| 40 | 8 | Checksum of everything before the first chunk, with this field as 0 |
| 48 | 16 | Zero |

Then the **dependencies** (8-byte ids: a model lists its meshes and materials, a material its textures), then the
**chunk table**, 40 bytes per entry:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Kind, four letters |
| 4 | 4 | Flags. Bit 0: compressed with zstd |
| 8 | 8 | Offset, a multiple of 16 |
| 16 | 8 | Size in the file |
| 24 | 8 | Size after decompression |
| 32 | 8 | Checksum of the stored bytes |

Readers skip chunk kinds they don't know, so adding one doesn't break old files.

**Mesh**

| Chunk | Contents |
|---|---|
| `MSHD` | 64 bytes: vertex count, index count, meshlet count, meshlet vertex count, meshlet triangle bytes (`u32` each), meshlet vertex and triangle limits (`u16` each), bounding sphere (4 `f32`), box minimum and maximum (3 `f32` each) |
| `POSN` | `vec3` per vertex |
| `ATTR` | [`VertexAttributes`](api-design.md#meshes) per vertex |
| `INDX` | `u32` per index |
| `MLET` | Per meshlet, 16 bytes: vertex offset, triangle offset (`u32`), vertex count, triangle count (`u16`), 4 zero bytes |
| `MLVX` | `u32` per meshlet vertex: an index into `POSN` |
| `MLTR` | 3 bytes per triangle: indices into the meshlet's vertices. Each meshlet starts on a multiple of 4, which the importer pads for; meshoptimizer packs them tightly |
| `MLBD` | Per meshlet, 20 bytes: bounding sphere (4 `f32`), cone axis and cutoff (4 `i8`) |

**Texture**

| Chunk | Contents |
|---|---|
| `TEXD` | 16 bytes: width, height (`u32`), mip count, format (`u16`), sampler preset (`u8`), 3 zero bytes |
| `MP00`, `MP01`, … | One mip each, tightly packed. **The smallest is stored first in the file**, so streaming can later read a prefix |

**Material**

| Chunk | Contents |
|---|---|
| `MATL` | 96 bytes: base colour (4 `f32`), emissive (3), metallic, roughness, normal scale, occlusion strength, alpha cutoff (`f32` each), five texture ids (`u64`; 0 is none) in the order base colour, metal/roughness, normal, occlusion, emissive, alpha mode, double-sided (`u8` each), 6 zero bytes |

**Model**

| Chunk | Contents |
|---|---|
| `MODL` | 48 bytes: part count (`u32`), 4 zero bytes, bounding sphere (4 `f32`), box (6 `f32`) |
| `PART` | Per part, 64 bytes: mesh id, material id (`u64`), transform (`mat4x3`) |
| `NAME` | Zero-terminated part names, for the editor |

**Format numbers in files are their own list** (`AssetTextureFormat`), with fixed values. The engine's `Format` enum can
be reordered without breaking files.

**Versions.** A reader accepts only the version it was built for and reports others as out of date; the editor then
re-imports. There's no upgrade code, because the source is always there.

## Loading

| # | Step | Thread |
|---|---|---|
| 1 | `Load` finds the id, marks it `Loading`, queues the read | Main |
| 2 | Read the whole file into one block | I/O |
| 3 | `Update` takes finished reads and schedules one job each | Main |
| 4 | Check the header and every checksum, decompress, make a typed view | Worker |
| 5 | `Update` publishes the asset and an event, and queues its dependencies | Main |
| 6 | `RenderAssetCache` creates GPU objects from the event | Main; O(1) per object |
| 7 | Copy into upload memory | Worker |
| 8 | The GPU copies; the handle becomes ready | GPU |

A model shows as soon as its first mesh is ready, with fallback textures until the real ones arrive.

**A damaged file is reported, never trusted.** Every offset and size is checked against the file size with overflow-safe
arithmetic before use, index values are checked against the vertex count, and a failed check gives `AssetState::Failed`
and the fallback.

`RenderAssetCache::Update` creates at most 64 objects and queues at most 32 MB per frame, so a large level doesn't
freeze the window. Both numbers are settings.

## Hot reload

In the editor only.

1. A file watcher (efsw) reports a change under `assets/`.
2. Changes are collected until nothing has happened for 200 ms. Programs save in several steps, and some write a new
   file and rename it over the old one.
3. The files that depend on it are found: a changed `.mtl` or image re-imports the model that references it.
4. The import runs in a job. **If it fails, the old version stays and the error shows in the editor.**
5. On success, the asset server reloads that id. `RenderAssetCache` calls `UpdateMesh`, `UpdateTexture` or
   `UpdateMaterial` on the same handle.

Nothing else in the engine knows a reload happened. Components hold ids and draws hold handles; neither changes.

Shaders reload the same way through `shader_compiler`: compile in a job, replace the module, rebuild its pipelines, swap
at the start of a frame. A shader that doesn't compile keeps the old pipeline and shows the error.

## Rules

1. `engine/assets/` never includes assimp, JSON or a graphics header. It reads `.vasset` files and the manifest, nothing
   else.
2. The importer's output depends only on its inputs. Same source, settings and version give the same bytes. A test
   imports twice and compares.
3. Anything that can be computed while importing is not computed while loading.
4. Change a file layout → raise that type's version. Change an algorithm → raise the importer's version.
