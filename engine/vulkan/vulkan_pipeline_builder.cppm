module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_pipeline_builder;

import std;
import vulkyrie.rhi.pipeline_types;
import :internal.vulkan_types;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.core.types.static_string;

namespace Vulkyrie {

    class VulkanContext;

    /** @brief Creates a `VkPipeline` from an RHI pipeline descriptor and its compiled shader modules.
     *
     * The caller owns each pipeline that a `Build*` function returns and must destroy it. The builder only owns the
     * pipeline layouts. All pipelines with the same push constant size share a layout, which exists as long as the
     * builder does.
     *
     * All pipelines use dynamic rendering and never a render pass, so the formats of the attachments come from the
     * descriptor's `RenderTargetLayout`. The vertex input is always empty, because shaders read their geometry through
     * the descriptor heap and not from vertex buffers. The viewport, the scissor and the blend constants are dynamic
     * state and must be set on the command buffer.
     *
     * Several threads may call `Build*` at the same time, but not while another thread calls `Destroy`.
     *
     * A builder can't be copied or moved. The `VulkanContext` that it was created with must outlive it. */
    class VulkanPipelineBuilder final {
    public:
        /** @brief Creates a builder without a device. It can't be used until another builder is assigned to it. */
        VulkanPipelineBuilder() = default;

        VE_DELETE_MOVE_AND_COPY(VulkanPipelineBuilder);

        /** @brief Creates a builder for a device.
         * @param context The context that owns the device, the pipeline cache and the descriptor heap. It must outlive
         * the builder.
         */
        explicit VulkanPipelineBuilder(VulkanContext *context) noexcept;

        /** @brief Calls `Destroy`. */
        ~VulkanPipelineBuilder();

        /** @brief Creates a graphics pipeline for dynamic rendering.
         *
         * Pass one module in `stages` for each shader key that the descriptor sets, in the order in which the
         * descriptor declares them: task, mesh, vertex, tessellation control, tessellation evaluation, fragment. If the
         * number of modules doesn't match the number of keys, the call fails.
         *
         * State that doesn't fit the render target layout is ignored. Depth test and depth write need a depth format,
         * and the stencil test needs a format with a stencil aspect.
         *
         * @param descriptor The pipeline state to create.
         * @param stages One compiled module for each shader key that is set, in the order of the descriptor.
         * @returns The pipeline, or an error: `FailedToCreateVulkanGraphicsPipeline`, or the status code of the
         * pipeline layout if that couldn't be created. */
        [[nodiscard]] std::expected<VulkanPipeline, StatusCode> BuildGraphicsPipeline(const GraphicsPipelineDescriptor &descriptor,
                                                                                      const std::span<const VulkanShaderModule> stages);

        /** @brief Creates a compute pipeline.
         * @param descriptor The pipeline state to create.
         * @param stage The compiled compute module.
         * @returns The pipeline, or an error: `FailedToCreateVulkanComputePipeline`, or the status code of the pipeline
         * layout if that couldn't be created. */
        [[nodiscard]] std::expected<VulkanPipeline, StatusCode> BuildComputePipeline(const ComputePipelineDescriptor &descriptor,
                                                                                     const VulkanShaderModule &stage);

        /** @brief Destroys every pipeline layout of this builder.
         *
         * This may be called more than once, and also on a builder without a device. Existing pipelines aren't
         * destroyed, but their layouts are no longer valid, so only call this when nothing uses those pipelines
         * anymore. The builder can still be used afterwards, and creates new layouts in the next `Build*` call. */
        void Destroy();

    private:
        /** @brief A pipeline layout and the push constant size that it was created for. */
        struct LayoutEntry final {
            VkPipelineLayout Layout{ VK_NULL_HANDLE };
            u32 PushConstantBytes{ 0 };

            LayoutEntry(VkPipelineLayout layout, u32 pushConstantBytes)
                : Layout(layout)
                , PushConstantBytes(pushConstantBytes) {
            }
        };

        /** @brief How many layouts to reserve memory for. A layout only depends on the push constant size, so a few are
         * enough. */
        static constexpr usize kExpectedLayoutCount = 8;

        /** @brief The Vulkan context. */
        VulkanContext *pContext{ nullptr };

        /** @brief The pipeline layouts that were created so far. */
        RendererVector<LayoutEntry> mLayouts;

        /** @brief Protects `mLayouts`, because several threads can build pipelines at the same time. */
        std::mutex mLayoutsMutex;

        /** @brief Returns the layout for a push constant size, and creates it if it doesn't exist yet.
         *
         * Every layout contains the descriptor set layout of the context and a single push constant range that is
         * visible to all stages, so layouts only differ in this size. The builder still owns the returned layout.
         *
         * @param pushConstantBytes The size of the push constants of the pipeline, or 0 if there are none.
         * @returns The layout, or the status code of the failure. */
        [[nodiscard]] std::expected<VkPipelineLayout, StatusCode> getOrCreateLayout(u32 pushConstantBytes);
    };

} // namespace Vulkyrie
