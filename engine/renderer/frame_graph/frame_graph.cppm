module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.frame_graph.frame_graph;

import std;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.logger;
import vulkyrie.jobs.parallel_for;
import vulkyrie.core.types.static_string;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.allocators.arena_allocator;
import vulkyrie.memory.memory_scope;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;
import vulkyrie.core.types.handle;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.pass_timer;
import vulkyrie.renderer.common.pipeline_cache;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.memory_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rendering_types;

export import :frame_graph_concepts;
export import :frame_graph_context;
export import :frame_graph_resources;
export import :pass_node;
export import :resource_entry;
export import :resource_node;

// Private: nothing in these is exported.
export import :internal.frame_graph_core;

export namespace Vulkyrie {

    /** @brief A directed acyclic graph of rendering passes and their resource dependencies.
     *
     * `AddPass` declares passes and the resources they touch; `Compile` culls everything that cannot affect the
     * frame, and works out resource lifetimes and barriers; `Execute` or `RecordParallel` records the survivors into
     * command lists, in the order they were added. `Reset` returns the graph to empty while keeping every buffer
     * and the frame arena, so a graph rebuilt each frame stops allocating entirely once it reaches steady state.
     *
     * This is the backend-typed half. Everything that works purely in ids - culling, ordering, lifetimes, the
     * aliasing plan, the barrier batches - lives in `detail::FrameGraphCore`, which is compiled once rather than
     * instantiated per backend. This layer owns the frame arena, the typed resource objects and the pass bodies,
     * and is what turns the core's plan into `Acquire` calls and command-list work.
     *
     * @tparam B The renderer backend trait struct this graph acquires resources against. */
    template <RendererBackend B> class FrameGraph final {
        struct TypedPass;

    public:
        /** @brief Constructs a graph sized for the expected per-frame workload.
         * @param device The device this graph acquires resources from and sizes its transients against.
         * @param config Reserve hints only; all three affect how many frames it takes to reach an allocation-free
         * steady state, not what the graph can hold. */
        explicit FrameGraph(Vulkyrie::Device<B> &device, const FrameGraphConfig &config = {})
            : mDevice(device)
            , mCore(config)
            , mArena{ config.InitialArenaBytes, MemoryTag::Rendering } {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            mEntries.reserve(config.ExpectedResources);
            mTypedPasses.reserve(config.ExpectedPasses);
            mColorAttachments.reserve(config.ExpectedPasses);
        }

        VE_DELETE_MOVE_AND_COPY(FrameGraph);

        ~FrameGraph() {
            runDestructors();
        }

        /** @brief Defines what a single pass does with resources. Handed to a pass's setup function, which uses it
         * to create resources and declare reads and writes; those declarations are the only thing the graph knows
         * about the pass's dependencies. */
        class Builder final {
            friend class FrameGraph;

        public:
            Builder() = delete;

            VE_DELETE_MOVE_AND_COPY(Builder);

            ~Builder() = default;

            /** @brief Declares a new transient resource owned by the graph, and registers this pass as its
             * producer. The resource is not acquired here - `Compile` decides its lifetime first, and recording
             * acquires it from the transient pool before the first pass runs.
             *
             * Declaring a resource implies writing it, so a pass that only creates still counts as producing one
             * output. This is what makes the common `builder.Write(builder.Create<T>(...))` spelling behave
             * identically to a bare `Create` rather than double-counting the output and defeating culling.
             *
             * @tparam T The resource type.
             * @param name A human-readable identifier; must be a string literal, or an element of a literal table
             * for a name that varies (`MIP_NAMES[level]`).
             * @param descriptor The descriptor the resource is acquired with.
             * @param usage How this pass writes the resource; defaults to an unspecified usage, which produces no
             * barrier.
             * @returns A typed handle to the new resource. */
            template <FrameGraphResourceType<B> T>
            [[nodiscard]] FrameGraphHandle<T> Create(StaticString name, const typename T::Descriptor &descriptor, const ResourceUsage &usage = {}) {
                const FrameGraphUntypedHandle handle = mFrameGraph.template declareTransient<T>(name, descriptor, mPassNode.GetPassID());

                mFrameGraph.mCore.RegisterCreate(mPassNode, handle.ID);
                (void)mFrameGraph.mCore.RegisterWrite(mPassNode, handle.ID, usage);

                return FrameGraphHandle<T>{ handle };
            }

            /** @brief Makes the pass draw into an image. This declares the write too, so no `Write` is needed. The graph starts and ends the
             * drawing around the execute function, and sets the viewport and the scissor to the whole image. The first call is for
             * the shader's output 0, the next one for output 1, and so on.
             * @tparam T The resource type.
             * @param handle The image to draw into. Every attachment of a pass must have the same size.
             * @param options What the image holds at the start.
             * @returns This pass's own handle to the new version, as from `Write`. Empty if the graph is invalid. */
            template <FrameGraphResourceType<B> T>
                requires HasImage<T, B>
            [[nodiscard]] FrameGraphHandle<T> AddColorAttachment(FrameGraphHandle<T> handle, const ColorAttachmentOptions &options = {}) {
                if (kMaxColorAttachments == mTypedPass.ColorCount) [[unlikely]] {
                    reportAttachment("has too many color attachments");
                    return {};
                }

                const FrameGraphHandle<T> written = writeAttachment(handle, kColorAttachmentUsage, options.Load);

                if (!written.IsValid()) [[unlikely]] {
                    return {};
                }

                const auto *image = &mFrameGraph.GetResource(written).Image();

                if (std::ranges::contains(mFrameGraph.colorAttachments(mTypedPass), image, &DeclaredAttachment<ColorAttachmentOptions>::Image)) [[unlikely]] {
                    reportAttachment("adds the same color attachment twice");
                    return {};
                }

                mFrameGraph.mColorAttachments.push_back({
                    .Image = image,
                    .Entry = mFrameGraph.mCore.GetEntryID(written.ID),
                    .Options = options,
                });
                ++mTypedPass.ColorCount;

                return written;
            }

            /** @brief Makes the pass test and write depth in an image. Otherwise like `AddColorAttachment`. A pass has at most one.
             * @tparam T The resource type.
             * @param handle The depth image. It must have the same size as the color attachments.
             * @param options What the image holds at the start.
             * @returns This pass's own handle to the new version, as from `Write`. Empty if the graph is invalid. */
            template <FrameGraphResourceType<B> T>
                requires HasImage<T, B>
            [[nodiscard]] FrameGraphHandle<T> SetDepthAttachment(FrameGraphHandle<T> handle, const DepthAttachmentOptions &options = {}) {
                if (nullptr != mTypedPass.Depth.Image) [[unlikely]] {
                    reportAttachment("sets its depth attachment twice");
                    return {};
                }

                const FrameGraphHandle<T> written = writeAttachment(handle, kDepthAttachmentUsage, options.Load);

                if (!written.IsValid()) [[unlikely]] {
                    return {};
                }

                mTypedPass.Depth = {
                    .Image = &mFrameGraph.GetResource(written).Image(),
                    .Entry = mFrameGraph.mCore.GetEntryID(written.ID),
                    .Options = options,
                };

                return written;
            }

            /** @brief Registers a read access to a resource.
             * @tparam T The resource type.
             * @param handle The resource to read.
             * @param usage How this pass reads it; the graph turns a change of usage into a barrier.
             * @returns This pass's own handle to the same version. The execute function must use this one. Empty if the graph is
             * invalid. */
            template <typename T> [[nodiscard]] FrameGraphHandle<T> Read(FrameGraphHandle<T> handle, const ResourceUsage &usage = {}) {
                return FrameGraphHandle<T>{ mFrameGraph.mCore.ReadImpl(mPassNode, handle, usage) };
            }

            /** @brief Registers a write access to a resource. Writing a resource this pass did not create renames
             * it: the pass reads the current version and produces a new one, which is what forces passes that
             * modify the same resource into a defined order.
             * @tparam T The resource type.
             * @param handle The resource to write.
             * @param usage How this pass writes it.
             * @returns This pass's own handle to the new version. The old one must not be used afterwards, and the execute function must
             * use this one. Empty if the graph is invalid. */
            template <typename T> [[nodiscard]] FrameGraphHandle<T> Write(FrameGraphHandle<T> handle, const ResourceUsage &usage = {}) {
                return FrameGraphHandle<T>{ mFrameGraph.mCore.WriteImpl(mPassNode, handle, usage) };
            }

            /** @brief Marks the pass as having side effects, exempting it from culling. Needed for passes whose
             * result is not consumed by any other pass in the graph - presenting, read-back, anything touching
             * external state.
             * @returns This builder, for chaining. */
            Builder &MarkSideEffect() {
                mPassNode.MarkSideEffect();

                return *this;
            }

        private:
            Builder(FrameGraph &frameGraph, PassNode &passNode, TypedPass &typedPass)
                : mFrameGraph{ frameGraph }
                , mPassNode{ passNode }
                , mTypedPass(typedPass) {
            }

            FrameGraph &mFrameGraph;
            PassNode &mPassNode;
            TypedPass &mTypedPass;

            /** @brief Declares the write of an attachment, and reports one that should keep its old contents but has none. */
            template <typename T> [[nodiscard]] FrameGraphHandle<T> writeAttachment(FrameGraphHandle<T> handle, const ResourceUsage &usage, LoadOp load) {
                // `Write` reports a handle that is empty or from an earlier frame.
                if (LoadOp::Load == load && mFrameGraph.mCore.IsFromThisFrame(handle) && !mFrameGraph.mCore.HasContents(mPassNode, handle.ID)) [[unlikely]] {
                    reportAttachment("loads an attachment that nothing has drawn into. Use `Clear` or `DontCare`");
                }

                return Write(handle, usage);
            }

            /** @brief Reports a mistake with an attachment.
             * @param mistake What the pass does, to follow its name. It has no period at the end. */
            void reportAttachment(std::string_view mistake) const {
                mFrameGraph.mCore.ReportInvalid(std::format("The pass \"{}\" {}.", mFrameGraph.GetPassName(mPassNode.GetPassID()), mistake));
            }
        };

        /** @brief The one shape a pass body may take. A plain function pointer, never a closure. */
        template <typename TPassData> using ExecuteFn = void (*)(const TPassData &, FrameGraphPassContext<B> &);

        /** @brief Adds a pass to the graph.
         *
         * The setup function runs immediately and declares the pass's resource dependencies through the `Builder`.
         * The execute function runs during `Execute` or `RecordParallel`, and receives the pass data and the pass context -
         * the command list to record into, the device, and the resources the handles in the pass data refer to.
         *
         * The execute function **must not capture**. It has to convert to a plain function pointer, so everything a
         * pass needs must travel in `TPassData` - which is the struct that exists for exactly that. Two reasons,
         * both of which a capture silently defeats: under `RecordParallel` pass bodies run concurrently, and a
         * captured reference to shared state is a data race the graph cannot see; and a pass body outlives the
         * scope that declared it, so a captured reference can dangle by the time the frame executes.
         *
         * @tparam TPassData Data the setup function fills in and the execute function reads.
         * @tparam TSetup Invocable as `setup(Builder &, TPassData &)`. Runs immediately and is never stored, so
         * unlike the execute function it may capture freely.
         * @tparam TExecute Convertible to `void (*)(const TPassData &, FrameGraphPassContext<B> &)`.
         * @param name A human-readable identifier; must be a string literal, or an element of a literal table for
         * a name that varies (`CASCADE_NAMES[cascade]`).
         * @param setup The setup function.
         * @param execute The execute function.
         * @returns A reference to the pass data, valid until the next `Reset`. If the pass can't be added, which makes the graph
         * invalid, a default-constructed one. */
        template <typename TPassData, FrameGraphSetupFn<Builder, TPassData> TSetup, FrameGraphExecuteFn<TPassData, B> TExecute>
        const TPassData &AddPass(StaticString name, TSetup &&setup, TExecute &&execute) {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            static_assert(std::is_convertible_v<std::decay_t<TExecute>, ExecuteFn<TPassData>>,
                          "A frame graph execute function must not capture: it has to convert to a plain function pointer. Put everything the pass needs in "
                          "TPassData instead. Captured state is a data race under RecordParallel, and can dangle by the time the frame executes.");

            // A nested pass would mix its accesses with the outer one's, and one added after `Compile` would never run.
            if (mCore.InSetup() || mCore.IsCompiled()) [[unlikely]] {
                mCore.ReportInvalid(
                    std::format("The pass \"{}\" was added {}.", name, mCore.InSetup() ? "in the setup function of another pass" : "after `Compile`"));

                static const TPassData empty{};
                return empty;
            }

            using Payload = PassPayload<TPassData>;

            auto *payload = mArena.template Emplace<Payload>(static_cast<ExecuteFn<TPassData>>(execute));

            PassNode &passNode = mCore.CreatePassNode(name);

            TypedPass typed{};
            typed.Payload = payload;
            typed.ColorBegin = static_cast<u32>(mColorAttachments.size());
            typed.Invoke = [](void *p, FrameGraphPassContext<B> &passContext) {
                auto *block = static_cast<Payload *>(p);
                block->Execute(std::as_const(block->Data), passContext);
            };

            // The execute function is a pointer and the payload holds nothing else that needs tearing down unless
            // the pass data itself does, which is the only case that costs a destructor.
            if constexpr (!std::is_trivially_destructible_v<TPassData>) {
                typed.Destroy = [](void *p) { std::destroy_at(static_cast<Payload *>(p)); };
            }

            mTypedPasses.push_back(typed);

            mCore.SetInSetup(true);
            Builder builder{ *this, passNode, mTypedPasses.back() };
            setup(builder, payload->Data);
            mCore.SetInSetup(false);

            // The following function is just used for debug assertions.
#if defined(VE_DEBUG)
            mCore.AssertContiguousRanges(passNode);
#endif

            return payload->Data;
        }

        /** @brief Brings an externally owned resource into the graph. The graph will schedule around it but never
         * acquire it, and any pass that writes it is automatically treated as having side effects.
         * `GetDescriptor` returns an empty descriptor for it.
         * @tparam T The resource type.
         * @param name A human-readable identifier. Must be a string literal; see `AddPass` for names that vary.
         * @param resource The existing resource object, moved into the graph.
         * @param state How the resource arrives, and how the graph must leave it.
         * @returns A typed handle to the imported resource. Empty after `Compile`, when it's too late to import anything. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] FrameGraphHandle<T> Import(StaticString name, T &&resource, const ImportState &state) {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            if (mCore.IsCompiled()) [[unlikely]] {
                mCore.ReportInvalid(std::format("The resource \"{}\" was imported after `Compile`.", name));
                return {};
            }

            auto *storage = mArena.template Emplace<FrameGraphResourceStorage<T>>(typename T::Descriptor{}, std::forward<T>(resource));
            const auto declared = mCore.DeclareImport(name, state);

            VASSERT(declared.EntryID.Get() == mEntries.size(), "FrameGraph entry arrays fell out of step with the core entry states.");

            mEntries.push_back(ResourceEntry<B>::template create<T>(storage));

            return FrameGraphHandle<T>{ declared.Handle };
        }

        /** @brief Culls and analyzes the graph: reference counting, dead-pass removal, resource lifetimes, the transient aliasing plan if
         * the backend shares memory, and the barriers of each pass. Call once per frame; `Reset` starts the next one. */
        void Compile() {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            // If the graph has already been compiled, then there is nothing to do, return early.
            if (mCore.IsCompiled()) {
                return;
            }

            VE_PROFILE_SCOPE("Frame graph - Compile");

            mCore.Compile();
        }

        /** @brief Records every surviving pass into one command list, on the calling thread.
         * @param frame The frame in flight to record into.
         * @returns False if no pass is drawn, because the graph is invalid or a texture or buffer couldn't be created. Submit the frame
         * anyway: its command lists still take every import to its `Final` state. If the graph is invalid, that's all they do, whatever
         * was recorded into them before. */
        [[nodiscard]] bool Execute(FrameContext<B> &frame) {
            return record(frame, 1);
        }

        /** @brief Records the same commands as `Execute`, but split over several command lists that the job system's threads fill at
         * the same time. `FrameContext::Lists` returns them in the order of the passes.
         * @param frame The frame in flight to record into. Its worker count limits how many lists are used.
         * @returns What `Execute` returns. */
        [[nodiscard]] bool RecordParallel(FrameContext<B> &frame) {
            return record(frame, std::clamp(static_cast<u32>(mCore.GetExecutionOrder().size()), 1U, frame.GetWorkerCount()));
        }

        /** @brief Returns the graph to empty while keeping every buffer's capacity and the frame arena's chunks,
         * so the next frame runs without allocating. Runs the destructors of pass data and resource storage. */
        void Reset() {
            runDestructors();

            mCore.Reset();

            // clear() rather than shrinking: every buffer keeps its capacity, and the arena keeps its chunks,
            // which is what makes the next frame allocation-free.
            mEntries.clear();
            mTypedPasses.clear();
            mColorAttachments.clear();

            mArena.Reset();
        }

        /** @brief Resolves a typed handle to the resource object it refers to.
         *
         * Const, and there is deliberately no mutable counterpart: `Acquire` is a non-const member of
         * every resource type, so nothing outside the graph can drive a resource's lifetime. Pass bodies do not use
         * this at all - they get a `FrameGraphResources<B>` view instead.
         * @tparam T The resource type; validated against the entry's recorded type in Debug builds.
         * @param handle The resource to resolve.
         * @returns The resource. With a handle that is empty or from an earlier frame, which makes the graph invalid, a
         * default-constructed one. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] const T &GetResource(FrameGraphHandle<T> handle) const {
            if (!mCore.IsFromThisFrame(handle)) [[unlikely]] {
                mCore.ReportInvalid("`GetResource` got a handle that is empty or from an earlier frame.");

                static const T empty{};
                return empty;
            }

            return entry(handle.ID).template GetResource<T>();
        }

        /** @brief Returns the descriptor a resource was declared with.
         * @tparam T The resource type.
         * @param handle The resource to look up.
         * @returns The descriptor. With a handle that is empty or from an earlier frame, which makes the graph invalid, a
         * default-constructed one. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] const typename T::Descriptor &GetDescriptor(FrameGraphHandle<T> handle) const {
            if (!mCore.IsFromThisFrame(handle)) [[unlikely]] {
                mCore.ReportInvalid("`GetDescriptor` got a handle that is empty or from an earlier frame.");

                static const typename T::Descriptor empty{};
                return empty;
            }

            return entry(handle.ID).template GetDescriptor<T>();
        }

        /** @brief Returns the compiled execution order as pass indices, empty until `Compile` has run. */
        [[nodiscard]] VE_INLINE std::span<const u32> GetExecutionOrder() const {
            return mCore.GetExecutionOrder();
        }

        /** @brief Returns what the transient aliasing plan achieved, valid after `Compile`. All zeros on a backend that
         * doesn't share memory, because nothing is planned there. */
        [[nodiscard]] VE_INLINE const FrameGraphAliasingReport &GetAliasingReport() const {
            return mCore.GetAliasingReport();
        }

        /** @brief Returns the graph's per-frame arena for inspection - how much it holds, how often it has grown.
         *
         * Const on purpose. The arena backs pass data and resource storage, and is not synchronized; handing out a
         * mutable reference would let a pass body allocate from it, which is a data race the moment
         * `RecordParallel` runs those bodies concurrently. */
        [[nodiscard]] VE_INLINE const ArenaAllocator &GetFrameArena() const {
            return mArena;
        }

        /** @brief Returns the number of passes declared this frame, culled ones included. */
        [[nodiscard]] VE_INLINE size_t GetPassCount() const {
            return mCore.GetPassCount();
        }

        /** @brief Returns the number of resource versions declared this frame. */
        [[nodiscard]] VE_INLINE size_t GetResourceVersionCount() const {
            return mCore.GetResourceVersionCount();
        }

        /** @brief Returns a pass by index, for tooling and tests.
         * @param passID The pass to look up. */
        [[nodiscard]] VE_INLINE const PassNode &GetPassNode(FrameGraphPassID passID) const {
            return mCore.GetPassNode(passID);
        }

        /** @brief Returns a resource version by id, for tooling and tests.
         * @param resourceID The resource version to look up. */
        [[nodiscard]] VE_INLINE const ResourceNode &GetResourceNode(FrameGraphResourceID resourceID) const {
            return mCore.GetResourceNode(resourceID);
        }

        /** @brief Returns the name a pass was declared with.
         * @param passID The pass to look up. */
        [[nodiscard]] VE_INLINE StaticString GetPassName(FrameGraphPassID passID) const {
            return mCore.GetPassName(passID);
        }

        /** @brief Returns the name a resource version was declared with.
         * @param resourceID The resource version to look up. */
        [[nodiscard]] VE_INLINE StaticString GetResourceName(FrameGraphResourceID resourceID) const {
            return mCore.GetResourceName(resourceID);
        }

        /** @brief Renders the compiled graph as a GraphViz DOT document: passes as boxes, resource versions as
         * ellipses, culled nodes greyed out, edges labelled by access. Feeds `dot -Tpng` and the editor's frame
         * graph view.
         * @returns The DOT source. */
        [[nodiscard]] std::string ToDot() const {
            return mCore.ToDot();
        }

        /** @brief Returns how many passes the graph has. All zeros until `Compile`, and then the same until `Reset`. */
        [[nodiscard]] VE_INLINE FrameGraphStatistics GetStatistics() const {
            return mCore.GetStatistics();
        }

    private:
        friend class Builder;

        /** @brief How a pass uses its attachments. It always reads them, because blending, the depth test and `LoadOp::Load` do. */
        static constexpr ResourceUsage kColorAttachmentUsage{
            .Stages = PipelineStage::ColorAttachmentOutput,
            .Access = AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite,
            .Layout = ImageLayout::ColorAttachment,
        };

        static constexpr ResourceUsage kDepthAttachmentUsage{
            .Stages = PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests,
            .Access = AccessFlags::DepthStencilAttachmentRead | AccessFlags::DepthStencilAttachmentWrite,
            .Layout = ImageLayout::DepthStencilAttachment,
        };

        /** @brief One image that a pass draws into, as the pass declared it.
         * @tparam TOptions `ColorAttachmentOptions` or `DepthAttachmentOptions`. */
        template <typename TOptions> struct DeclaredAttachment final {
        public:
            /** @brief Points into the resource in the frame arena, so it stays valid until `Reset`. The resource fills it in when
             * recording starts. */
            const typename B::Image *Image{ nullptr };

            /** @brief The resource, for deciding whether it must be kept. */
            FrameGraphResourceEntryID Entry{};

            TOptions Options{};
        };

        /** @brief The arena block a pass owns: its data struct followed by its execute function pointer. */
        template <typename TPassData> struct PassPayload final {
        public:
            explicit PassPayload(ExecuteFn<TPassData> execute)
                : Execute(execute) {
            }

            /** @brief Written by the setup function, read at execute time. */
            TPassData Data{};

            /** @brief The pass body. A pointer, never a closure - see `AddPass`. */
            ExecuteFn<TPassData> Execute;
        };

        /** @brief A pass's typed half, in a side array indexed by pass id. Kept out of `PassNode` so the topology
         * walks - culling, lifetimes, barriers - do not drag it through cache for data they never read. */
        struct TypedPass final {
        public:
            /** @brief Range into `mColorAttachments`. */
            u32 ColorBegin{ 0 };
            u32 ColorCount{ 0 };

            /** @brief Without an image if the pass has no depth. */
            DeclaredAttachment<DepthAttachmentOptions> Depth{};

            void *Payload = nullptr;
            void (*Invoke)(void *payload, FrameGraphPassContext<B> &passContext) = nullptr;

            /** @brief Null unless the pass data itself needs a destructor. */
            void (*Destroy)(void *payload) = nullptr;
        };

        /** @brief Declares a resource that the graph owns: its object in the arena, and its entry in the core.
         * @param name A human-readable identifier, stored by pointer.
         * @param descriptor The descriptor the resource is acquired with.
         * @param producer The pass that creates the resource.
         * @returns The creating pass's handle to the first version. */
        template <FrameGraphResourceType<B> T>
        [[nodiscard]] FrameGraphUntypedHandle declareTransient(StaticString name, const typename T::Descriptor &descriptor, FrameGraphPassID producer) {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            using Storage = FrameGraphResourceStorage<T>;
            auto *storage = mArena.template Emplace<Storage>(descriptor, T{});

            ResourceMemoryRequirements memory{};

            // A resource is only planned if the backend shares memory.
            if constexpr (B::kHasMemoryAliasing && HasMemoryRequirements<T, B>) {
                memory = storage->Resource.GetMemoryRequirements(storage->Descriptor, mDevice);
            }

            const auto declared = mCore.DeclareTransient(name, producer, memory);

            VASSERT(declared.EntryID.Get() == mEntries.size(), "Frame graph entry arrays fell out of step with the core's entry states.");

            mEntries.push_back(ResourceEntry<B>::template create<T>(storage));

            return declared.Handle;
        }

        /** @brief Acquires one resource, handing its type the request for the pool and - on a backend that can
         * bind two resources to one allocation - the offset the plan gave it.
         *
         * The two aliasing systems meet here. `TransientRequest` is what `TransientPool` reuses whole resources by,
         * and works on every backend; `ResourcePlacement` is the graph's own byte packing, and is only meaningful
         * where the backend can honour an offset. A backend without memory aliasing is handed an unplaced
         * placement, so a resource type taking the placed `Acquire` falls back to taking its own storage.
         * @param entryID The resource to acquire. Never an import: those already exist.
         * @param context The device and the frame. */
        VE_INLINE void acquireEntry(FrameGraphResourceEntryID entryID, const FrameGraphContext<B> &context) {
            const detail::EntryState &state = mCore.GetEntryState(entryID);
            const ResourcePlacement placement = B::kHasMemoryAliasing ? state.Placement() : ResourcePlacement{};

            mEntries[entryID.Get()].acquireResource(mCore.GetTransientRequest(entryID), placement, context);
        }

        /** @brief Records the whole graph into `groupCount` command lists.
         * @param frame The frame in flight to record into.
         * @param groupCount How many groups of neighboring passes to split the graph into. Each gets its own list.
         * @returns False if the passes were dropped. */
        [[nodiscard]] bool record(FrameContext<B> &frame, u32 groupCount) {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);
            VE_PROFILE_SCOPE("Frame graph - Record");

            if (!mCore.IsCompiled()) [[unlikely]] {
                mCore.ReportInvalid("It was recorded before compiling.");
            }

            if (mBarrierBatches.size() < groupCount) {
                mBarrierBatches.resize(groupCount);
            }

            // A pass of an invalid graph may hold an empty handle, so none of them may run.
            if (!mCore.IsInvalid() && acquireTransients(frame)) [[likely]] {
#if VE_PROFILING
                const std::span<const u32> order = mCore.GetExecutionOrder();

                mDevice.GetPassTimer().BeginFrame(
                    static_cast<u32>(order.size()), groupCount, [this, order](u32 index) { return mCore.GetPassName(FrameGraphPassID{ order[index] }); });
#endif

                ParallelFor(groupCount, 1, [this, &frame, groupCount](u32 group) { recordGroup(frame, group, groupCount); });

                // A pass may have used a resource that it didn't declare. The barriers then don't fit what was recorded.
                if (!mCore.IsInvalid()) [[likely]] {
                    return true;
                }

                mDevice.Transients().DropFrame();
#if VE_PROFILING
                mDevice.GetPassTimer().DropFrame();
#endif
            }

            // Only the final barriers are left to record, into a list without any commands from an invalid graph.
            if (mCore.IsInvalid()) {
                frame.BeginFrame(frame.GetFrameIndex());
            }

            mCore.DropPasses();
            recordGroup(frame, 0, 1);

            return false;
        }

