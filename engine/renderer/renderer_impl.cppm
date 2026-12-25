module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.renderer_impl;

import std;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.allocators.arena_allocator;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.rhi_types;

export namespace Vulkyrie {

    template <RendererBackend B> class RendererImpl final : public Renderer {
    public:
        explicit RendererImpl(const DeviceCreationInfo &info)
            : mDevice(info)
            , mFrameGraph(mDevice)
            , mFrames(makeFrames(mDevice.Context(), info, std::make_index_sequence<B::kFramesInFlight>{})) {
        }

        VE_DELETE_MOVE_AND_COPY(RendererImpl);

        ~RendererImpl() override {
            if (mDevice.ContextCreated()) {
                mDevice.WaitIdle();
            }
        }

        [[nodiscard]] StatusCode InitializeContext() override {
            VE_RETURN_ON_FAILURE(mDevice.Context().Initialize());

            // const auto maybeSwapchain = B::Swapchain::Create();

            for (usize i = 0; i < mFrames.size(); ++i) {
                VE_RETURN_ON_FAILURE(mFrames[i].Initialize());
            }

            return StatusCode::Successful;
        }

        [[nodiscard]] VE_INLINE GraphicsAPI BackendType() const noexcept override {
            return B::kType;
        }

        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const override {
            return mDevice.QueryCapabilities();
        }

        bool OnFrameBufferResized(Extent2D extents) override {
            if (mSwapchain.has_value()) {
                typename B::Swapchain &swapchain = *mSwapchain;

                return StatusCode::Successful == swapchain.Recreate(extents, swapchain.VSync());
            }

            return false;
        }

        FrameResult Render() override {
            const u32 currentSlot = mStats.FrameIndex % B::kFramesInFlight;

            mDevice.Context().GraphicsQueue().WaitValue(mStats.FrameIndex + 1);
            mDevice.GetDeletionQueue().BeginSlot(currentSlot);

            mDevice.Transients().ResetFrame();
            mFrameGraph.Reset();

            auto &frame = mFrames[currentSlot];
            frame.BeginFrame(mStats.FrameIndex);

            mFrameGraph.Compile();
            mFrameGraph.Execute(frame);

            mDevice.Context().test(frame.AcquireCommandList(0, QueueType::Graphics));

            ++mStats.FrameIndex;

            return FrameResult::Rendered;
        }

        VE_INLINE void WaitIdle() override {
            mDevice.WaitIdle();
        }

        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept override {
            return mDevice.DeviceLost();
        }

        [[nodiscard]] VE_INLINE const RendererStatistics &GetStatistics() const noexcept override {
            return mStats;
        }

        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept override {
            return mDevice.ContextCreated();
        }

    private:
        /** @brief Constructs one `FrameContext` per frame in flight, each told which slot it owns.
         *
         * A `FrameContext` is not default-constructible - it cannot size its command lists without knowing the
         * worker count - so the array is built by expanding the pack directly into aggregate initialisation, where
         * each element is initialised in place from a prvalue rather than moved into position.
         * @param context The backend context the frames record against.
         * @param info Creation info; supplies the worker count.
         * @returns The per-frame contexts, indexed by slot. */
        template <size_t... TSlots>
        [[nodiscard]] static std::array<FrameContext<B>, sizeof...(TSlots)>
        makeFrames(typename B::Context &context, const DeviceCreationInfo &info, std::index_sequence<TSlots...>) {
            return std::array<FrameContext<B>, sizeof...(TSlots)>{ FrameContext<B>{ context, static_cast<u32>(TSlots), info.WorkerCount, 0 }... };
        }

        Device<B> mDevice;
        std::optional<typename B::Swapchain> mSwapchain;
        B::Image mDepthImage;
        RendererStatistics mStats;
        FrameGraph<B> mFrameGraph;
        std::array<FrameContext<B>, B::kFramesInFlight> mFrames;
    };

} // namespace Vulkyrie
