module;

#include "vulkyrie_macros.h"

#include <memory>

export module vulkyrie.renderer.common.device;

import vulkyrie.renderer.backend_concepts;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.pipeline_cache;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.rhi.rhi_types;
import vulkyrie.renderer.shaders.shader_compiler;
import vulkyrie.types;
import vulkyrie.renderer.rhi.capabilities;

export namespace Vulkyrie {

    template <RendererBackend B> class Device {
    public:
        explicit Device(const DeviceCreationInfo &info)
            : mShaderCompiler()
            , mContext(CreateScope<typename B::Context>(info))
            , mDeletionQueue(CreateScope<DeletionQueue<B>>(*mContext, info))
            , mRegistry(CreateScope<TransientRegistry<B>>(*mContext, info.MaxTextures, info.MaxBuffers))
            , mTransients(CreateScope<TransientPool<B>>(*mContext, *mRegistry, *mDeletionQueue, info.MaxTransientTextures, info.MaxTransientBuffers))
            , mShaders(CreateScope<ShaderModuleCache<B>>(*mContext, mShaderCompiler, *mDeletionQueue))
            , mPipelines(CreateScope<PipelineCache<B>>(*mContext, *mShaders, *mDeletionQueue)) {
        }

        VE_DELETE_MOVE_AND_COPY(Device);

        ~Device() {
            if (nullptr != mContext && mContext->ContextCreated()) {
                mContext->WaitIdle();
            }
        }

        [[nodiscard]] VE_INLINE typename B::Context &Context() noexcept {
            return *mContext;
        };

        [[nodiscard]] VE_INLINE const typename B::Context &Context() const noexcept {
            return *mContext;
        };

        [[nodiscard]] VE_INLINE typename B::Queue &GraphicsQueue() noexcept {
            return mContext->GraphicsQueue();
        }

        [[nodiscard]] VE_INLINE typename B::Queue &TransferQueue() noexcept {
            return mContext->TransferQueue();
        }

        [[nodiscard]] VE_INLINE typename B::Queue &ComputeQueue() noexcept {
            return mContext->ComputeQueue();
        }

        [[nodiscard]] VE_INLINE auto &Heap() noexcept
            requires(B::kUsesBindlessHeap)
        {
            return mContext->GetHeap();
        }

        [[nodiscard]] VE_INLINE ShaderModuleCache<B> &Shaders() noexcept {
            return *mShaders;
        }

        [[nodiscard]] VE_INLINE PipelineCache<B> &Pipelines() noexcept {
            return *mPipelines;
        }

        [[nodiscard]] VE_INLINE TransientPool<B> &Transients() noexcept {
            return *mTransients;
        }

        /** @brief Returns the registry that turns a descriptor into an id.
         *
         * Register at setup, then declare transients by id: the id is what the frame graph, the aliasing plan and
         * the transient pool all key on, and every one of those is an array index. */
        [[nodiscard]] VE_INLINE TransientRegistry<B> &GetTransientRegistry() noexcept {
            return *mRegistry;
        }

        [[nodiscard]] VE_INLINE const TransientRegistry<B> &GetTransientRegistry() const noexcept {
            return *mRegistry;
        }

        [[nodiscard]] VE_INLINE DeletionQueue<B> &GetDeletionQueue() noexcept {
            return *mDeletionQueue;
        }

        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const noexcept {
            return mContext->QueryCapabilities();
        }

        VE_INLINE void WaitIdle() const {
            mContext->WaitIdle();
        }

        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept {
            return mContext->DeviceLost();
        }

        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept {
            return mContext->ContextCreated();
        }

    private:
        ShaderCompiler mShaderCompiler;
        Scope<typename B::Context> mContext;
        Scope<DeletionQueue<B>> mDeletionQueue;
        Scope<TransientRegistry<B>> mRegistry;
        Scope<TransientPool<B>> mTransients;
        Scope<ShaderModuleCache<B>> mShaders;
        Scope<PipelineCache<B>> mPipelines;
    };

} // namespace Vulkyrie
