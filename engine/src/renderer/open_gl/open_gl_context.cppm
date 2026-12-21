module;

#include "vulkyrie_macros.h"

export module vulkyrie.renderer.open_gl.open_gl_context;

import vulkyrie.renderer.open_gl.open_gl_types;
import vulkyrie.renderer.rhi.barrier_types;
import vulkyrie.renderer.rhi.capabilities;
import vulkyrie.renderer.rhi.resource_types;
import vulkyrie.renderer.rhi.rhi_types;
import vulkyrie.core.status_codes;
import vulkyrie.renderer.rhi.pipeline_types;

export namespace Vulkyrie {

    class OpenGLContext final {
    public:
        explicit OpenGLContext(const DeviceCreationInfo &info);

        VE_DELETE_MOVE_AND_COPY(OpenGLContext);

        ~OpenGLContext() = default;

        StatusCode Initialize();

        [[nodiscard]] OpenGLImage CreateImage(const TextureDescriptor &descriptor);
        [[nodiscard]] OpenGLBuffer CreateBuffer(const BufferDescriptor &descriptor);
        [[nodiscard]] OpenGLSampler CreateSampler(const SamplerDescriptor &descriptor);
        [[nodiscard]] OpenGLShaderModule CreateShaderModule(const ShaderBlob &blob);
        [[nodiscard]] OpenGLPipeline CreateGraphicsPipeline(const GraphicsPipelineDescriptor &descriptor);
        [[nodiscard]] OpenGLPipeline CreateComputePipeline(const ComputePipelineDescriptor &descriptor);

        void DestroyImage(OpenGLImage image);
        void DestroyBuffer(OpenGLBuffer buffer);
        void DestroySampler(OpenGLSampler sampler);
        void DestroyShaderModule(OpenGLShaderModule shaderModule);
        void DestroyPipeline(OpenGLPipeline pipeline);

        /** @brief Estimates an image's storage. GL exposes no allocator query and cannot alias two textures onto
         * one allocation, so this only ever feeds the frame graph's aliasing report.
         * @param descriptor The descriptor to size. */
        [[nodiscard]] ResourceMemoryRequirements GetImageMemoryRequirements(const TextureDescriptor &descriptor) const;

        /** @brief Reports a buffer's storage. Exact, unlike the image estimate.
         * @param descriptor The descriptor to size. */
        [[nodiscard]] ResourceMemoryRequirements GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const;

        void WaitIdle() const;

        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const {
            return mCapabilities;
        }

        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept {
            return mContextCreated;
        }

        bool DeviceLost() const {
            return mDeviceLost;
        }

        void MarkDeviceLost() {
            mDeviceLost = true;
        }

        // TODO: remove this.
        void test() {};

    private:
        DeviceCreationInfo mDeviceCreationInfo;
        DeviceCapabilities mCapabilities;
        bool mContextCreated;
        bool mDeviceLost;
    };

} // namespace Vulkyrie
