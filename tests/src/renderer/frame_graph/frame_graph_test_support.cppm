module;

#include <cstddef>

export module tests.renderer.frame_graph.frame_graph_test_support;

import std;
import vulkyrie;
import tests.support.mock_backend;

// The resource types and the graph fixture that all frame graph tests share. Each resource type records what the graph
// does with it through `context.Device.Context()`, which is also how a real resource type reaches its backend.
export namespace Vulkyrie::FrameGraphTests {

    using Backend = RendererTests::MockBackend;
    using AliasingBackend = RendererTests::MockAliasingBackend;
    using MockContext = RendererTests::MockContext;

    /** @brief The same as `MockBackend`, except that it records in parallel. Its lists still write down their commands.
     */
    struct RecordingBackend final : RendererTests::MockBackend {
        static constexpr bool kRecordsInParallel = true;
    };

    /** @brief Adds an event to the log of the device. */
    template <RendererBackend B> void RecordEvent(const FrameGraphContext<B> &context, std::string event) {
        context.Device.Context().Events.push_back(std::move(event));
    }

    // The two usages that most barrier tests use. They are global, because every setup function would otherwise have to
    // capture them.
    inline constexpr ResourceUsage ATTACHMENT{ .Stages = PipelineStage::ColorAttachmentOutput,
                                               .Access = AccessFlags::ColorAttachmentWrite,
                                               .Layout = ImageLayout::ColorAttachment };
    inline constexpr ResourceUsage SAMPLED{ .Stages = PipelineStage::FragmentShader,
                                            .Access = AccessFlags::ShaderSampledRead,
                                            .Layout = ImageLayout::ShaderReadOnly };

    /** @brief Returns the number that `MockCommandList` writes down for a layout. It is calculated from the enum, so
     * that the tests don't depend on its current values. */
    [[nodiscard]] std::string LayoutID(ImageLayout layout) {
        return std::to_string(std::to_underlying(layout));
    }

    /** @brief Returns the text that `MockCommandList` writes down for the barrier of an image.
     * @param image The id of the image. `MockTexture` and `MockPlacedTextureFor` use the id of their entry in the
     * graph. */
    [[nodiscard]] std::string Transition(u32 image, ImageLayout before, ImageLayout after) {
        return " e" + std::to_string(image) + "[" + LayoutID(before) + "->" + LayoutID(after) + "]";
    }

    /** @brief Returns the text that `MockCommandList` writes down for the barrier of a buffer.
     * @param buffer The id of the buffer. */
    [[nodiscard]] std::string BufferTransition(u32 buffer, PipelineStage before, PipelineStage after) {
        return " b" + std::to_string(buffer) + "[" + std::to_string(std::to_underlying(before)) + "->" + std::to_string(std::to_underlying(after)) + "]";
    }

    /** @brief Returns the text that is added for a barrier that discards the old contents. It contains the stages that
     * the barrier waits for. */
    [[nodiscard]] std::string Discard(PipelineStage waitStages) {
        return "{discard,waitStages=" + std::to_string(std::to_underlying(waitStages)) + "}";
    }

    /** @brief Receives what the body of a test pass reports.
     *
     * The body of a pass can't capture anything. A test therefore stores a probe in the pass data in `setup`, which may
     * capture, and the body reads it from there. All members are optional, so a test only sets the ones that it needs.
     */
    struct PassProbe {
    public:
        /** @brief Increased by one each time the body runs. */
        i32 *Counter = nullptr;

        /** @brief Increased by one each time the body runs. Use this one if several bodies can run at the same time. */
        std::atomic<i32> *AtomicCounter = nullptr;

        /** @brief Set to true when the body runs. */
        bool *Flag = nullptr;

        /** @brief Receives `Label` when the body runs, so that a test can check the order of the passes. */
        std::vector<std::string> *Order = nullptr;

        /** @brief Receives `IntLabel` when the body runs. */
        std::vector<int> *IntOrder = nullptr;

        const char *Label = "";

        int IntLabel = 0;
    };

    /** @brief The pass body that the tests share. It reports to every member of its probe that is set.
     *
     * Pass it as `&RunProbe<PassData>`. That is a plain function pointer, which the graph requires.
     * @tparam B The backend of the graph. */
    template <typename TPassData, RendererBackend B = Backend> void RunProbe(const TPassData &data, FrameGraphPassContext<B> &) {
        const PassProbe &probe = data.Probe;

        if (nullptr != probe.Counter) {
            ++*probe.Counter;
        }

        if (nullptr != probe.AtomicCounter) {
            probe.AtomicCounter->fetch_add(1, std::memory_order_relaxed);
        }

        if (nullptr != probe.Flag) {
            *probe.Flag = true;
        }

        if (nullptr != probe.Order) {
            probe.Order->push_back(probe.Label);
        }

        if (nullptr != probe.IntOrder) {
            probe.IntOrder->push_back(probe.IntLabel);
        }
    }

