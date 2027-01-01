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

// These modules are private. Nothing in them is exported.
export import :internal.frame_graph_core;

export namespace Vulkyrie {

    /** @brief A directed acyclic graph of rendering passes and the resources that they use.
     *
     * - `AddPass` declares a pass and the resources that it uses.
     * - `Compile` removes everything that can't affect the frame, and works out the resource lifetimes and the
     *   barriers.
     * - `Execute` or `RecordParallel` records the remaining passes into command lists, in the order in which they were
     *   added.
     * - `Reset` empties the graph but keeps its memory, so a graph that is rebuilt in every frame soon stops
     *   allocating.
     *
     * This class is the part that depends on the backend. It owns the frame arena, the resource objects and the
     * functions of the passes, and turns the plan into `Acquire` calls and recorded commands. Everything that only
     * works with ids, such as culling, the lifetimes, the aliasing plan and the barriers, is in
     * `detail::FrameGraphCore`. That class isn't a template, so it is only compiled once.
     *
     * @tparam B The renderer backend that the graph acquires resources from. */
    template <RendererBackend B> class FrameGraph final {
        struct TypedPass;

    public:
        /** @brief Creates a graph that is sized for the expected workload of a frame.
         * @param device The device that the graph acquires resources from.
         * @param config How much memory to reserve. These values aren't limits. If they are too small, the graph only
         * needs a few more frames until it stops allocating. */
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

        /** @brief Declares what a single pass does with resources. The setup function of a pass receives it, and uses
         * it to create resources and to declare reads and writes. The graph knows nothing else about the dependencies
         * of the pass. */
        class Builder final {
            friend class FrameGraph;

        public:
            Builder() = delete;

            VE_DELETE_MOVE_AND_COPY(Builder);

            ~Builder() = default;

            /** @brief Declares a new transient resource that the graph owns and that this pass writes first. The
             * resource isn't acquired here. `Compile` works out its lifetime, and recording acquires it from the
             * transient pool before the first pass runs.
             *
             * Creating a resource also declares a write to it. `builder.Write(builder.Create<T>(...))` therefore does
             * the same as `Create` alone, and still counts as a single output for culling.
             *
             * @tparam T The resource type.
             * @param name The name of the resource. It must be a string literal. For a name that varies, use an element
             * from a table of literals, such as `MIP_NAMES[level]`.
             * @param descriptor The descriptor of the resource.
             * @param usage How this pass writes the resource. Without a usage, there is no barrier.
             * @returns A typed handle to the new resource. */
            template <FrameGraphResourceType<B> T>
            [[nodiscard]] FrameGraphHandle<T> Create(StaticString name, const typename T::Descriptor &descriptor, const ResourceUsage &usage = {}) {
                const FrameGraphUntypedHandle handle = mFrameGraph.template declareTransient<T>(name, descriptor, mPassNode.GetPassID());

                mFrameGraph.mCore.RegisterCreate(mPassNode, handle.ID);
                (void)mFrameGraph.mCore.RegisterWrite(mPassNode, handle.ID, usage);

                return FrameGraphHandle<T>{ handle };
            }

            /** @brief Makes the pass draw into an image. This also declares the write, so no separate `Write` is
             * needed.
             *
             * The graph calls `BeginRendering` and `EndRendering` around the execute function, and sets the viewport
             * and the scissor to the whole image. The first call is for output 0 of the shader, the second one for
             * output 1, and so on.
             * @tparam T The resource type.
             * @param handle The image to draw into. All attachments of a pass must have the same size.
             * @param options What the image contains at the start.
             * @returns This pass's own handle to the new version, as `Write` returns it. It is empty if the graph is
             * invalid. */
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

            /** @brief Makes the pass test and write depth in an image. Apart from that, it works like
             * `AddColorAttachment`. A pass can have at most one depth attachment.
             * @tparam T The resource type.
             * @param handle The depth image. It must have the same size as the color attachments.
             * @param options What the image contains at the start.
             * @returns This pass's own handle to the new version, as `Write` returns it. It is empty if the graph is
             * invalid. */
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

            /** @brief Declares that the pass reads a resource.
             * @tparam T The resource type.
             * @param handle The resource to read.
             * @param usage How this pass reads it. The graph adds a barrier when the usage changes.
             * @returns This pass's own handle to the same version. The execute function must use this one. It is empty
             * if the graph is invalid. */
            template <typename T> [[nodiscard]] FrameGraphHandle<T> Read(FrameGraphHandle<T> handle, const ResourceUsage &usage = {}) {
                return FrameGraphHandle<T>{ mFrameGraph.mCore.ReadImpl(mPassNode, handle, usage) };
            }

            /** @brief Declares that the pass writes a resource. If this pass didn't create the resource, the write
             * produces a new version of it. The pass then depends on the current version, which puts all passes that
             * modify the same resource in a fixed order.
             * @tparam T The resource type.
             * @param handle The resource to write.
             * @param usage How this pass writes it.
             * @returns This pass's own handle to the new version. The execute function must use this one, and the old
             * handle must not be used anymore. It is empty if the graph is invalid. */
            template <typename T> [[nodiscard]] FrameGraphHandle<T> Write(FrameGraphHandle<T> handle, const ResourceUsage &usage = {}) {
                return FrameGraphHandle<T>{ mFrameGraph.mCore.WriteImpl(mPassNode, handle, usage) };
            }

            /** @brief Marks the pass as having side effects, so that it is never culled. Use this for a pass whose
             * result isn't used by another pass in the graph, such as presenting, reading data back to the CPU, or
             * changing anything outside of the graph.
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

            /** @brief Declares the write of an attachment. Reports an error if the attachment should keep its old
             * contents but has none. */
            template <typename T> [[nodiscard]] FrameGraphHandle<T> writeAttachment(FrameGraphHandle<T> handle, const ResourceUsage &usage, LoadOp load) {
                // `Write` reports an error if the handle is empty or comes from an earlier frame.
                if (LoadOp::Load == load && mFrameGraph.mCore.IsFromThisFrame(handle) && !mFrameGraph.mCore.HasContents(mPassNode, handle.ID)) [[unlikely]] {
                    reportAttachment("loads an attachment that nothing has drawn into. Use `Clear` or `DontCare`");
                }

                return Write(handle, usage);
            }

            /** @brief Reports a mistake with an attachment.
             * @param mistake What the pass does wrong. The message puts the name of the pass in front of it. It must
             * not end with a period. */
            void reportAttachment(std::string_view mistake) const {
                mFrameGraph.mCore.ReportInvalid(std::format("The pass \"{}\" {}.", mFrameGraph.GetPassName(mPassNode.GetPassID()), mistake));
            }
        };

        /** @brief The type of every execute function. It is a plain function pointer and never a closure. */
        template <typename TPassData> using ExecuteFn = void (*)(const TPassData &, FrameGraphPassContext<B> &);

        /** @brief Adds a pass to the graph.
         *
         * The setup function runs immediately and uses the `Builder` to declare the resources of the pass. The execute
         * function runs later, during `Execute` or `RecordParallel`. It receives the pass data and the pass context,
         * which contains the command list, the device, and the resources behind the handles in the pass data.
         *
         * The execute function **must not capture** anything, because it has to convert to a plain function pointer.
         * Put everything that it needs into `TPassData`. There are two reasons for this rule:
         * - `RecordParallel` runs several execute functions at the same time. A captured reference to shared state
         *   would be a data race that the graph can't detect.
         * - The execute function runs after the code that added the pass has returned. A captured reference could then
         *   point to something that no longer exists.
         *
         * @tparam TPassData The data that the setup function fills in and the execute function reads.
         * @tparam TSetup Callable as `setup(Builder &, TPassData &)`. It runs immediately and is never stored, so it
         * may capture anything.
         * @tparam TExecute Convertible to `void (*)(const TPassData &, FrameGraphPassContext<B> &)`.
         * @param name The name of the pass. It must be a string literal. For a name that varies, use an element from a
         * table of literals, such as `CASCADE_NAMES[cascade]`.
         * @param setup The setup function.
         * @param execute The execute function.
         * @returns A reference to the pass data, which is valid until the next `Reset`. If the pass can't be added, the
         * graph becomes invalid and this is a default-constructed object. */
        template <typename TPassData, FrameGraphSetupFn<Builder, TPassData> TSetup, FrameGraphExecuteFn<TPassData, B> TExecute>
        const TPassData &AddPass(StaticString name, TSetup &&setup, TExecute &&execute) {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            static_assert(std::is_convertible_v<std::decay_t<TExecute>, ExecuteFn<TPassData>>,
                          "A frame graph execute function must not capture: it has to convert to a plain function pointer. Put everything the pass needs in "
                          "TPassData instead. Captured state is a data race under RecordParallel, and can dangle by the time the frame executes.");

            // A pass that is added inside another one would mix up the resources of both. A pass that is added after
            // `Compile` would never run.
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

            // The execute function is a pointer, so the block only needs a destructor if the pass data has one.
            if constexpr (!std::is_trivially_destructible_v<TPassData>) {
                typed.Destroy = [](void *p) { std::destroy_at(static_cast<Payload *>(p)); };
            }

            mTypedPasses.push_back(typed);

            mCore.SetInSetup(true);
            Builder builder{ *this, passNode, mTypedPasses.back() };
            setup(builder, payload->Data);
            mCore.SetInSetup(false);

            // The following function is only used for assertions in Debug builds.
#if defined(VE_DEBUG)
            mCore.AssertContiguousRanges(passNode);
#endif

            return payload->Data;
        }

        /** @brief Adds a resource to the graph that the graph doesn't own. The graph orders its passes and adds its
         * barriers, but never acquires it. A pass that writes it always counts as having side effects. `GetDescriptor`
         * returns an empty descriptor for it.
         * @tparam T The resource type.
         * @param name The name of the resource. It must be a string literal. `AddPass` explains how to use names that
         * vary.
         * @param resource The existing resource object, which is moved into the graph.
         * @param state The usage in which the resource arrives, and the usage in which the graph must leave it.
         * @returns A typed handle to the imported resource. It is empty after `Compile`, because nothing can be
         * imported anymore. */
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

        /** @brief Analyzes the graph. It removes unused passes and works out the resource lifetimes and the barriers of
         * each pass. If the backend supports memory aliasing, it also plans which transient resources share memory.
         * Call it once per frame. `Reset` starts the next frame. */
        void Compile() {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            // The graph was already compiled, so there is nothing to do.
            if (mCore.IsCompiled()) {
                return;
            }

            VE_PROFILE_SCOPE("Frame graph - Compile");

            mCore.Compile();
        }

        /** @brief Records every remaining pass into a single command list, on the calling thread.
         * @param frame The frame in flight to record into.
         * @returns False if no pass is drawn, either because the graph is invalid or because a texture or buffer
         * couldn't be created. Submit the frame anyway, because its command lists still bring every import into its
         * `Final` state. For an invalid graph, they contain nothing else, even if something was recorded into them
         * before. */
        [[nodiscard]] bool Execute(FrameContext<B> &frame) {
            return record(frame, 1);
        }

        /** @brief Records the same commands as `Execute`, but splits them over several command lists, which the threads
         * of the job system fill at the same time. `FrameContext::Lists` returns the lists in the order of the passes.
         * @param frame The frame in flight to record into. Its worker count is the maximum number of lists.
         * @returns The same as `Execute`. */
        [[nodiscard]] bool RecordParallel(FrameContext<B> &frame) {
            return record(frame, std::clamp(static_cast<u32>(mCore.GetExecutionOrder().size()), 1U, frame.GetWorkerCount()));
        }

        /** @brief Empties the graph for the next frame. The destructors of the pass data and the resources run, but all
         * memory is kept, so the next frame doesn't have to allocate. */
        void Reset() {
            runDestructors();

            mCore.Reset();

            // clear() keeps the capacity of every vector, and the arena keeps its chunks. The next frame therefore
            // doesn't allocate.
            mEntries.clear();
            mTypedPasses.clear();
            mColorAttachments.clear();

            mArena.Reset();
        }

        /** @brief Returns the resource object that a handle refers to.
         *
         * It is const, and there is deliberately no version that isn't. `Acquire` is a non-const function of every
         * resource type, so no code outside of the graph can acquire a resource. Execute functions don't use this
         * function. They receive a `FrameGraphResources<B>` instead.
         * @tparam T The resource type. Debug builds check that it matches the resource.
         * @param handle The resource to look up.
         * @returns The resource. If the handle is empty or from an earlier frame, the graph becomes invalid and this is
         * a default-constructed object. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] const T &GetResource(FrameGraphHandle<T> handle) const {
            if (!mCore.IsFromThisFrame(handle)) [[unlikely]] {
                mCore.ReportInvalid("`GetResource` got a handle that is empty or from an earlier frame.");

                static const T empty{};
                return empty;
            }

            return entry(handle.ID).template GetResource<T>();
        }

        /** @brief Returns the descriptor that a resource was declared with.
         * @tparam T The resource type.
         * @param handle The resource to look up.
         * @returns The descriptor. If the handle is empty or from an earlier frame, the graph becomes invalid and this
         * is a default-constructed object. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] const typename T::Descriptor &GetDescriptor(FrameGraphHandle<T> handle) const {
            if (!mCore.IsFromThisFrame(handle)) [[unlikely]] {
                mCore.ReportInvalid("`GetDescriptor` got a handle that is empty or from an earlier frame.");

                static const typename T::Descriptor empty{};
                return empty;
            }

            return entry(handle.ID).template GetDescriptor<T>();
        }

        /** @brief Returns the indices of the remaining passes in the order in which they run. It is empty until
         * `Compile`. */
        [[nodiscard]] VE_INLINE std::span<const u32> GetExecutionOrder() const {
            return mCore.GetExecutionOrder();
        }

        /** @brief Returns how much memory the aliasing plan saves. It is valid after `Compile`. All values are 0 if the
         * backend doesn't support memory aliasing, because there is no plan then. */
        [[nodiscard]] VE_INLINE const FrameGraphAliasingReport &GetAliasingReport() const {
            return mCore.GetAliasingReport();
        }

        /** @brief Returns the frame arena, to check how much memory it uses and how often it has grown.
         *
         * It is deliberately const. The arena contains the pass data and the resources, and isn't thread-safe. If an
         * execute function could allocate from it, `RecordParallel` would cause a data race. */
        [[nodiscard]] VE_INLINE const ArenaAllocator &GetFrameArena() const {
            return mArena;
        }

        /** @brief Returns the number of passes that were added in this frame, including culled ones. */
        [[nodiscard]] VE_INLINE size_t GetPassCount() const {
            return mCore.GetPassCount();
        }

        /** @brief Returns the number of resource versions that were declared in this frame. */
        [[nodiscard]] VE_INLINE size_t GetResourceVersionCount() const {
            return mCore.GetResourceVersionCount();
        }

        /** @brief Returns a pass by its index, for tools and tests.
         * @param passID The pass to look up. */
        [[nodiscard]] VE_INLINE const PassNode &GetPassNode(FrameGraphPassID passID) const {
            return mCore.GetPassNode(passID);
        }

        /** @brief Returns a resource version by its id, for tools and tests.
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

        /** @brief Returns the compiled graph as a GraphViz DOT document. Passes are boxes, resource versions are
         * ellipses, culled nodes are gray, and edges are labeled with the access. `dot -Tpng` and the frame graph view
         * of the editor can display it.
         * @returns The DOT source. */
        [[nodiscard]] std::string ToDot() const {
            return mCore.ToDot();
        }

        /** @brief Returns how many passes the graph has. The values are 0 until `Compile`, and then don't change until
         * `Reset`. */
        [[nodiscard]] VE_INLINE FrameGraphStatistics GetStatistics() const {
            return mCore.GetStatistics();
        }

    private:
        friend class Builder;

        /** @brief How a pass uses its attachments. This always includes reading them, because blending, the depth test
         * and `LoadOp::Load` read the image. */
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

        /** @brief An attachment of a pass, as the pass declared it.
         * @tparam TOptions `ColorAttachmentOptions` or `DepthAttachmentOptions`. */
        template <typename TOptions> struct DeclaredAttachment final {
        public:
            /** @brief Points to the image inside the resource object, which is in the frame arena, so it stays valid
             * until `Reset`. The image itself is only filled in when recording starts. */
            const typename B::Image *Image{ nullptr };

            /** @brief The resource of the image. It is needed to decide whether the image must be kept after the pass.
             */
            FrameGraphResourceEntryID Entry{};

            TOptions Options{};
        };

        /** @brief The data that a pass stores in the arena: its pass data and its execute function. */
        template <typename TPassData> struct PassPayload final {
        public:
            explicit PassPayload(ExecuteFn<TPassData> execute)
                : Execute(execute) {
            }

            /** @brief The setup function fills this in, and the execute function reads it. */
            TPassData Data{};

            /** @brief The execute function. It is a pointer and never a closure, as `AddPass` explains. */
            ExecuteFn<TPassData> Execute;
        };

        /** @brief The part of a pass that depends on its types, in an array that is indexed by pass id. It is separate
         * from `PassNode`, because culling, the lifetimes and the barriers never read it, and it would only take up
         * space in the cache. */
        struct TypedPass final {
        public:
            /** @brief The range of this pass in `mColorAttachments`. */
            u32 ColorBegin{ 0 };
            u32 ColorCount{ 0 };

            /** @brief The depth attachment. It has no image if the pass doesn't use depth. */
            DeclaredAttachment<DepthAttachmentOptions> Depth{};

            void *Payload = nullptr;
            void (*Invoke)(void *payload, FrameGraphPassContext<B> &passContext) = nullptr;

            /** @brief Destroys the pass data. It is null if the data doesn't need a destructor. */
            void (*Destroy)(void *payload) = nullptr;
        };

        /** @brief Declares a resource that the graph owns. It creates the object in the arena and the entry in the
         * core.
         * @param name The name of the resource. Only the pointer is stored.
         * @param descriptor The descriptor of the resource.
         * @param producer The pass that creates the resource.
         * @returns The handle of that pass to the first version. */
        template <FrameGraphResourceType<B> T>
        [[nodiscard]] FrameGraphUntypedHandle declareTransient(StaticString name, const typename T::Descriptor &descriptor, FrameGraphPassID producer) {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);

            using Storage = FrameGraphResourceStorage<T>;
            auto *storage = mArena.template Emplace<Storage>(descriptor, T{});

            ResourceMemoryRequirements memory{};

            // Only a backend that supports memory aliasing needs the memory requirements.
            if constexpr (B::kHasMemoryAliasing && HasMemoryRequirements<T, B>) {
                memory = storage->Resource.GetMemoryRequirements(storage->Descriptor, mDevice);
            }

            const auto declared = mCore.DeclareTransient(name, producer, memory);

            VASSERT(declared.EntryID.Get() == mEntries.size(), "Frame graph entry arrays fell out of step with the core's entry states.");

            mEntries.push_back(ResourceEntry<B>::template create<T>(storage));

            return declared.Handle;
        }

