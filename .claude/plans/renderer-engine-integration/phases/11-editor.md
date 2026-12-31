# Phase 11: Editor

**Goal:** build a scene without writing code, and run it safely.

**You'll see:** drag a model in, move it with handles, press Play, watch it fall, press Stop, and everything is back
where it was.

**Needs first:** phases 5, 8 and 9.

## Files

| Action | Files |
|---|---|
| Add | `editor/src/editor_context.{cppm,cpp}`, `editor/src/editor_camera.{cppm,cpp}`, `editor/src/panels/{viewport,scene_tree,inspector,asset_browser,log}_panel.{cppm,cpp}`, `editor/src/component_inspector.cppm`, `engine/renderer/passes/{object_id_pass,outline_pass}.cppm`, `engine/renderer/shaders/{object_id,outline}.slang` |
| Change | `editor/src/vulkyrie_layer_ui.*`, `editor/src/vulkyrie_editor.*`, `engine/renderer/renderer_impl.cppm`, `engine/ui/ui_context.*`, `vcpkg.json` (`imguizmo`, `nativefiledialog-extended`), `docs/architecture.md` |

The editor is an app. **It uses only public engine functions.** If it needs something else, a game would too: add it to
the engine.

## Steps

### 1. `EditorContext`

Shared by all panels: the edit `World`, the play `World` (or null), the selection, the project folder, and whether there
are unsaved changes. Panels get it in their constructor. A panel never holds a pointer to another panel.

`ActiveWorld()` returns the play world while playing. Every panel uses it, so inspecting works during play.

### 2. Viewport panel

- Create one viewport, show its texture with `ImGui::Image`, and draw the active world into it from `OnRender`.
- **Resize when the size has been steady for 100 ms.** Dragging a splitter would otherwise create new images every
  frame. Until then the picture is stretched.
- **Input:** the panel is an ImGui window, so ImGui claims the mouse over it. Call
  `UIContext::SetInputPassthrough(true)` while the mouse is over the picture or a drag that began there continues.
- A collapsed or hidden panel doesn't render.
- `EditorCamera` isn't an entity, or it would be saved. Hold the right mouse button to look and fly; F frames the
  selection.

### 3. Click to select

- On a click, call `RequestPick`. For that frame only, the graph gets a pass that draws each object's number into an
  `R32Uint` image, tested against the existing depth, and copies one pixel to a readback buffer. It draws the lists that
  the depth pass used, with a scissor of that one pixel.
- **The pass exists only when asked for**, so picking costs nothing otherwise.
- The answer arrives two frames later through `TakePickResult`, and `World::ResolvePick` turns the instance into an
  entity. If the object was removed meanwhile, the handle's generation shows it and the answer is "nothing": a slot
  isn't reused while a frame that drew it is still in flight.
