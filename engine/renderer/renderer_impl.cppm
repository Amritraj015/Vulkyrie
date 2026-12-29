module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.renderer_impl;

import std;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.allocators.arena_allocator;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.shaders.shader_library;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.captured_image;
import vulkyrie.renderer.renderer_statistics;
import vulkyrie.rhi.resource_types;

export namespace Vulkyrie {

    /** @brief The frame loop, for any graphics API.
     *
     * Draws into the window's swapchain, or into an image of its own if `DeviceCreationInfo::Headless` is set.
     * @tparam B The graphics API to draw with. */
    template <RendererBackend B> class RendererImpl final : public Renderer {
    public:
        /** @brief Stores the settings. Nothing reaches the GPU before `InitializeContext`.
         * @param info The settings. The window must outlive the renderer. */
        explicit RendererImpl(const DeviceCreationInfo &info)
            : mDeviceCreationInfo(info)
            , mDevice(info)
            , mFrameGraph(mDevice)
            , mFrames(makeFrames(mDevice.Context(), info, std::make_index_sequence<B::kFramesInFlight>{})) {
        }

        VE_DELETE_MOVE_AND_COPY(RendererImpl);

        /** @brief Waits for the GPU to finish, then destroys everything. */
        ~RendererImpl() override {
            if (mDevice.ContextCreated()) {
                mDevice.WaitIdle();

                mDevice.Context().DestroyImage(mColorImage);
                mDevice.Context().DestroyImage(mDepthImage);
            }
        }

        /** @brief Selects a GPU, loads the shaders, then creates the swapchain, the images to draw into and the triangle's pipeline.
         * @returns `Successful`, or the status code of the first step that failed. */
        [[nodiscard]] StatusCode InitializeContext() override {
            // Initialize the renderer device.
            VE_RETURN_ON_FAILURE(mDevice.Context().Initialize());

            // Try to load engine shaders if available.
            if (const std::filesystem::path &shaders = mDeviceCreationInfo.Directories.Shaders; !shaders.empty()) {
                if (const StatusCode status = mDevice.GetShaderLibrary().Load(shaders); StatusCode::Successful != status) {
                    VFATAL("Failed to load the shaders in '{}'. The application cannot start.", shaders.string());
                    return status;
                }
            }

            if (mDeviceCreationInfo.Headless) {
                // In headless mode, use the provided image extents for creating the color and depth images.
                const Extent2D extents = mDeviceCreationInfo.FramebufferSize;

                VE_RETURN_ON_FAILURE(createDepthImage(extents));
                VE_RETURN_ON_FAILURE(createColorImage(extents));
                VE_RETURN_ON_FAILURE(createTrianglePipeline());
            } else {
                auto swapchain = B::Swapchain::Create(&mDevice.Context(), mDeviceCreationInfo.FramebufferSize, mDeviceCreationInfo.EnableVSync);

                if (!swapchain.has_value()) {
                    return swapchain.error();
                }

                mSwapchain = std::move(*swapchain);

                // In present mode, use the swapchain extents to create the depth image.
                const Extent2D extents = mSwapchain->GetExtents();

                // A hidden window has no size yet, so `Render` keeps trying until it does.
                if (0 == extents.Width || 0 == extents.Height) {
                    mSwapchainDirty = true;
                } else {
                    VE_RETURN_ON_FAILURE(createDepthImage(extents));
                    VE_RETURN_ON_FAILURE(createTrianglePipeline());
                }
            }

            for (usize i = 0; i < mFrames.size(); ++i) {
                VE_RETURN_ON_FAILURE(mFrames[i].Initialize());
            }

            return StatusCode::Successful;
        }

        /** @brief Returns the graphics API of the backend. */
        [[nodiscard]] VE_INLINE GraphicsAPI BackendType() const noexcept override {
            return B::kType;
        }

        /** @brief Returns what the selected GPU supports. */
        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const override {
            return mDevice.QueryCapabilities();
        }

        /** @brief Makes the next frame recreate the swapchain. Does nothing if headless: that image keeps its size.
         * @param extents The size in pixels. 0x0 while the window is hidden. */
        void OnFrameBufferResized(Extent2D extents) noexcept override {
            mDeviceCreationInfo.FramebufferSize = extents;
            mSwapchainDirty = true;
        }

        /** @brief Makes the next frame recreate the swapchain. Does nothing if headless.
         * @param enable True to wait for the display's refresh when presenting. */
        void SetVSync(bool enable) noexcept override {
            mDeviceCreationInfo.EnableVSync = enable;
            mSwapchainDirty = true;
        }

        /** @brief Draws one frame, and presents it if there is a window.
         * @returns What happened to the frame. A skipped frame changes nothing. */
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
            // stays empty if headless,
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

            mDevice.Pipelines().SetRecording(true);
            mFrameGraph.Execute(frame);

            // TODO: This is temporary for testing purposes,
            // TODO: Will need to remove this once the renderer is more generic.
            if constexpr (GraphicsAPI::Vulkan == B::kType) {
                RecordTriangle(!mDeviceCreationInfo.Headless,
                               frame.AcquireCommandList(0, QueueType::Graphics),
                               mTrianglePipeline,
                               mDeviceCreationInfo.Headless ? mColorImage : image.Image,
                               mDepthImage);
            }

            frame.EndFrame();
            mDevice.Pipelines().SetRecording(false);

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

        /** @brief Blocks until the GPU has finished all its work. */
        VE_INLINE void WaitIdle() override {
            mDevice.WaitIdle();
        }

        /** @brief Returns whether rendering has stopped for good. */
        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept override {
            return mDevice.DeviceLost();
        }

        /** @brief Returns the frame count and what the last frame cost. */
        [[nodiscard]] VE_INLINE const RendererStatistics &GetStatistics() const noexcept override {
            return mStats;
        }

        /** @brief Returns whether the GPU is ready to use. */
        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept override {
            return mDevice.ContextCreated();
        }

        // TODO: Temporary: only for testing.
        /** @brief Copies the last frame to the CPU, and waits for it. Only call it if headless, after at least one `Render`: before that,
         * the image holds nothing and isn't ready to be copied.
         * @returns The picture, or why it couldn't be copied. Always fails with a window. */
        [[nodiscard]] std::expected<CapturedImage, StatusCode> ReadbackColorImage() {
            return mDevice.Context().ReadbackImage(mColorImage);
        }

    private:
        /** @brief What the renderer was created with. Its window, size and VSync setting create the swapchain. */
        DeviceCreationInfo mDeviceCreationInfo;

        /** @brief The GPU, and what lives as long as it does. */
        Device<B> mDevice;

        /** @brief Empty if headless. Declared after `mDevice`, so that it is destroyed first. */
        std::optional<typename B::Swapchain> mSwapchain;

        /** @brief Always the size of the image being drawn into. Null while the window has been hidden since startup. */
        typename B::Image mDepthImage{};

        /** @brief What a headless renderer draws into, every frame. Null with a window. */
        typename B::Image mColorImage{};

        /** @brief What `GetStatistics` returns. */
        RendererStatistics mStats;

        /** @brief Rebuilt every frame. Has no passes yet. */
        FrameGraph<B> mFrameGraph;

        /** @brief The command lists of each frame in flight, indexed by slot. */
        std::array<FrameContext<B>, B::kFramesInFlight> mFrames;

        /** @brief What `Submit` returned for each slot's last frame. Reaching it means that the GPU has finished with the slot. 0 has
         * always been reached. */
        std::array<u64, B::kFramesInFlight> mSlotTarget{};

        /** @brief Whether the next frame must recreate the swapchain and what depends on it. Stays set until all of that succeeds. */
        bool mSwapchainDirty{ false };

        // TODO: Remove this after testing triangle view.
        /** @brief Draws the triangle. The pipeline cache owns it. Null while the window has been hidden since startup. */
        typename B::Pipeline mTrianglePipeline{};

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

        /** @brief Replaces the depth image. The GPU must be finished with the old one.
         * @param extents The size in pixels.
         * @returns `Successful`, or why it couldn't be created, which leaves no depth image. */
        [[nodiscard]] StatusCode createDepthImage(Extent2D extents) {
            mDevice.Context().DestroyImage(mDepthImage);
            mDepthImage = {};

            const auto image = mDevice.Context().CreateImage("DepthImage",
                                                             TextureDescriptor{
                                                                 .Extents = Extent3D{ extents, 1 },
                                                                 .Format = Format::D32Float,
                                                                 .Usage = TextureUsage::DepthStencil,
                                                             });

            if (!image.has_value()) {
                return image.error();
            }

            mDepthImage = *image;

            return StatusCode::Successful;
        }

        /** @brief Replaces the color image. The GPU must be finished with the old one.
         * @param extents The size in pixels.
         * @returns `Successful`, or why it couldn't be created, which leaves no color image. */
        [[nodiscard]] StatusCode createColorImage(Extent2D extents) {
            mDevice.Context().DestroyImage(mColorImage);
            mColorImage = {};

            const auto image = mDevice.Context().CreateImage("ColorImage",
                                                             TextureDescriptor{
                                                                 .Extents = Extent3D{ extents, 1 },
                                                                 .Format = Format::BGRA8Unorm,
                                                                 .Usage = TextureUsage::RenderTarget | TextureUsage::CopySrc,
                                                             });

            if (!image.has_value()) {
                return image.error();
            }

            mColorImage = *image;

            return StatusCode::Successful;
        }

        /** @brief Recreates the swapchain, the depth image and, for a new format, the triangle's pipeline, if the swapchain is dirty.
         * @returns False if this frame can't be drawn, because the window is hidden or something failed. True otherwise, also if
         * headless. */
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
            if (StatusCode::Successful != createDepthImage(mSwapchain->GetExtents())) {
                return false;
            }

            // The new images can have another format, which the pipeline must match.
            if (StatusCode::Successful != createTrianglePipeline()) {
                return false;
            }

            // Reset the dirty status of the swapchain.
            mSwapchainDirty = false;

            // Indicate swapchain was updated successfully.
            return true;
        }