        /** @brief Acquires one resource.
         *
         * There are two kinds of aliasing. With the `TransientRequest`, `TransientPool` can use a whole resource again
         * for another one, which works on every backend. The `ResourcePlacement` is the position that the graph's own
         * plan gave the resource inside a shared block of memory. It is only set if the backend supports memory
         * aliasing. Otherwise, the resource type allocates its own memory.
         * @param entryID The resource to acquire. It must not be an import, because those already exist.
         * @param context The device and the frame. */
        VE_INLINE void acquireEntry(FrameGraphResourceEntryID entryID, const FrameGraphContext<B> &context) {
            const detail::EntryState &state = mCore.GetEntryState(entryID);
            const ResourcePlacement placement = B::kHasMemoryAliasing ? state.Placement() : ResourcePlacement{};

            mEntries[entryID.Get()].acquireResource(mCore.GetTransientRequest(entryID), placement, context);
        }

        /** @brief Records the whole graph into `groupCount` command lists.
         * @param frame The frame in flight to record into.
         * @param groupCount How many groups of consecutive passes to split the graph into. Each group gets its own
         * list.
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

            // A pass of an invalid graph may contain an empty handle, so none of its passes may run.
            if (!mCore.IsInvalid() && acquireTransients(frame)) [[likely]] {
#if VE_PROFILING
                const std::span<const u32> order = mCore.GetExecutionOrder();

                mDevice.GetPassTimer().BeginFrame(
                    static_cast<u32>(order.size()), groupCount, [this, order](u32 index) { return mCore.GetPassName(FrameGraphPassID{ order[index] }); });
#endif

                ParallelFor(groupCount, 1, [this, &frame, groupCount](u32 group) { recordGroup(frame, group, groupCount); });

                // An execute function may have used a resource that its pass didn't declare. The barriers are then
                // wrong for the recorded commands.
                if (!mCore.IsInvalid()) [[likely]] {
                    return true;
                }

                mDevice.Transients().DropFrame();
#if VE_PROFILING
                mDevice.GetPassTimer().DropFrame();
#endif
            }

            // Record only the final barriers, into a list that contains no commands of the invalid graph.
            if (mCore.IsInvalid()) {
                frame.BeginFrame(frame.GetFrameIndex());
            }

            mCore.DropPasses();
            recordGroup(frame, 0, 1);

            return false;
        }

        /** @brief Acquires every transient resource. This runs on the calling thread, because the pool has no lock.
         * @param frame The frame in flight to acquire them for.
         * @returns False if one of them couldn't be created. */
        [[nodiscard]] bool acquireTransients(FrameContext<B> &frame) {
            const FrameGraphContext<B> context{ mDevice, frame };

            // Acquire them in the order of their first use. The pool tells each resource how its image was last used,
            // and that may have been by an earlier pass of this frame.
            for (const u32 passIndex : mCore.GetExecutionOrder()) {
                for (const FrameGraphResourceID resourceID : mCore.GetCreates(passIndex)) {
                    acquireEntry(mCore.GetEntryID(resourceID), context);
                }
            }

            return !mDevice.Transients().Failed();
        }