- `kInvalidRendererIndex` means background: clear the selection. Clear the image to that value. It's a whole number, and
  `ColorAttachmentOptions::ClearColor` holds fractions, so add a second clear value of four `u32` for whole-number
  formats. [Phase 3](03-frame-graph-on-vulkan.md#8-attachments) leaves it out.

### 4. Outline

Draw the selection's instances, a list written by the CPU, to a small image, then colour pixels whose neighbours differ.
It shows through walls, which is what you want when editing.

### 5. Handles

Use [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo), which is in vcpkg.

- **Give it an ordinary projection matrix** with the same field of view. Ours has reversed depth and no far plane, which
  it isn't written for. It draws in 2D, so depth doesn't matter.
- The result is a world matrix; convert it to local with the parent's inverse.
- While playing, dragging a dynamic body calls `World::Teleport`.
- W, E and R choose move, rotate and scale. Hold Ctrl to snap.

### 6. Scene tree

- Draw rows only for what's visible (`ImGuiListClipper`), so a million entities stay smooth. Keep a flat list of open
  rows. Update it where the tree changed: rebuilding all of it for one new entity would be a slow frame.
- Searching by name goes through every entity, so it's a `Background` job on a copy of the names, started when the text
  hasn't changed for 200 ms.
- Drag to re-parent. Right-click: create, duplicate, delete, rename.
- **Collect changes and apply them after the loop.** Deleting while drawing the tree breaks the iteration.

### 7. Inspector

An ImGui visitor for `Describe`, so every component appears without extra code, including a game's own.

| Field type | Widget |
|---|---|
| Number, vector | Drag box; `visitor.Field("mass", c.Mass, { .Min = 0.0f })` sets limits |
| Rotation | Three angles in degrees. **Keep the angles while editing;** converting back from a quaternion each frame makes them jump |
| Colour | Colour picker |
| Enumeration | Drop-down, from a table of names |
| `AssetRef<T>` | Name, drop target, and an error if it failed to load |

- Compare before and after, and call `Edit` only if something changed. Calling it always would rebuild the body every
  frame.
- "Add component" lists the registry.

### 8. Asset browser

Folders under `assets/`, with each file's state: current, importing, failed (with the message). Drag a model into the
viewport or tree to create an entity. Double-click a scene to open it. Files dropped on the window are copied into the
project and imported.

Thumbnails are a possible later addition: a second scene in `FramePacket::Scenes`.

### 9. Play, Pause, Stop

- **Play:** clone the edit scene into a new `World` with `SimulatePhysics = true`. **Stop:** delete it.
- Tint the window while playing, so nobody edits the copy by mistake and wonders where the changes went.
- "Step" runs one fixed step while paused.
- The selection carries over because ids match. Entities created during play lose their selection on Stop.

### 10. Files

- New, open, save, save as. Ask before losing unsaved changes, on closing too.
- Save a backup every five minutes to `.vulkyrie/backup/`, if something changed.
- The window's title shows the scene, with `*` when unsaved.

### 11. Undo (optional; do it last)

`Scene` changes only through a few functions, so one place can record them:

- Record components before and after an edit as JSON, using `Describe`. A drag is one entry, from press to release.
- Deleting an entity records its whole subtree. **Undoing must give it its old id back,** or older entries point at
  nothing. That needs a `Scene::RestoreEntity(entity)`.
- Undo is off while playing.

## Common mistakes

| Mistake | Result |
|---|---|
| Waiting for the GPU to answer a pick | A stall on each click |
| Holding a component reference between frames | Crash after another entity gets one |
| Game code calling the editor | The game then needs the editor to build |
| Saving during play | Overwrites the scene with fallen crates. Save always writes the edit world |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Panels | O(visible rows). Counted in the 0.2 ms for UI while the editor is in front of you; a game doesn't have them | ImGui's own | ImGui is slow in Debug. If it matters, build it optimised through a vcpkg overlay triplet |
| Picking | One extra pass, only on a click | No | None |
| Outline | One small pass, only with a selection | No | None |
| Play | Once: O(loaded scene). A million entities are about 250 MB to copy, so a short pause | Yes | — |

## Tests

| File | Covers |
|---|---|
| `tests/src/editor/editor_context_tests.cpp` | Play, Stop: the edit scene is byte-identical when saved before and after 600 steps; selection across Play and Stop; Stop during loading |
| `tests/src/editor/component_inspector_tests.cpp` | No `Edit` without a change; every field type; angles are stable |
| `tests/src/editor/scene_tree_tests.cpp` | Re-parent, delete with children, duplicate; the list of open rows after random changes equals one built from scratch |
| `tests/src/editor/undo_tests.cpp` | Random edits, undo all, compare with the start; redo all, compare with the end |
| `tests/src/renderer/picking_tests.cpp` `[gpu]` | Overlapping objects, background, cut-out holes, a mesh with no id, edge pixels |
| Golden image | `outline.png` |

Tests can't link an executable, so move the editor's logic into a small static library that `editor` and `tests` both
link.

By hand, the whole loop in "Done when", once with a debugger attached and validation on.

## Done when

- [ ] Import a model → place it → add a body → Play → Stop → save → close → reopen: the scene is exactly as saved
- [ ] The editor doesn't include a graphics header
- [ ] A game's own component shows in the inspector with no editor change
- [ ] `docs/architecture.md` describes the editor's structure