    struct MockTextureDescriptor {
    public:
        u32 Width = 0;
        u32 Height = 0;
        std::string Format;
    };

    /** @brief A texture that stores whether it was acquired and with which request. It reports its memory requirements.
     */
    struct MockTexture {
    public:
        using Descriptor = MockTextureDescriptor;

        bool Acquired = false;
        TransientRequest Request{};

        void Acquire(const Descriptor &descriptor, const TransientRequest &request, const FrameGraphContext<Backend> &context) {
            Acquired = true;
            Request = request;

            RecordEvent(context, "Acquire:" + std::to_string(descriptor.Width) + "x" + std::to_string(descriptor.Height));
        }

        /** @brief Uses the id of the entry in the graph and not that of an image, so that a test can see which resource
         * a barrier belongs to. */
        void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<Backend> &batch) const {
            batch.ImageBarriers.push_back({ .Image = { .Id = barrier.Entry.Get() }, .Before = barrier.Before, .After = barrier.After });
        }

        [[nodiscard]] ResourceMemoryRequirements GetMemoryRequirements(const Descriptor &descriptor, const Device<Backend> &device) const {
            (void)device;

            return ResourceMemoryRequirements{ .Size = static_cast<u64>(descriptor.Width) * descriptor.Height * 4, .Alignment = 256 };
        }
    };

    /** @brief The smallest possible resource type. It has no barriers and doesn't report its memory requirements, so
     * the graph must also work with types that only have `Acquire`. */
    template <RendererBackend B> struct MockBufferFor {
    public:
        using Descriptor = size_t; // Size in bytes.

        bool Acquired = false;

        void Acquire(const Descriptor &descriptor, const TransientRequest &, const FrameGraphContext<B> &context) {
            Acquired = true;
            RecordEvent(context, "AcquireBuffer:" + std::to_string(descriptor));
        }
    };

    using MockBuffer = MockBufferFor<Backend>;

    /** @brief The smallest resource type on a backend that shares memory. */
    using MockAliasedBuffer = MockBufferFor<AliasingBackend>;

    /** @brief A resource type whose descriptor doesn't allocate memory. If a test measures an allocation, it therefore
     * comes from the graph itself. */
    template <RendererBackend B> struct MockPodTextureFor {
    public:
        struct Descriptor {
        public:
            u32 Width = 0;
            u32 Height = 0;
        };

        void Acquire(const Descriptor &, const TransientRequest &, const FrameGraphContext<B> &) {
        }

        void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) const {
            batch.ImageBarriers.push_back({ .Image = {}, .Before = barrier.Before, .After = barrier.After });
        }
    };

    using MockPodTexture = MockPodTextureFor<Backend>;

    /** @brief A texture whose `Acquire` also receives its placement, so that a test can check the offsets that the
     * graph planned. */
    template <RendererBackend B> struct MockPlacedTextureFor {
    public:
        using Descriptor = MockTextureDescriptor;

        ResourcePlacement Placement{};
        TransientRequest Request{};
        bool Acquired = false;

        void Acquire(const Descriptor &descriptor, const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context) {
            Placement = placement;
            Request = request;
            Acquired = true;
            RecordEvent(context, "Acquire:" + std::to_string(descriptor.Width) + "@" + (placement.IsAliased ? std::to_string(placement.Offset) : "unplaced"));
        }

        /** @brief Uses the id of the entry in the graph and not that of an image, so that a test can see which resource
         * a barrier belongs to. */
        void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) const {
            batch.ImageBarriers.push_back({ .Image = { .Id = barrier.Entry.Get() }, .Before = barrier.Before, .After = barrier.After });
        }

        [[nodiscard]] ResourceMemoryRequirements GetMemoryRequirements(const Descriptor &descriptor, const Device<B> &device) const {
            (void)device;

            return ResourceMemoryRequirements{ .Size = static_cast<u64>(descriptor.Width) * descriptor.Height * 4, .Alignment = 256 };
        }
    };

    /** @brief The placed texture on a backend that can't share memory. Its placement is always empty. */
    using MockPlacedTexture = MockPlacedTextureFor<Backend>;

    /** @brief The placed texture on a backend that shares memory. It receives the offsets of the plan. */
    using MockAliasedTexture = MockPlacedTextureFor<AliasingBackend>;

    /** @brief Everything that a test needs to run a graph: a mock device, a frame with its command lists, and the
     * context that connects them. */
    template <RendererBackend B> struct GraphFixtureFor {
    public:
        explicit GraphFixtureFor(const FrameGraphConfig &config = {})
            : Graph(Dev, config) {
            if (StatusCode::Successful != Frame.Initialize()) {
                throw std::runtime_error("The frame's command pools could not be created.");
            }

            Frame.BeginFrame(0);
        }

        DeviceCreationInfo Info{
            .ApplicationInfo = { "FrameGraphTests", { 1, 0, 0 } },
            .MaxBuffers = 64,
            .MaxTransientBuffers = 64,
            .MaxTextures = 16,
            .MaxTransientTextures = 16,
        };
        Device<B> Dev{ Info };
        FrameContext<B> Frame{ Dev.Context(), 0, 1, 0 };
        FrameGraph<B> Graph;
        FrameGraphContext<B> Context{ Dev, Frame };

        /** @brief Everything that the mock resource types recorded, in order. */
        [[nodiscard]] const std::vector<std::string> &Events() const {
            return Dev.Context().Events;
        }

        /** @brief Only the events that acquire a resource. */
        [[nodiscard]] std::vector<std::string> Acquisitions() const {
            return Dev.Context().Acquisitions();
        }

        /** @brief One entry for each call to `EmitBarriers`, which describes all barriers of the call. */
        [[nodiscard]] const std::vector<std::string> &BarrierBatches() {
            return Frame.AcquireCommandList(0, QueueType::Graphics).BarrierBatches;
        }
    };

    using GraphFixture = GraphFixtureFor<Backend>;

    using AliasingGraphFixture = GraphFixtureFor<AliasingBackend>;

    static_assert(FrameGraphResourceType<MockTexture, Backend>, "MockTexture must satisfy the resource concept.");
    static_assert(FrameGraphResourceType<MockBuffer, Backend>, "MockBuffer must satisfy the resource concept.");
    static_assert(FrameGraphResourceType<MockPodTexture, Backend>, "MockPodTexture must satisfy the resource concept.");
    static_assert(HasMemoryRequirements<MockTexture, Backend>, "MockTexture reports memory requirements.");
    static_assert(!HasMemoryRequirements<MockBuffer, Backend>, "MockBuffer does not report memory requirements.");
    static_assert(!HasMemoryRequirements<MockAliasedBuffer, AliasingBackend>, "MockAliasedBuffer does not report memory requirements.");
    static_assert(HasAppendBarrier<MockTexture, Backend>, "MockTexture adds its barriers to the batch.");
    static_assert(HasAppendBarrier<MockAliasedTexture, AliasingBackend>, "MockAliasedTexture adds its barriers to the batch.");
    static_assert(!HasAppendBarrier<MockBuffer, Backend>, "MockBuffer does not add barriers.");
    static_assert(FrameGraphResourceType<MockPlacedTexture, Backend>, "MockPlacedTexture must satisfy the resource concept through the placed Acquire.");
    static_assert(HasPlacedAcquire<MockPlacedTexture, Backend> && !HasPlainAcquire<MockPlacedTexture, Backend>,
                  "MockPlacedTexture takes only the placed Acquire.");
    static_assert(FrameGraphResourceType<MockAliasedTexture, AliasingBackend>, "MockAliasedTexture must satisfy the resource concept.");
    static_assert(HasPlainAcquire<MockTexture, Backend> && !HasPlacedAcquire<MockTexture, Backend>, "MockTexture takes only the plain Acquire.");

    /** @brief Whether `Acquire` can be called on a resource of this type. The body of a pass only gets a const
     * resource.
     * @tparam TResource The resource type, which can be const.
     * @tparam B The backend. */
    template <typename TResource, typename B>
    concept Acquirable = requires(TResource &resource, const std::remove_const_t<TResource>::Descriptor &descriptor, const FrameGraphContext<B> &context) {
        resource.Acquire(descriptor, TransientRequest{}, context);
    } || requires(TResource &resource, const std::remove_const_t<TResource>::Descriptor &descriptor, const FrameGraphContext<B> &context) {
        resource.Acquire(descriptor, TransientRequest{}, ResourcePlacement{}, context);
    };

    static_assert(Acquirable<MockTexture, Backend> && !Acquirable<const MockTexture, Backend>,
                  "Only the graph may acquire a resource, not a pass through the const view it is given.");

} // namespace Vulkyrie::FrameGraphTests