        /** @brief Records one group of consecutive passes into the frame's list number `group`. The last group also
         * records the final barriers. Several groups are recorded at the same time, so a group may only write to its
         * own list and its own barrier batch.
         * @param frame The frame in flight to record into.
         * @param group The index of the group.
         * @param groupCount The number of groups. */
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

                // The label also includes the barriers, like the measured time, because waiting for them is part of the
                // cost of the pass.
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

        /** @brief Starts to draw into the attachments of a pass. The viewport and the scissor cover the whole
         * attachments.
         * @param passIndex The pass, which must have at least one attachment.
         * @param commands The command list to record into. */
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

        /** @brief Returns the color attachments of a pass, in the order of the shader outputs.
         * @param pass The pass. Its setup function may still be running. */
        [[nodiscard]] VE_INLINE std::span<const DeclaredAttachment<ColorAttachmentOptions>> colorAttachments(const TypedPass &pass) const {
            return std::span{ mColorAttachments }.subspan(pass.ColorBegin, pass.ColorCount);
        }

        /** @brief Records all given barriers with a single call. It does nothing if there are none.
         * @param barriers The planned barriers.
         * @param batch Filled with the barriers for the real images and buffers. Its old contents are replaced.
         * @param commands The command list to record into. */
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

        /** @brief Returns the entry that a resource version belongs to. */
        [[nodiscard]] VE_INLINE const ResourceEntry<B> &entry(FrameGraphResourceID resourceID) const {
            return mEntries[mCore.GetEntryID(resourceID).Get()];
        }

        /** @brief Runs the destructors of all pass data and resources. `ArenaAllocator::Reset` frees their memory
         * afterwards. */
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

        /** @brief The device that transient resources are acquired from. */
        Vulkyrie::Device<B> &mDevice;

        /** @brief The part of the graph that doesn't depend on the backend: the passes and resources, culling, the
         * execution order, the lifetimes, the aliasing plan and the barriers. */
        detail::FrameGraphCore mCore;

        /** @brief The bump allocator for the pass data and the resources of a frame. */
        ArenaAllocator mArena;

        /** @brief Temporary lists of barriers, which are refilled for every pass. Each group of passes has its own,
         * because groups are recorded at the same time. */
        std::vector<BarrierBatch<B>> mBarrierBatches;

        /** @brief Every resource entry of this frame, with the same indices as the entry states in the core. */
        std::vector<ResourceEntry<B>> mEntries;

        /** @brief The data and the execute function of every pass, indexed by pass id. */
        std::vector<TypedPass> mTypedPasses;

        /** @brief The color attachments of all passes. `TypedPass::ColorBegin` is the start of a pass's range in here.
         */
        std::vector<DeclaredAttachment<ColorAttachmentOptions>> mColorAttachments;
    };

} // namespace Vulkyrie