        /** @brief Acquires every transient, on the calling thread: the pool has no lock.
         * @param frame The frame in flight to acquire them for.
         * @returns False if one of them couldn't be created. */
        [[nodiscard]] bool acquireTransients(FrameContext<B> &frame) {
            const FrameGraphContext<B> context{ mDevice, frame };

            // In first-use order: the pool tells each resource who used its image last, and that may be an earlier pass.
            for (const u32 passIndex : mCore.GetExecutionOrder()) {
                for (const FrameGraphResourceID resourceID : mCore.GetCreates(passIndex)) {
                    acquireEntry(mCore.GetEntryID(resourceID), context);
                }
            }

            return !mDevice.Transients().Failed();
        }

        /** @brief Records one group of neighboring passes into the frame's list number `group`, and the final barriers after the last
         * group. Groups are recorded at the same time, so a group may only write to its own list and its own barrier batch.
         * @param frame The frame in flight to record into.
         * @param group Which group to record.
         * @param groupCount How many groups there are. */
        void recordGroup(FrameContext<B> &frame, u32 group, u32 groupCount) {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            const std::span<const u32> order = mCore.GetExecutionOrder();
            const usize begin = order.size() * group / groupCount;
            const usize end = order.size() * (group + 1) / groupCount;
            const std::span<const ResourceBarrier> finalBarriers = group + 1 == groupCount ? mCore.GetFinalBarriers() : std::span<const ResourceBarrier>{};

            if (begin == end && finalBarriers.empty()) {
                return;
            }

            typename B::CommandList &commands = frame.AcquireCommandList(group, QueueType::Graphics);
            FrameGraphResources<B> resources{ mCore, mEntries };
            FrameGraphPassContext<B> passContext{ .Device = mDevice, .Resources = resources, .Commands = commands };

#if VE_PROFILING
            typename PassTimer<B>::List times = mDevice.GetPassTimer().BeginList(commands, group, static_cast<u32>(begin));
#endif

            for (usize i = begin; i < end; ++i) {
                const u32 passIndex = order[i];

                // Around the barriers too, like the times: waiting for them is part of what the pass costs.
                commands.BeginLabel(mCore.GetPassName(FrameGraphPassID{ passIndex }));
                emitBarriers(mCore.GetBarriers(passIndex), mBarrierBatches[group], commands);

                resources.mPassNumber = mCore.GetPassNumber(passIndex);

                const TypedPass &pass = mTypedPasses[passIndex];
                const bool draws = pass.ColorCount > 0 || nullptr != pass.Depth.Image;

                if (draws) {
                    beginRendering(passIndex, commands);
                }

                pass.Invoke(pass.Payload, passContext);

                if (draws) {
                    commands.EndRendering();
                }

                commands.EndLabel();
#if VE_PROFILING
                times.EndPass();
#endif
            }

            emitBarriers(finalBarriers, mBarrierBatches[group], commands);
        }

