module;

#include "vulkyrie_macros.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <unordered_map>
#include <vector>

export module vulkyrie.renderer.common.pipeline_cache;

import vulkyrie.renderer.backend_concepts;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.renderer.rhi.pipeline_types;
import vulkyrie.renderer.rhi.resource_types;

export namespace Vulkyrie {

    template <RendererBackend B> class PipelineCache {
    public:
        explicit PipelineCache(B::Context &context, ShaderModuleCache<B> &shaderCache, DeletionQueue<B> &deletionQueue) noexcept
            : mContext(context)
            , mShaderCache(shaderCache)
            , mDeletionQueue(deletionQueue) {
        }

        VE_DELETE_MOVE_AND_COPY(PipelineCache);

        ~PipelineCache() {
            for (auto &[hash, pipeline] : mPipelines) {
                mDeletionQueue.Push(pipeline);
            }
        }

        [[nodiscard]] VE_INLINE B::Pipeline Get(const GraphicsPipelineDescriptor &descriptor) {
            const u64 hash = HashDescriptor(descriptor);

            if (auto it = mPipelines.find(hash); it != mPipelines.end()) {
                return it->second;
            }

            auto pipeline = mContext.CreateGraphicsPipeline(descriptor);
            mPipelines.emplace(hash, pipeline);

            return pipeline;
        }

        [[nodiscard]] VE_INLINE B::Pipeline Get(const ComputePipelineDescriptor &descriptor) {
            const u64 hash = HashDescriptor(descriptor);

            if (auto it = mPipelines.find(hash); it != mPipelines.end()) {
                return it->second;
            }

            auto pipeline = mContext.CreateComputePipeline(descriptor);
            mPipelines.emplace(hash, pipeline);

            return pipeline;
        }

        void PreCompile(std::span<const GraphicsPipelineDescriptor> descriptors);

        [[nodiscard]] bool LoadFromDisk(const std::filesystem::path path);
        [[nodiscard]] bool SaveToDisk(const std::filesystem::path path) const;

        [[nodiscard]] size_t Size() const noexcept;

    private:
        typename B::Context &mContext;
        ShaderModuleCache<B> &mShaderCache;
        DeletionQueue<B> &mDeletionQueue;
        std::unordered_map<u64, typename B::Pipeline> mPipelines;
        std::unordered_map<u64, std::vector<u64>> mShaderToPipelines;
    };

} // namespace Vulkyrie
