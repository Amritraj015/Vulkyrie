export module vulkyrie.rhi.frame_packet;

import std;
import glm;
import vulkyrie.core.time_step;
import vulkyrie.rhi.constants;
import vulkyrie.core.types;

export namespace Vulkyrie {

    struct ViewInfo final {
        glm::mat4 ViewMatrix{ 0 };
        glm::mat4 ProjectionMatrix{ 0 };
        glm::vec3 CameraPosition{ 0 };
        f32 NearPlane = 0.1f;
        f32 FarPlane = 1000.0f;
        u32 ViewportWidth = 0;
        u32 ViewportHeight = 0;
    };

    struct DrawItem final {
        u32 MeshletRangeOffset = 0;
        u32 MeshletRangeCount = 0;
        u32 MaterialIndex = kInvalidRendererIndex;  // The index of the material in the bindless material buffer.
        u32 TransformIndex = kInvalidRendererIndex; // The index of the transform in the transform SSBO.
        u32 PipelineIndex = kInvalidRendererIndex;  // The index of the pipeline in the packet's list of pipelines.
    };

    struct FramePacket final {
        ViewInfo MainView{};
        usize FrameIndex;
        Timestep deltaTime;
        std::span<const ViewInfo> ShadowViews{};
        std::span<const DrawItem> Opaque{};
        std::span<const DrawItem> Transparent{};
        u64 TransformBufferOffset = 0; // The offset of the transforms in the "mega" buffer.
        u64 MaterialBufferOffset = 0;  // The offset of the materials in the "mega" buffer.
    };

} // namespace Vulkyrie