        /** @brief Starts drawing into a pass's attachments, with the viewport and the scissor covering all of them.
         * @param passIndex The pass, which has at least one attachment.
         * @param commands The list to record into. */
        void beginRendering(u32 passIndex, typename B::CommandList &commands) {
            const TypedPass &pass = mTypedPasses[passIndex];
            const std::span declared = colorAttachments(pass);
            const Extent2D extents = declared.empty() ? pass.Depth.Image->Extents : declared.front().Image->Extents;

            std::array<ColorAttachment<typename B::Image>, kMaxColorAttachments> colors;
            DepthAttachment<typename B::Image> depth;
            bool sameSize = true;

            for (usize i = 0; i < declared.size(); ++i) {
                const auto &[image, entryID, options] = declared[i];

                colors[i] = {
                    .Image = image,
                    .Options = options,
                    .Store = mCore.GetStoreOp(passIndex, entryID),
                };
                sameSize = sameSize && extents == Extent2D{ image->Extents };
            }

            if (nullptr != pass.Depth.Image) {
                const auto &[image, entryID, options] = pass.Depth;

                depth = {
                    .Image = image,
                    .Options = options,
                    .Store = mCore.GetStoreOp(passIndex, entryID),
                };
                sameSize = sameSize && extents == Extent2D{ image->Extents };
            }

            if (!sameSize) [[unlikely]] {
                mCore.ReportInvalid(std::format("The pass \"{}\" draws into attachments of different sizes.", GetPassName(FrameGraphPassID{ passIndex })));
            }

            commands.BeginRendering({
                .Extents = extents,
                .Colors = std::span{ std::as_const(colors) }.first(declared.size()),
                .Depth = depth,
            });
            commands.SetViewport({ .Width = static_cast<f32>(extents.Width), .Height = static_cast<f32>(extents.Height) });
            commands.SetScissor({ .Width = extents.Width, .Height = extents.Height });
        }

