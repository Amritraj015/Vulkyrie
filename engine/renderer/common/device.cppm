module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.common.device;

import std;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.pass_timer;
import vulkyrie.renderer.common.pipeline_cache;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.shaders.shader_library;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.core.types;
import vulkyrie.rhi.capabilities;

export namespace Vulkyrie {

    /** @brief The GPU and everything that exists as long as it does, such as deleted objects, transient resources,
     * shaders and pipelines.
     * @tparam B The graphics API to use. */
    template <RendererBackend B> class Device {
    public:
        /** @brief Stores the settings and reserves memory. The GPU isn't used before the context's `Initialize`.
         * @param info The settings. The window must outlive the device. */
        explicit Device(const DeviceCreationInfo &info)
            : mShaderLibrary()
            , pContext(CreateScope<typename B::Context>(info))
            , pDeletionQueue(CreateScope<DeletionQueue<B>>(*pContext, info))
            , pRegistry(CreateScope<TransientRegistry<B>>(*pContext, info.MaxTransientTextures, info.MaxTransientBuffers))
            , pTransients(CreateScope<TransientPool<B>>(*pContext, *pRegistry, *pDeletionQueue, info.MaxTransientTextures, info.MaxTransientBuffers))
            , pShaders(CreateScope<ShaderModuleCache<B>>(*pContext, mShaderLibrary, *pDeletionQueue))
            , pPipelines(CreateScope<PipelineCache<B>>(*pContext, *pShaders, *pDeletionQueue)) {
        }

        VE_DELETE_MOVE_AND_COPY(Device);

        /** @brief Waits for the GPU to finish, then destroys everything. */
        ~Device() {
            if (nullptr != pContext && pContext->ContextCreated()) {
                pContext->WaitIdle();
            }
        }

        /** @brief Returns the compiled shaders. */
        [[nodiscard]] VE_INLINE ShaderLibrary &GetShaderLibrary() noexcept {
            return mShaderLibrary;
        }

        /** @brief Returns the backend's context, which creates and destroys GPU objects. */
        [[nodiscard]] VE_INLINE typename B::Context &Context() noexcept {
            return *pContext;
        };

        /** @brief Returns the backend's context for read-only access. */
        [[nodiscard]] VE_INLINE const typename B::Context &Context() const noexcept {
            return *pContext;
        };

        /** @brief Returns the queue for drawing and presenting. */
        [[nodiscard]] VE_INLINE typename B::Queue &GraphicsQueue() noexcept {
            return pContext->GraphicsQueue();
        }

        /** @brief Returns the queue for copies. It may be the same GPU queue as the others. */
        [[nodiscard]] VE_INLINE typename B::Queue &TransferQueue() noexcept {
            return pContext->TransferQueue();
        }

        /** @brief Returns the queue for compute work. It may be the same GPU queue as the others. */
        [[nodiscard]] VE_INLINE typename B::Queue &ComputeQueue() noexcept {
            return pContext->ComputeQueue();
        }

        /** @brief Returns the cache of shader modules. */
        [[nodiscard]] VE_INLINE ShaderModuleCache<B> &Shaders() noexcept {
            return *pShaders;
        }

        /** @brief Returns the cache of pipelines. */
        [[nodiscard]] VE_INLINE PipelineCache<B> &Pipelines() noexcept {
            return *pPipelines;
        }

        /** @brief Returns the pool that provides images and buffers for a single frame. */
        [[nodiscard]] VE_INLINE TransientPool<B> &Transients() noexcept {
            return *pTransients;
        }

#if VE_PROFILING
        /** @brief Returns the timer that measures how long each pass takes. */
        [[nodiscard]] VE_INLINE PassTimer<B> &GetPassTimer() noexcept {
            return mPassTimer;
        }
#endif

        /** @brief Returns the registry that assigns an id to each descriptor.
         *
         * Register the descriptors during setup, and declare transient resources with the ids. The frame graph, the
         * aliasing plan and the transient pool then find everything with a simple array index. */
        [[nodiscard]] VE_INLINE TransientRegistry<B> &GetTransientRegistry() noexcept {
            return *pRegistry;
        }

        /** @brief Returns the registry for read-only access. */
        [[nodiscard]] VE_INLINE const TransientRegistry<B> &GetTransientRegistry() const noexcept {
            return *pRegistry;
        }

        /** @brief Returns the queue that destroys deleted objects once the GPU has finished with them. */
        [[nodiscard]] VE_INLINE DeletionQueue<B> &GetDeletionQueue() noexcept {
            return *pDeletionQueue;
        }

        /** @brief Returns what the selected GPU supports. */
        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const noexcept {
            return pContext->QueryCapabilities();
        }

        /** @brief Blocks until the GPU has finished all its work. Only the thread that created the queues may call it.
         */
        VE_INLINE void WaitIdle() const {
            pContext->WaitIdle();
        }

        /** @brief Returns whether the device was lost. If so, rendering must stop for good. */
        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept {
            return pContext->DeviceLost();
        }

        /** @brief Returns whether the context is initialized. */
        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept {
            return pContext->ContextCreated();
        }

    private:
        // These members are destroyed from the bottom up. The caches and the pool pass their objects to the deletion
        // queue, which destroys them through the context.
        /** @brief The compiled shaders. They must be declared before `pShaders`, because its modules point to the names
         * of their entry points. */
        ShaderLibrary mShaderLibrary;

        /** @brief The backend's context. */
        Scope<typename B::Context> pContext;

#if VE_PROFILING
        /** @brief Returned by `GetPassTimer`. */
        PassTimer<B> mPassTimer{ *pContext };
#endif

        /** @brief Returned by `GetDeletionQueue`. */
        Scope<DeletionQueue<B>> pDeletionQueue;

        /** @brief Returned by `GetTransientRegistry`. */
        Scope<TransientRegistry<B>> pRegistry;

        /** @brief Returned by `Transients`. */
        Scope<TransientPool<B>> pTransients;

        /** @brief Returned by `Shaders`. */
        Scope<ShaderModuleCache<B>> pShaders;

        /** @brief Returned by `Pipelines`. */
        Scope<PipelineCache<B>> pPipelines;
    };

} // namespace Vulkyrie
