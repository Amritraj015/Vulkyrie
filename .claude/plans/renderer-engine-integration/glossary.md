# Glossary

Every graphics term these documents use, in plain words.

| Term | Meaning |
|---|---|
| **Acquire** | Ask the window for the next image to draw into. |
| **Arena** | A block of memory you fill front to back and empty all at once. Allocating is one addition. |
| **Aspect (of an image)** | Which part of it is meant: colour, depth or stencil. |
| **Attachment** | A texture being drawn into: colour or depth. |
| **Backend** | The library that talks to one graphics API. Vulkan is the only one so far. |
| **Barrier** | An instruction telling the GPU to finish one kind of work, and make its results visible, before starting another. Missing barriers cause flicker that comes and goes. |
| **Barrier batch** | All the barriers one pass needs, given to the GPU in one call. |
| **Batch** | Draws merged into one command because they share a mesh and pipeline. |
| **BC1–BC7** | Texture compression formats that desktop GPUs read directly. BC7 is for colour, BC5 for two-channel data such as normal maps. |
| **Bindless** | One big table of every texture. Shaders pick an entry by number, so nothing is bound per draw. |
| **Buffer device address** | A pointer to GPU memory that a shader can follow. |
| **Cell** | One square of a large world, loaded and unloaded as a whole. |
| **Command list / command buffer** | A recording of GPU work, submitted later. |
| **Command pool** | The memory command lists come from. Reset all at once; used by one thread at a time. |
| **Compute shader, dispatch** | A GPU program that isn't tied to drawing, and the command that starts it. |
| **Concept** | A C++ compile-time check that a type has the listed functions. |
| **Culling** | Skipping what can't be seen. |
| **Cut-out** | A material where each pixel is either solid or absent, such as leaves. Cheaper than real transparency. |
| **Deletion queue** | Holds deleted GPU objects until no frame uses them. |
| **Descriptor** | A small record telling a shader where a texture or sampler is. (In engine code, a `*Descriptor` struct is different: the parameters for creating something.) |
| **Device lost** | The GPU or its driver reset. Everything on it is gone. |
| **Draw group** | The objects of a scene that share a mesh and a pipeline, so they can share a draw. |
| **Dynamic rendering** | Vulkan 1.3's way of starting a draw into textures without creating a render pass object. |
| **EV100** | A camera exposure number. One step up halves the brightness. |
| **Extraction** | Telling the renderer what changed in the scene, once per frame. |
| **Fallback** | What's drawn when a mesh or texture is missing: a bright, obvious placeholder. |
| **Frame graph** | Passes declare what they read and write; the graph works out order, barriers and temporary textures. |
| **Frame packet** | The cameras, lights and UI of one frame, as the renderer reads them. |
| **Frame slot** | One of two sets of per-frame resources, used in turn. |
| **Frames in flight** | Frames submitted but not finished. At most two. |
| **Generation** | A counter in a handle. It goes up when the slot is reused, so old handles are detected. |
| **Golden image** | A saved, checked picture that a test compares new output with. |
| **Group (of passes)** | Passes that follow each other and are recorded into one command list, by one thread. |
| **Handle** | A small number that refers to an object, checked on use. |
| **HDR target** | A texture that can hold values brighter than white. Lighting writes to it; tonemapping reads it. |
| **Hi-Z** | A stack of smaller copies of the depth texture, used to test whether something is hidden. |
| **Hot reload** | Replacing an asset or shader while the program runs. |
| **Import** | Giving the frame graph a texture or buffer that it doesn't own, such as the window image, and saying how it was last used and how to leave it. |
| **Indirect draw** | Draws whose parameters the GPU reads from a buffer, so one command can start thousands. |
| **Instance** | One object as the renderer knows it: a mesh, a material and a place. |
| **Kinematic body** | A body moved by code that still pushes others, such as a lift. |
| **Label (of a pass)** | A name around a pass's commands, which tools such as RenderDoc show. |
| **Layout (image)** | How the GPU arranges a texture for a use. Barriers change it. |
| **Level of detail (LOD)** | A simpler version of a mesh, drawn when the object is far away. |
| **Light grid** | The view cut into boxes. Each box knows which lights reach it, so a pixel only evaluates those. |
| **Load and store action** | What happens to an attachment when drawing starts (keep, clear, or don't care) and when it ends (keep, or don't care). |
| **Lux, candela, nits** | Units of light: arriving on a surface, leaving a lamp in one direction, and seen from a surface. |
| **Mesh shader** | A GPU program that outputs triangles directly from meshlets, without a vertex shader. |
| **Meshlet** | A cluster of about 64 vertices, small enough to cull on its own. |
| **Mip** | A half-size copy of a texture, used when it's far away. |
| **Occlusion** | Being hidden behind something else. |
| **Octahedral encoding** | A way to store a direction in two numbers instead of three. |
| **99 of 100 frames** | The time that all but the slowest 1% of frames stay under. Often called the 99th percentile, or "1% low" when given as FPS. |
| **Pass** | One step of drawing a frame, such as depth or lighting. |
| **Picking** | Finding which object is under the mouse. |
| **Pipeline** | Shaders plus fixed settings (blending, depth test), compiled for the GPU. Slow to create. |
| **Prefix sum** | A running total of counts, which tells each item where to write in a shared list. |
| **Present** | Show a finished image in the window. |
| **Push constants** | Up to 128 bytes sent directly with a draw. |
| **Priority (of a job)** | How soon a job is needed: this frame, within a few frames, or eventually. A thread that waits only runs jobs at least as urgent as the one it waits for. |
| **Query pool** | A fixed number of places where the GPU writes results such as timestamps. |
| **Queue** | Where work is submitted. Desktop GPUs have separate ones for graphics, compute and copying. |
| **Readback** | Copying GPU results to the CPU. Takes a frame or two to arrive. |
| **RenderDoc** | A free tool that records one frame of a program and shows every command, texture and buffer in it. |
| **Rendering scope** | The commands between the start and the end of drawing into one set of attachments. Copies and barriers aren't allowed in it. |
| **Resizable BAR** | A BIOS setting that lets the CPU write to all of the GPU's memory directly, instead of 256 MB of it. |
| **Reverse-Z** | Storing near as 1 and far as 0, which keeps depth accurate at a distance. |
| **RHI** | Rendering hardware interface: the engine's API-neutral layer (`engine/rhi/`). |
| **Sampler** | How a texture is read: smoothed or not, repeated or clamped at its edges. |
| **Scissor** | A rectangle outside which nothing is drawn. |
| **Semaphore** | A signal between GPU operations. *Binary* is on/off; *timeline* is a counter. |
| **SPIR-V** | The compiled shader format Vulkan reads. |
| **sRGB** | How colours are stored for screens. Not proportional to light, so it must be converted before lighting maths. |
| **Staging buffer** | CPU-visible memory that data passes through on its way to the GPU. |
| **Stencil** | A small whole number per pixel, stored beside depth. The engine doesn't use it yet. |
| **Streaming** | Loading parts of a world while you move through it. |
| **Swapchain** | The two or three images a window cycles through. |
| **Tangent** | The direction along a surface in which its texture runs. Normal maps need it. |
| **Timeline** | A counter the GPU raises when work finishes. The CPU or another queue can wait for a value. |
| **Timestamp query** | The GPU writing down the time, to measure a pass. |
| **Tonemapping** | Squeezing HDR brightness into what a screen can show. |
| **Transient** | A texture or buffer needed for part of one frame. Memory is reused. |
| **UNORM** | Whole numbers read as 0 to 1. |
| **Usage (of a resource)** | How a pass touches a texture or buffer: in which stages, reading or writing, and in which layout. |
| **Validation layer** | A Vulkan debugging tool that reports misuse. |
| **Vertex pulling** | The vertex shader reads vertices from a buffer itself, instead of the GPU feeding them in. |
| **Viewport** | A rectangle a camera is drawn into: the window, or an editor panel. |
| **VRAM** | Memory on the graphics card. |
| **Winding** | The order of a triangle's corners. Counter-clockwise means you see its front. |
| **World** | One running scene, with its own physics. |