        /** @brief Returns a pass's color attachments, in the order of the shader's outputs.
         * @param pass The pass, which can still be in its setup function. */
        [[nodiscard]] VE_INLINE std::span<const DeclaredAttachment<ColorAttachmentOptions>> colorAttachments(const TypedPass &pass) const {
            return std::span{ mColorAttachments }.subspan(pass.ColorBegin, pass.ColorCount);
        }

        /** @brief Emits barriers in one call, or does nothing if there are none.
         * @param barriers The planned barriers.
         * @param batch Refilled with the real images and buffers.
         * @param commands The list to record into. */
        void emitBarriers(std::span<const ResourceBarrier> barriers, BarrierBatch<B> &batch, typename B::CommandList &commands) {
            batch.ImageBarriers.clear();
            batch.BufferBarriers.clear();

            for (const ResourceBarrier &barrier : barriers) {
                if (!mEntries[barrier.Entry.Get()].appendBarrier(barrier, batch)) [[unlikely]] {
                    mCore.ReportInvalid(
                        std::format("The resource \"{}\" needs a barrier, but its type has no `AppendBarrier`.", mCore.GetEntryName(barrier.Entry)));
                }
            }

            if (!batch.ImageBarriers.empty() || !batch.BufferBarriers.empty()) {
                commands.EmitBarriers(batch.ImageBarriers, batch.BufferBarriers);
            }
        }

