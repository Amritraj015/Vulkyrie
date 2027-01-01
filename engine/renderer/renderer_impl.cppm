module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.renderer_impl;

import std;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.renderer.frame_graph.resources.frame_graph_texture;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.allocators.arena_allocator;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.pass_timer;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.shaders.shader_library;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.captured_image;
import vulkyrie.renderer.renderer_statistics;
import vulkyrie.rhi.resource_types;

// This module is private. Nothing in it is exported.
export import :internal.passes.triangle_pass;

export namespace Vulkyrie {

    /** @brief The renderer for any graphics API. It contains the frame loop.
     *
     * It draws into the window's swapchain, or into its own image if `DeviceCreationInfo::Headless` is set.
     * @tparam B The graphics API to draw with. */
    template <RendererBackend B> class RendererImpl final : public Renderer {
    public:
        /** @brief Stores the settings. The GPU isn't used before `InitializeContext`.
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
            }
        }

        /** @brief Selects a GPU and loads the shaders. Then it creates the swapchain or the headless image, and the
         * triangle's pipeline.
         * @returns `Successful`, or the status code of the first step that failed. */
        [[nodiscard]] StatusCode InitializeContext() override {
            // Initialize the renderer device.
            VE_RETURN_ON_FAILURE(mDevice.Context().Initialize());

            // Load the engine's shaders if they are available.
            if (const std::filesystem::path &shaders = mDeviceCreationInfo.Directories.Shaders; !shaders.empty()) {
                if (const StatusCode status = mDevice.GetShaderLibrary().Load(shaders); StatusCode::Successful != status) {
                    VFATAL("Failed to load the shaders in '{}'. The application cannot start.", shaders.string());
                    return status;
                }
            }

            if (mDeviceCreationInfo.Headless) {
                const Extent2D extents = mDeviceCreationInfo.FramebufferSize;

                registerDepthTexture(extents);
                VE_RETURN_ON_FAILURE(createColorImage(extents));
                VE_RETURN_ON_FAILURE(createTrianglePipeline());
            } else {
                auto swapchain = B::Swapchain::Create(&mDevice.Context(), mDeviceCreationInfo.FramebufferSize, mDeviceCreationInfo.EnableVSync);

                if (!swapchain.has_value()) {
                    return swapchain.error();
                }

                mSwapchain = std::move(*swapchain);

                const Extent2D extents = mSwapchain->GetExtents();

                // A hidden window has no size, so `Render` keeps trying until it has one.
                if (0 == extents.Width || 0 == extents.Height) {
                    mSwapchainDirty = true;
                } else {
                    registerDepthTexture(extents);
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

        /** @brief Recreates the swapchain in the next frame. It does nothing if the renderer is headless, because the
         * headless image keeps its size.
         * @param extents The size in pixels. It is 0x0 while the window is hidden. */
        void OnFrameBufferResized(Extent2D extents) noexcept override {
            mDeviceCreationInfo.FramebufferSize = extents;
            mSwapchainDirty = true;
        }

        /** @brief Recreates the swapchain in the next frame. It does nothing if the renderer is headless.
         * @param enable True to wait for the refresh of the display when presenting. */
        void SetVSync(bool enable) noexcept override {
            mDeviceCreationInfo.EnableVSync = enable;
            mSwapchainDirty = true;
        }

        /** @brief Draws one frame, and presents it if there is a window.
         * @returns The result of the frame. A skipped frame usually changes nothing. There is one exception: if the GPU
         * memory ran out or the frame graph has a mistake, the frame is submitted, presented and counted without its
         * passes. The contents of the window are then undefined until the next frame. */
        FrameResult Render() override {
            VE_PROFILE_SCOPE("Renderer");

            // Nothing can be drawn if the device is lost, so tell the application immediately.
            if (mDevice.DeviceLost()) {
                return FrameResult::DeviceLost;
            }

            // If the swapchain had to be recreated and that failed, either the device was lost or this frame must be
            // skipped.
            if (!updateSwapchain()) {
                return mDevice.DeviceLost() ? FrameResult::DeviceLost : FrameResult::Skipped;
            }

            const u32 slot = mStats.FrameIndex % B::kFramesInFlight;
            auto &queue = mDevice.GraphicsQueue();

            {
                VE_PROFILE_WAIT("Renderer - Wait for the GPU");
                queue.WaitValue(mSlotTarget[slot]);
            }

            // Acquire a swapchain image. It stays empty if the renderer is headless, and `Submit` ignores its null
            // semaphores.
            typename B::Swapchain::AcquiredImage image{};

            if (mSwapchain.has_value()) {
                {
                    VE_PROFILE_WAIT("Renderer - Wait for the window");
                    image = mSwapchain->Acquire();
                }

                // Do this before everything below, so that a skipped frame changes nothing.
                if (!image.Valid()) {
                    mSwapchainDirty = true;

                    return mDevice.DeviceLost() ? FrameResult::DeviceLost : FrameResult::Skipped;
                }
            }

            mDevice.GetDeletionQueue().BeginSlot(slot);
#if VE_PROFILING
            mDevice.GetPassTimer().BeginSlot(slot);
#endif
            mDevice.Transients().ResetFrame();
            mFrameGraph.Reset();

            auto &frame = mFrames[slot];
            frame.BeginFrame(mStats.FrameIndex);

            [[maybe_unused]] FrameGraphHandle<FrameGraphTexture<B>> target =
                mSwapchain.has_value() ? mFrameGraph.Import("Window", FrameGraphTexture<B>::Wrap(image.Image), kWindowState)
                                       : mFrameGraph.Import("ColorImage", FrameGraphTexture<B>::Wrap(mColorImage), kHeadlessState);

            // TODO: This is only for testing. Remove it once the renderer is more generic.
            if constexpr (GraphicsAPI::Vulkan == B::kType) {
                target = AddTrianglePass(mFrameGraph, target, mDepthTexture, mTrianglePipeline);
            }

            mFrameGraph.Compile();

            mDevice.Pipelines().SetRecording(true);
            const bool drawn = mFrameGraph.Execute(frame);
            frame.EndFrame();
            mDevice.Pipelines().SetRecording(false);

            mStats.Graph = mFrameGraph.GetStatistics();
            mStats.Commands = frame.GetStatistics();
            mStats.TransientBytes = mDevice.Transients().GetStatistics().Bytes;

            const std::array waits{ image.AcquireWait() };
            const std::array signals{ image.PresentSignal() };

            {
                VE_PROFILE_SCOPE("Renderer - Submit");
                mSlotTarget[slot] = queue.Submit(frame.Lists(QueueType::Graphics), waits, signals);
            }

            // If the submit failed, nothing will ever signal the semaphore that presenting waits for, so presenting
            // could wait forever.
            if (mSwapchain.has_value() && !mDevice.DeviceLost()) {
                VE_PROFILE_SCOPE("Renderer - Present");

                if (!mSwapchain->Present(image) || image.SubOptimal) {
                    mSwapchainDirty = true;
                }
            }

            ++mStats.FrameIndex;

            if (mDevice.DeviceLost()) {
                return FrameResult::DeviceLost;
            }

            return drawn ? FrameResult::Rendered : FrameResult::Skipped;
        }

        /** @brief Blocks until the GPU has finished all its work. */
        VE_INLINE void WaitIdle() override {
            mDevice.WaitIdle();
        }

        /** @brief Returns whether rendering has stopped for good. */
        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept override {
            return mDevice.DeviceLost();
        }

        /** @brief Returns the number of frames and the statistics of the last one. */
        [[nodiscard]] VE_INLINE const RendererStatistics &GetStatistics() const noexcept override {
            return mStats;
        }

        /** @brief Returns whether the GPU is ready to use. */
        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept override {
            return mDevice.ContextCreated();
        }

        // TODO: Temporary: only for testing.
        /** @brief Copies the last frame to the CPU, and waits until that is done. Only call this if the renderer is
         * headless, and after at least one `Render`, because the image isn't ready to be copied before that.
         * @returns The image, or the reason why it couldn't be copied. This always fails if there is a window. */
        [[nodiscard]] std::expected<CapturedImage, StatusCode> ReadbackColorImage() {
            return mDevice.Context().ReadbackImage(mColorImage);
        }

    private:
        // --------------------------------------------------------------------------------------------------------------------------------
        // TODO: Temporary for testing.
        /** @brief The states of the window's image. `Initial` names a stage, because the submit waits at that stage
         * until the window has released the image. A barrier that doesn't start at any stage wouldn't wait for that. */
        static constexpr ImportState kWindowState{
            .Initial = { .Stages = PipelineStage::ColorAttachmentOutput, .Access = AccessFlags::None, .Layout = ImageLayout::Undefined },
            .Final = { .Stages = PipelineStage::None, .Access = AccessFlags::None, .Layout = ImageLayout::Present },
        };

        /** @brief The states of the headless image, which is left ready to be copied. `Initial` names the same stage as
         * `Final`, so that each frame waits for the previous one. */
        static constexpr ImportState kHeadlessState{
            .Initial = { .Stages = PipelineStage::Copy, .Access = AccessFlags::None, .Layout = ImageLayout::Undefined },
            .Final = { .Stages = PipelineStage::Copy, .Access = AccessFlags::TransferRead, .Layout = ImageLayout::TransferSource },
        };

        /** @brief The descriptor of the depth texture, which has the same size as the image that is drawn into. It is
         * invalid until the window has been visible for the first time. */
        TransientTextureID mDepthTexture{};
        // --------------------------------------------------------------------------------------------------------------------------------

        /** @brief The settings that the renderer was created with. The window, the size and the VSync setting are used
         * to create the swapchain. */
        DeviceCreationInfo mDeviceCreationInfo;

        /** @brief The GPU, and everything that exists as long as it does. */
        Device<B> mDevice;

        /** @brief The swapchain. It is empty if the renderer is headless. It is declared after `mDevice`, so that it is
         * destroyed first. */
        std::optional<typename B::Swapchain> mSwapchain;

        /** @brief The image that a headless renderer draws every frame into. It is null if there is a window. */
        typename B::Image mColorImage{};

        /** @brief Returned by `GetStatistics`. */
        RendererStatistics mStats;

        /** @brief The frame graph, which is rebuilt in every frame. */
        FrameGraph<B> mFrameGraph;

        /** @brief The command lists of each frame in flight, indexed by slot. */
        std::array<FrameContext<B>, B::kFramesInFlight> mFrames;

        /** @brief The value that `Submit` returned for the last frame of each slot. Once the queue has reached it, the
         * GPU has finished with the slot. A value of 0 counts as already reached. */
        std::array<u64, B::kFramesInFlight> mSlotTarget{};

        /** @brief Whether the next frame must recreate the swapchain and everything that depends on it. It stays set
         * until all of that has succeeded. */
        bool mSwapchainDirty{ false };

        // TODO: Remove this after testing triangle view.
        /** @brief The pipeline that draws the triangle, which the pipeline cache owns. It is null until the window has
         * been visible for the first time. */
        typename B::Pipeline mTrianglePipeline{};

        /** @brief Creates one `FrameContext` for each frame in flight, each with its own slot.
         *
         * `FrameContext` has no default constructor and can't be moved, so the array must be initialized with all of
         * its elements at once.
         * @param context The backend's context.
         * @param info The creation info, which contains the number of workers.
         * @returns The frame contexts, indexed by slot. */
        template <size_t... TSlots>
        [[nodiscard]] static std::array<FrameContext<B>, sizeof...(TSlots)>
        makeFrames(typename B::Context &context, const DeviceCreationInfo &info, std::index_sequence<TSlots...>) {
            return std::array<FrameContext<B>, sizeof...(TSlots)>{ FrameContext<B>{ context, static_cast<u32>(TSlots), info.WorkerCount, 0 }... };
        }

        /** @brief Replaces the headless image. The GPU must be finished with the old one.
         * @param extents The size in pixels.
         * @returns `Successful`, or the reason why the image couldn't be created. After a failure, there is no image.
         */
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

        /** @brief If the swapchain is dirty, recreates it together with the descriptor of the depth texture. If the
         * format has changed, it also rebuilds the triangle's pipeline.
         * @returns False if this frame can't be drawn, because the window is hidden or something failed. Otherwise
         * true, also if the renderer is headless. */
        [[nodiscard]] bool updateSwapchain() {
            // There is no swapchain, or it isn't dirty, so there is nothing to do.
            if (!mSwapchain.has_value() || !mSwapchainDirty) {
                return true;
            }

            // Try to recreate the swapchain.
            if (StatusCode::Successful != mSwapchain->Recreate(mDeviceCreationInfo.FramebufferSize, mDeviceCreationInfo.EnableVSync)) {
                return false;
            }

            registerDepthTexture(mSwapchain->GetExtents());

            // The new images may have a different format, and the pipeline must match it.
            if (StatusCode::Successful != createTrianglePipeline()) {
                return false;
            }

            // The swapchain isn't dirty anymore.
            mSwapchainDirty = false;

            // The swapchain was updated successfully.
            return true;
        }

        // TODO: Remove this after the triangle test
        /** @brief Gets the triangle's pipeline for the current format, and builds it if it doesn't exist yet. This only
         * does something if the backend is Vulkan.
         * @returns `Successful`, `ShaderNotFound` if the triangle's shaders aren't loaded, or the reason why the
         * pipeline couldn't be built. */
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

        /** @brief Registers the descriptor of the depth texture. The frame graph creates the texture when a frame needs
         * it.
         * @param extents The size in pixels, which must not be 0. */
        void registerDepthTexture(Extent2D extents) {
            mDepthTexture = mDevice.GetTransientRegistry().Register(TextureDescriptor{
                .Extents = Extent3D{ extents, 1 },
                .Format = Format::D32Float,
                .Usage = TextureUsage::DepthStencil,
            });
        }
    };

} // namespace Vulkyrie
