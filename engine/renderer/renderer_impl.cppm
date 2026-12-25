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
import vulkyrie.rhi.formats;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.resource_types;

export namespace Vulkyrie {

    template <RendererBackend B> class RendererImpl final : public Renderer {
    public:
        explicit RendererImpl(const DeviceCreationInfo &info)
            : mDeviceCreationInfo(info)
            , mDevice(info)
            , mFrameGraph(mDevice)
            , mFrames(makeFrames(mDevice.Context(), info, std::make_index_sequence<B::kFramesInFlight>{})) {
        }

        VE_DELETE_MOVE_AND_COPY(RendererImpl);

        ~RendererImpl() override {
            if (mDevice.ContextCreated()) {
                mDevice.WaitIdle();

                mDevice.Context().DestroyImage(mDepthImage);
            }
        }

        [[nodiscard]] StatusCode InitializeContext() override {
            VE_RETURN_ON_FAILURE(mDevice.Context().Initialize());

            if (nullptr != mDeviceCreationInfo.WindowHandle.NativeWindow) {
                auto swapchain = B::Swapchain::Create(&mDevice.Context(), mDeviceCreationInfo.FramebufferSize, mDeviceCreationInfo.EnableVSync);

                if (!swapchain.has_value()) {
                    return swapchain.error();
                }

                mSwapchain = std::move(*swapchain);

                const Extent2D extents = mSwapchain->GetExtents();

                // A hidden window has no size yet, so `Render` keeps trying until it does.
                if (0 == extents.Width || 0 == extents.Height) {
                    mSwapchainDirty = true;
                } else {
                    VE_RETURN_ON_FAILURE(createDepthImage());
                }
            }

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

        void OnFrameBufferResized(Extent2D extents) noexcept override {
            mDeviceCreationInfo.FramebufferSize = extents;
            mSwapchainDirty = true;
        }

        void SetVSync(bool enable) noexcept override {
            mDeviceCreationInfo.EnableVSync = enable;
            mSwapchainDirty = true;
        }

        FrameResult Render() override {
            // If the device is lost, we can't do anything,
            // so let the application know immediately.
            if (mDevice.DeviceLost()) {
                return FrameResult::DeviceLost;
            }

            // If the swapchain needed updating and it failed,
            // check if the device was lost or if we need to just skip the frame.
            if (!updateSwapchain()) {
                return mDevice.DeviceLost() ? FrameResult::DeviceLost : FrameResult::Skipped;
            }

            const u32 slot = mStats.FrameIndex % B::kFramesInFlight;
            auto &queue = mDevice.GraphicsQueue();
            queue.WaitValue(mSlotTarget[slot]);

            // Try and acquire the swapchain image:
            // stays empty without a window,
            // and `Submit` skips its null semaphores.
            typename B::Swapchain::AcquiredImage image{};

            if (mSwapchain.has_value()) {
                image = mSwapchain->Acquire();

                // This must be done before anything below,
                // so that a skipped frame changes nothing.
                if (!image.Valid()) {
                    mSwapchainDirty = true;

                    return mDevice.DeviceLost() ? FrameResult::DeviceLost : FrameResult::Skipped;
                }
            }

            mDevice.GetDeletionQueue().BeginSlot(slot);
            mDevice.Transients().ResetFrame();
            mFrameGraph.Reset();

            auto &frame = mFrames[slot];
            frame.BeginFrame(mStats.FrameIndex);

            mFrameGraph.Compile();
            mFrameGraph.Execute(frame);

            // TODO: This is temporary for testing purposes,
            // TODO: Will need to remove this once the renderer is more generic.
            if constexpr (GraphicsAPI::Vulkan == B::kType) {
                if (mSwapchain.has_value()) {
                    RecordTriangle(frame.AcquireCommandList(0, QueueType::Graphics), mDevice.Context(), image.Image, mDepthImage);
                }
            }

            frame.EndFrame();

            const std::array waits{ image.AcquireWait() };
            const std::array signals{ image.PresentSignal() };
            mSlotTarget[slot] = queue.Submit(frame.Lists(QueueType::Graphics), waits, signals);

            if (mSwapchain.has_value()) {
                if (!mSwapchain->Present(image) || image.SubOptimal) {
                    mSwapchainDirty = true;
                }
            }

            ++mStats.FrameIndex;

            return mDevice.DeviceLost() ? FrameResult::DeviceLost : FrameResult::Rendered;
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
        /** @brief What the renderer was created with. Its window, size and VSync setting create the swapchain. */
        DeviceCreationInfo mDeviceCreationInfo;

        Device<B> mDevice;

        /** @brief Empty without a window. Declared after `mDevice`, so that it is destroyed first. */
        std::optional<typename B::Swapchain> mSwapchain;

        /** @brief Always the size of the swapchain. Null without one. */
        typename B::Image mDepthImage{};

        RendererStatistics mStats;
        FrameGraph<B> mFrameGraph;
        std::array<FrameContext<B>, B::kFramesInFlight> mFrames;

        /** @brief What `Submit` returned for each slot's last frame. Reaching it means that the GPU has finished with the slot. 0 has
         * always been reached. */
        std::array<u64, B::kFramesInFlight> mSlotTarget{};

        /** @brief Whether the next frame must recreate the swapchain and the depth image. Stays set until both succeed. */
        bool mSwapchainDirty{ false };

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

        /** @brief Replaces the depth image with one the size of the swapchain. The GPU must be finished with the old one.
         * @returns `Successful`, or why it couldn't be created, which leaves no depth image. */
        [[nodiscard]] StatusCode createDepthImage() {
            mDevice.Context().DestroyImage(mDepthImage);
            mDepthImage = {};

            const auto image = mDevice.Context().CreateImage(TextureDescriptor{
                .Extents = Extent3D{ mSwapchain->GetExtents(), 1 },
                .Format = Format::D32Float,
                .Usage = TextureUsage::DepthStencil,
            });

            if (!image.has_value()) {
                return image.error();
            }

            mDepthImage = *image;

            return StatusCode::Successful;
        }

        /** @brief Recreates the swapchain and the depth image if the swapchain is dirty.
         * @returns False if this frame can't be drawn, because the window is hidden or something failed. True otherwise, also without a
         * window. */
        [[nodiscard]] bool updateSwapchain() {
            // If the swapchain does not exist or is not dirty, we don't need to do anything.
            if (!mSwapchain.has_value() || !mSwapchainDirty) {
                return true;
            }

            // Else, let's try to re-create the swapchain.
            if (StatusCode::Successful != mSwapchain->Recreate(mDeviceCreationInfo.FramebufferSize, mDeviceCreationInfo.EnableVSync)) {
                return false;
            }

            // Let's try to re-create the depth image as well.
            if (StatusCode::Successful != createDepthImage()) {
                return false;
            }

            // Reset the dirty status of the swapchain.
            mSwapchainDirty = false;

            // Indicate swapchain was updated successfully.
            return true;
        }
    };

} // namespace Vulkyrie