        /** @brief Returns the entry backing a resource version. */
        [[nodiscard]] VE_INLINE const ResourceEntry<B> &entry(FrameGraphResourceID resourceID) const {
            return mEntries[mCore.GetEntryID(resourceID).Get()];
        }

        /** @brief Runs the destructors of every pass payload and resource storage block. The arena memory they
         * occupy is released separately by `ArenaAllocator::Reset`. */
        void runDestructors() {
            for (TypedPass &pass : mTypedPasses) {
                if (nullptr != pass.Destroy) {
                    pass.Destroy(pass.Payload);
                }
            }

            for (ResourceEntry<B> &resourceEntry : mEntries) {
                resourceEntry.destructStorage();
            }
        }

        /** @brief The device every transient is acquired from and sized against. */
        Vulkyrie::Device<B> &mDevice;

        /** @brief Topology, culling, ordering, lifetimes, aliasing and barriers - none of which need a backend. */
        detail::FrameGraphCore mCore;

        /** @brief Per-frame bump allocator backing pass payloads and resource storage. */
        ArenaAllocator mArena;

        /** @brief Scratch: one per group of passes, because groups are recorded at the same time. Refilled for every pass. */
        std::vector<BarrierBatch<B>> mBarrierBatches;

        /** @brief Every resource entry declared this frame, at the same indices as the core's entry states. */
        std::vector<ResourceEntry<B>> mEntries;

        /** @brief Every pass's data and body, indexed by pass id. */
        std::vector<TypedPass> mTypedPasses;

        /** @brief What each pass draws colors into, as the range `TypedPass::ColorBegin` names. */
        std::vector<DeclaredAttachment<ColorAttachmentOptions>> mColorAttachments;
    };

} // namespace Vulkyrie
