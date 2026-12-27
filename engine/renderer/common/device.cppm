module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.common.device;

import std;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.pipeline_cache;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.renderer.shaders.shader_compiler;
import vulkyrie.core.types;
import vulkyrie.rhi.capabilities;

export namespace Vulkyrie {

    /** @brief The GPU, and everything that lives as long as it does: deleted objects, transient resources, shaders and pipelines.
     * @tparam B The graphics API to use. */
    template <RendererBackend B> class Device {
    public:
        /** @brief Stores the settings and reserves memory. Nothing reaches the GPU before the context's `Initialize`.
         * @param info The settings. The window must outlive the device. */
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

        /** @brief Waits for the GPU to finish, then destroys everything. */
        ~Device() {
            if (nullptr != mContext && mContext->ContextCreated()) {
                mContext->WaitIdle();
            }
        }

        /** @brief Returns the backend's context, which creates and destroys GPU objects. */
        [[nodiscard]] VE_INLINE typename B::Context &Context() noexcept {
            return *mContext;
        };

        /** @brief Returns the backend's context, for queries only. */
        [[nodiscard]] VE_INLINE const typename B::Context &Context() const noexcept {
            return *mContext;
        };

        /** @brief Returns the queue that draws and presents. */
        [[nodiscard]] VE_INLINE typename B::Queue &GraphicsQueue() noexcept {
            return mContext->GraphicsQueue();
        }

        /** @brief Returns the queue for copies. It may use the same GPU queue as the others. */
        [[nodiscard]] VE_INLINE typename B::Queue &TransferQueue() noexcept {
            return mContext->TransferQueue();
        }

        /** @brief Returns the queue for compute work. It may use the same GPU queue as the others. */
        [[nodiscard]] VE_INLINE typename B::Queue &ComputeQueue() noexcept {
            return mContext->ComputeQueue();
        }

        /** @brief Returns the shaders created so far. */
        [[nodiscard]] VE_INLINE ShaderModuleCache<B> &Shaders() noexcept {
            return *mShaders;
        }

        /** @brief Returns the pipelines created so far. */
        [[nodiscard]] VE_INLINE PipelineCache<B> &Pipelines() noexcept {
            return *mPipelines;
        }

        /** @brief Returns the pool that lends out images and buffers for one frame at a time. */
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

        /** @brief Returns the registry, for looking up what is already registered. */
        [[nodiscard]] VE_INLINE const TransientRegistry<B> &GetTransientRegistry() const noexcept {
            return *mRegistry;
        }

        /** @brief Returns the queue that frees deleted objects once the GPU has finished with them. */
        [[nodiscard]] VE_INLINE DeletionQueue<B> &GetDeletionQueue() noexcept {
            return *mDeletionQueue;
        }

        /** @brief Returns what the selected GPU supports. */
        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const noexcept {
            return mContext->QueryCapabilities();
        }

        /** @brief Blocks until the GPU has finished all its work. Only call it from the thread that created the queues. */
        VE_INLINE void WaitIdle() const {
            mContext->WaitIdle();
        }

        /** @brief Returns whether rendering must stop, for good. */
        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept {
            return mContext->DeviceLost();
        }

        /** @brief Returns whether the context is initialised. */
        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept {
            return mContext->ContextCreated();
        }

    private:
        // Destroyed from the bottom up: the caches and the pool hand their objects to the deletion queue, which frees them through the
        // context.
        /** @brief What `Shaders` compiles with. */
        ShaderCompiler mShaderCompiler;

        /** @brief The backend's context. */
        Scope<typename B::Context> mContext;

        /** @brief What `GetDeletionQueue` returns. */
        Scope<DeletionQueue<B>> mDeletionQueue;

        /** @brief What `GetTransientRegistry` returns. */
        Scope<TransientRegistry<B>> mRegistry;

        /** @brief What `Transients` returns. */
        Scope<TransientPool<B>> mTransients;

        /** @brief What `Shaders` returns. */
        Scope<ShaderModuleCache<B>> mShaders;

        /** @brief What `Pipelines` returns. */
        Scope<PipelineCache<B>> mPipelines;
    };

} // namespace Vulkyrie