        // TODO: Remove this after the triangle test
        /** @brief Gets the triangle's pipeline for the format being drawn into, building it if it's new. Does nothing unless the backend
         * is Vulkan.
         * @returns `Successful`, `ShaderNotFound` if the triangle's shaders aren't loaded, or why the pipeline couldn't be built. */
        [[nodiscard]] StatusCode createTrianglePipeline() {
            if constexpr (GraphicsAPI::Vulkan == B::kType) {
                const ShaderEntry *vertex = mDevice.GetShaderLibrary().Find("triangle.vertexMain");
                const ShaderEntry *fragment = mDevice.GetShaderLibrary().Find("triangle.fragmentMain");

                if (nullptr == vertex || nullptr == fragment) {
                    VFATAL("The triangle's shaders are not in '{}'.", mDeviceCreationInfo.Directories.Shaders.string());
                    return StatusCode::ShaderNotFound;
                }

                const GraphicsPipelineDescriptor descriptor{
                    .VertexShader = vertex->Key,
                    .FragmentShader = fragment->Key,
                    .DepthStencil = { .DepthTest = true, .DepthWrite = true },
                    .RenderTargetLayout = {
                        .ColorFormats = { mSwapchain.has_value() ? mSwapchain->ImageFormat() : Format::BGRA8Unorm },
                        .ColorCount = 1,
                        .DepthFormat = Format::D32Float,
                        .Samples = SampleCount::X1,
                    },
                };

                const auto pipeline = mDevice.Pipelines().Get("TrianglePipeline", descriptor);

                if (!pipeline.has_value()) {
                    return pipeline.error();
                }

                mTrianglePipeline = *pipeline;
            }

            return StatusCode::Successful;
        }
    };

} // namespace Vulkyrie
