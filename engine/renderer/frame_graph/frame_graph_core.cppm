module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.frame_graph.frame_graph:internal.frame_graph_core;

import std;
import :pass_node;
import :resource_node;
import vulkyrie.core.logger;
import vulkyrie.core.types.static_string;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.renderer.common.resource_lifetime;
import vulkyrie.core.types;
import vulkyrie.core.types.handle;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.memory_types;
import vulkyrie.rhi.rendering_types;

namespace Vulkyrie {

    namespace detail {

        /** @brief Everything that `Compile` needs to know about a resource.
         *
         * This is separate from the resource entry for two reasons. `Compile` only has to read a compact array with 24
         * bytes per resource, without loading function pointers that it doesn't need. And because nothing in here
         * depends on the backend, `Compile` doesn't have to be a template. */
        struct EntryState final {
            /** @brief The position of the first pass that uses this resource in the execution order, or `~0U` if no
             * pass uses it. Together with `LastUse`, this is the lifetime that the aliasing plan works with. */
            u32 FirstUse = std::numeric_limits<u32>::max();

            /** @brief The position of the last pass that uses this resource in the execution order, or `~0U` if no pass
             * uses it. */
            u32 LastUse = std::numeric_limits<u32>::max();

            /** @brief The offset that the aliasing plan chose. It is only valid if `IsAliased` is set. */
            u64 AliasOffset = 0;

            /** @brief The block that `AliasOffset` refers to. The plan has one block for each distinct mask of memory
             * types, because resources that need different memory types can't share memory. */
            u32 AliasBlock = 0;

            /** @brief Whether the graph owns this resource. It is false for an import. */
            bool IsTransient = true;

            /** @brief Whether the aliasing plan contains this resource. */
            bool IsAliased = false;

            /** @brief Returns the position that the aliasing plan chose, for resource types whose `Acquire` takes a
             * placement. */
            [[nodiscard]] VE_INLINE ResourcePlacement Placement() const noexcept {
                return ResourcePlacement{ .Offset = AliasOffset, .BlockIndex = AliasBlock, .IsAliased = IsAliased };
            }
        };

        // `Compile` loops over these several times per frame, so they must stay small. If you add a field that makes
        // them larger than 24 bytes, do so deliberately.
        static_assert(sizeof(EntryState) <= 24, "EntryState exceeded its 24-byte budget; see the note above before raising it.");

        /** @brief The part of the frame graph that doesn't depend on the backend. It stores the passes and resources,
         * and does the culling, the execution order, the lifetimes, the aliasing plan and the barriers. It only works
         * with ids and never sees a resource object, an execute function or a backend. It therefore doesn't have to be
         * a template and is only compiled once.
         *
         * This isn't a public API. Each `FrameGraph<B>` owns one, and nothing else uses it. */
        class FrameGraphCore final {
        public:
            /** @brief A new resource: its entry and a handle to its first version. */
            struct DeclaredResource final {
                FrameGraphResourceEntryID EntryID{};
                FrameGraphUntypedHandle Handle{};
            };

            explicit FrameGraphCore(const FrameGraphConfig &config);

            VE_DELETE_MOVE_AND_COPY(FrameGraphCore);

            ~FrameGraphCore() = default;

            // --- Construction ---------------------------------------------------------------------------------

            /** @brief Adds a pass. Its ranges start at the current end of the graph's arrays. */
            [[nodiscard]] PassNode &CreatePassNode(StaticString name);

            /** @brief Creates the entry and the first version of a resource that the graph owns.
             * @param name The name of the resource. Only the pointer is stored.
             * @param producer The pass that creates the resource.
             * @param memory The memory that the resource needs. If `Size` is 0, the resource isn't part of the aliasing
             * plan. This is the case for types without `GetMemoryRequirements`, and for every resource if the backend
             * doesn't support memory aliasing.
             * @returns The entry, and the handle of the creating pass to the first version. */
            [[nodiscard]] DeclaredResource DeclareTransient(StaticString name, FrameGraphPassID producer, const ResourceMemoryRequirements &memory);

            /** @brief Creates the entry and the first version of a resource that the graph doesn't own.
             * @param name The name of the resource. Only the pointer is stored.
             * @param state The usage in which the resource arrives, and the usage in which it must be left.
             * @returns The entry, and a handle to the first version. No pass declared this version. */
            [[nodiscard]] DeclaredResource DeclareImport(StaticString name, const ImportState &state);

            /** @brief Records that a pass creates a resource. */
            void RegisterCreate(PassNode &passNode, FrameGraphResourceID resourceID);

            /** @brief Records a write. If the pass already writes the resource, the two usages are merged. */
            FrameGraphResourceID RegisterWrite(PassNode &passNode, FrameGraphResourceID resourceID, const ResourceUsage &usage);

            /** @brief Registers a read for a pass.
             * @param passNode The pass that reads.
             * @param handle The resource to read.
             * @param usage How the pass reads it.
             * @returns The pass's own handle to the resource. If the pass can't read it, the graph becomes invalid and
             * the handle is empty. */
            [[nodiscard]] FrameGraphUntypedHandle ReadImpl(PassNode &passNode, FrameGraphUntypedHandle handle, const ResourceUsage &usage);

            /** @brief Registers a write for a pass. If the pass didn't create the resource, this produces a new version
             * of it.
             * @param passNode The pass that writes.
             * @param handle The resource to write.
             * @param usage How the pass writes it.
             * @returns The pass's own handle to the new version. If the pass can't write it, the graph becomes invalid
             * and the handle is empty. */
            [[nodiscard]] FrameGraphUntypedHandle WriteImpl(PassNode &passNode, FrameGraphUntypedHandle handle, const ResourceUsage &usage);

            // --- Compilation ----------------------------------------------------------------------------------

            /** @brief Compiles the graph: the culling, the execution order, the lifetimes, the aliasing plan and the
             * barriers. */
            void Compile();

            /** @brief Empties the graph, but keeps the capacity of every vector. */
            void Reset();

            /** @brief Removes every pass from the graph. Only the final barriers remain, and they bring each import
             * directly from its `Initial` into its `Final` state. */
            void DropPasses();

            // --- Mistakes -------------------------------------------------------------------------------------

            /** @brief Reports a mistake in how the graph is used. Debug builds stop here. Release builds mark the graph
             * as invalid until `Reset`, and if several frames in a row are invalid, they only log the first mistake.
             * Several threads may call this at the same time.
             * @param message What is wrong, as a whole sentence that names the pass and the resource. */
            void ReportInvalid(std::string_view message) const;

            /** @brief Reports a pass that uses a handle which its own `Create`, `Read` or `Write` didn't return.
             * @param passNumber The number of the pass, from `GetPassNumber`.
             * @param handle The handle that it used. */
            void ReportUndeclared(u32 passNumber, FrameGraphUntypedHandle handle) const;

            /** @brief Returns whether a resource has any contents when a pass starts. That is the case if another pass
             * wrote it, or if it was imported with contents.
             * @param passNode The pass that is about to use it.
             * @param resourceID The version that the pass is about to use. */
            [[nodiscard]] bool HasContents(const PassNode &passNode, FrameGraphResourceID resourceID) const;

            /** @brief Returns whether an attachment is kept after a pass. It is kept if a later pass uses it, or if the
             * graph doesn't own it. This is only valid after `Compile`.
             * @param passIndex The pass that draws into the attachment. It must not be culled.
             * @param entryID The resource of the attachment. */
            [[nodiscard]] VE_INLINE StoreOp GetStoreOp(u32 passIndex, FrameGraphResourceEntryID entryID) const {
                const EntryState &state = GetEntryState(entryID);

                return !state.IsTransient || state.LastUse > mPassNodes[passIndex].mExecutionIndex ? StoreOp::Store : StoreOp::DontCare;
            }

            /** @brief Returns whether a mistake was reported since the last `Reset`. The passes of such a graph must
             * never reach the GPU. */
            [[nodiscard]] VE_INLINE bool IsInvalid() const noexcept {
                return mIsInvalid.load(std::memory_order_relaxed);
            }

            /** @brief Returns the number of a pass, which is stored in every handle that the pass declares.
             * @param passIndex The index of the pass. */
            [[nodiscard]] VE_INLINE u32 GetPassNumber(u32 passIndex) const noexcept {
                return mImportNumber + 1 + passIndex;
            }

            /** @brief Returns whether a handle refers to a resource of this frame. It doesn't if it is empty, or if it
             * was kept from an earlier frame.
             * @param handle The handle to check. */
            [[nodiscard]] VE_INLINE bool IsFromThisFrame(FrameGraphUntypedHandle handle) const noexcept {
                // The subtraction wraps around for smaller numbers, so this single comparison checks both ends of the
                // range. The id is checked too, because the handle may come from another graph.
                return handle.DeclaredBy - mImportNumber <= mPassNodes.size() && handle.ID.Get() < mResourceNodes.size();
            }

            // --- Queries --------------------------------------------------------------------------------------

            [[nodiscard]] VE_INLINE bool IsCompiled() const noexcept {
                return mCompiled;
            }

            [[nodiscard]] VE_INLINE bool InSetup() const noexcept {
                return mInSetup;
            }

            VE_INLINE void SetInSetup(bool inSetup) noexcept {
                mInSetup = inSetup;
            }

            [[nodiscard]] VE_INLINE std::span<const u32> GetExecutionOrder() const noexcept {
                return mExecutionOrder;
            }

            [[nodiscard]] VE_INLINE const FrameGraphAliasingReport &GetAliasingReport() const noexcept {
                return mAliasingReport;
            }

            [[nodiscard]] VE_INLINE size_t GetPassCount() const noexcept {
                return mPassNodes.size();
            }

            [[nodiscard]] VE_INLINE size_t GetResourceVersionCount() const noexcept {
                return mResourceNodes.size();
            }

            [[nodiscard]] VE_INLINE size_t GetEntryCount() const noexcept {
                return mEntryStates.size();
            }

            /** @brief Returns the state of a resource entry, which `Compile` fills in. */
            [[nodiscard]] VE_INLINE const EntryState &GetEntryState(FrameGraphResourceEntryID entryID) const {
                VASSERT(entryID.IsValid() && entryID.Get() < mEntryStates.size(), "Resource entry ID is out of range.");

                return mEntryStates[entryID.Get()];
            }

            /** @brief Returns the entry that a resource version belongs to. */
            [[nodiscard]] VE_INLINE FrameGraphResourceEntryID GetEntryID(FrameGraphResourceID resourceID) const {
                VASSERT(resourceID.IsValid() && resourceID.Get() < mResourceNodes.size(), "Resource ID is out of range.");

                return mResourceNodes[resourceID.Get()].mResourceEntryID;
            }

            /** @brief Returns the resources that a pass creates. */
            [[nodiscard]] VE_INLINE std::span<const FrameGraphResourceID> GetCreates(u32 passIndex) const {
                const PassNode &pass = mPassNodes[passIndex];

                return { mCreates.data() + pass.mCreateBegin, pass.mCreateCount };
            }

            /** @brief Returns what a pass reads. */
            [[nodiscard]] VE_INLINE std::span<const ResourceAccess> GetReads(u32 passIndex) const {
                const PassNode &pass = mPassNodes[passIndex];

                return { mReads.data() + pass.mReadBegin, pass.mReadCount };
            }

            /** @brief Returns what a pass writes. */
            [[nodiscard]] VE_INLINE std::span<const ResourceAccess> GetWrites(u32 passIndex) const {
                const PassNode &pass = mPassNodes[passIndex];

                return { mWrites.data() + pass.mWriteBegin, pass.mWriteCount };
            }

            /** @brief Returns the barriers that must be recorded before a pass. */
            [[nodiscard]] VE_INLINE std::span<const ResourceBarrier> GetBarriers(u32 passIndex) const {
                const PassNode &pass = mPassNodes[passIndex];

                return { mBarriers.data() + pass.mBarrierBegin, pass.mBarrierCount };
            }

            [[nodiscard]] VE_INLINE const PassNode &GetPassNode(FrameGraphPassID passID) const {
                VASSERT(passID.IsValid() && passID.Get() < mPassNodes.size(), "Pass ID is out of range.");

                return mPassNodes[passID.Get()];
            }

            [[nodiscard]] VE_INLINE const ResourceNode &GetResourceNode(FrameGraphResourceID resourceID) const {
                VASSERT(resourceID.IsValid() && resourceID.Get() < mResourceNodes.size(), "Resource ID is out of range.");

                return mResourceNodes[resourceID.Get()];
            }

            [[nodiscard]] VE_INLINE StaticString GetPassName(FrameGraphPassID passID) const {
                VASSERT(passID.IsValid() && passID.Get() < mPassNames.size(), "Pass ID is out of range.");

                return mPassNames[passID.Get()];
            }

            [[nodiscard]] VE_INLINE StaticString GetResourceName(FrameGraphResourceID resourceID) const {
                VASSERT(resourceID.IsValid() && resourceID.Get() < mResourceNames.size(), "Resource ID is out of range.");

                return mResourceNames[resourceID.Get()];
            }

            /** @brief Returns the name of a resource. All of its versions have the same name.
             * @param entryID The resource to look up. */
            [[nodiscard]] VE_INLINE StaticString GetEntryName(FrameGraphResourceEntryID entryID) const {
                VASSERT(entryID.IsValid() && entryID.Get() < mLatestVersionOfEntry.size(), "Resource entry ID is out of range.");

                return GetResourceName(mLatestVersionOfEntry[entryID.Get()]);
            }

            /** @brief Returns the request that the transient pool needs to acquire a resource. This is only valid after
             * `Compile`.
             * @param entryID The resource to look up.
             * @returns When the resource is in use, and how its last pass uses it. */
            [[nodiscard]] VE_INLINE TransientRequest GetTransientRequest(FrameGraphResourceEntryID entryID) const {
                const EntryState &state = mEntryStates[entryID.Get()];

                return TransientRequest{ .Lifetime = { .FirstUse = state.FirstUse, .LastUse = state.LastUse }, .FinalUsage = mCurrentUsages[entryID.Get()] };
            }

            /** @brief Returns the barriers that must be recorded after the last pass. They bring every import into the
             * `Final` state of its `ImportState`. */
            [[nodiscard]] VE_INLINE std::span<const ResourceBarrier> GetFinalBarriers() const {
                return std::span{ mBarriers }.subspan(mFinalBarrierBegin);
            }

            /** @brief Returns how many passes the graph has. All values are 0 until `Compile`. */
            [[nodiscard]] VE_INLINE FrameGraphStatistics GetStatistics() const noexcept {
                return mStats;
            }

            /** @brief Returns the compiled graph as a GraphViz DOT document. */
            [[nodiscard]] std::string ToDot() const;

            /** @brief Asserts that all accesses of a pass are next to each other in the graph's arrays. That is always
             * the case if the setup function of one pass ends before the next one starts. */
            void AssertContiguousRanges(const PassNode &passNode) const;

        private:
            /** @brief An imported resource and its states. */
            struct Import final {
                FrameGraphResourceEntryID EntryID{};
                ImportState State{};
            };

            /** @brief Adds a new version of a resource, which becomes its latest one. */
            [[nodiscard]] FrameGraphResourceID createResourceNode(StaticString name, FrameGraphResourceEntryID entryID, FrameGraphPassID producer);

            /** @brief Records a read. If the pass already reads the resource, the two usages are merged.
             * @param usage How the pass reads it. It is empty for a read that only puts two passes in order. */
            FrameGraphResourceID registerRead(PassNode &passNode, FrameGraphResourceID resourceID, const ResourceUsage &usage);

            /** @brief Adds the next version of a resource, which puts the two passes that write it in order. */
            [[nodiscard]] FrameGraphResourceID createNextVersion(FrameGraphResourceID resourceID, FrameGraphPassID producer);

            /** @brief Checks whether a pass may read or write a resource through a handle, and reports the reason if it
             * may not.
             * @param passNode The pass that uses the handle.
             * @param handle The handle. It must refer to the latest version of a resource in this frame. */
            [[nodiscard]] bool checkUsable(const PassNode &passNode, FrameGraphUntypedHandle handle) const;

            /** @brief Returns whether a pass creates the given resource. It only searches the resources that the pass
             * creates. */
            [[nodiscard]] bool passCreatesResource(const PassNode &passNode, FrameGraphResourceID resourceID) const;

            /** @brief Merges a second access of a pass to the same resource into the first one, and reports an error if
             * they contradict each other.
             *
             * The stages and the kinds of access are combined. The queue and the layout can't be combined, because a
             * pass runs on a single queue, and an image is in a single layout during a pass. The second access must
             * therefore have the same queue, and either the same layout or none.
             * @param passID The pass, for the error message.
             * @param resourceID The resource, for the error message.
             * @param target The first access, which receives the result.
             * @param addition The second access. */
            void mergeUsage(FrameGraphPassID passID, FrameGraphResourceID resourceID, ResourceUsage &target, const ResourceUsage &addition) const;

            void computeReferenceCounts();
            void cullUnreferencedPasses();
            void buildExecutionOrder();
            void computeResourceLifetimes();
            void buildAliasingPlan();
            void buildBarriers();

            /** @brief A transient resource in the aliasing plan, and the position that it was given. */
            struct AliasCandidate {
            public:
                u32 EntryIndex{ 0 };
                u64 Size{ 0 };
                u64 Alignment{ 1 };
                u32 FirstUse{ 0 };
                u32 LastUse{ 0 };
                u64 Offset{ 0 };

                /** @brief The memory types that this resource can use. Each distinct mask gets its own block. */
                u32 MemoryTypeBits{ 0 };

                /** @brief The index of the block that contains this resource. */
                u32 BlockIndex{ 0 };
            };

            /** @brief Every pass of this frame, indexed by `FrameGraphPassID`. */
            std::vector<PassNode> mPassNodes;

            /** @brief Every resource version of this frame, indexed by `FrameGraphResourceID`. */
            std::vector<ResourceNode> mResourceNodes;

            /** @brief The state of every resource entry, indexed by `FrameGraphResourceEntryID`. The resource objects
             * are in `FrameGraph<B>`, with the same indices. */
            std::vector<EntryState> mEntryStates;

            /** @brief Every imported resource of this frame. */
            std::vector<Import> mImports;

            /** @brief The resources that the passes create. The range of a pass starts at `PassNode::mCreateBegin`. */
            std::vector<FrameGraphResourceID> mCreates;

            /** @brief What the passes read. The range of a pass starts at `PassNode::mReadBegin`. */
            std::vector<ResourceAccess> mReads;

            /** @brief What the passes write. The range of a pass starts at `PassNode::mWriteBegin`. */
            std::vector<ResourceAccess> mWrites;

            /** @brief The barriers to record before each pass, followed by the final ones. The range of a pass starts
             * at `PassNode::mBarrierBegin`. `Compile` fills this in. */
            std::vector<ResourceBarrier> mBarriers;

            /** @brief The remaining passes in the order in which they run, as indices into `mPassNodes`. */
            std::vector<u32> mExecutionOrder;

            /** @brief Used for culling. It contains the resource versions that nobody uses and whose producers haven't
             * been checked yet. */
            std::vector<FrameGraphResourceID> mCullWorklist;

            /** @brief The current usage of each resource while the barriers are built, indexed by entry. After
             * `Compile`, it is the last usage of the resource, which `GetTransientRequest` returns, so it must be kept
             * until `Reset`. */
            std::vector<ResourceUsage> mCurrentUsages;

            /** @brief Used while the barriers are built. It contains one element for each resource that the current
             * pass uses, with everything that the pass does with it. */
            std::vector<std::pair<u32, ResourceUsage>> mPassUsages;

            /** @brief The latest version of each resource, indexed by entry. A handle to any other version is stale, so
             * detecting one needs no search. `buildExecutionOrder` explains why the execution order relies on this. */
            std::vector<FrameGraphResourceID> mLatestVersionOfEntry;

            /** @brief The transient resources in the aliasing plan, grouped by memory types, with the largest ones
             * first. */
            std::vector<AliasCandidate> mAliasCandidates;

            /** @brief The resources that are already placed in the current block, in the order of their offsets. These
             * are indices into `mAliasCandidates`. Because of the order, the search for a gap can stop early. */
            std::vector<u32> mAliasPlacements;

            /** @brief How the number of live bytes changes at each position in the execution order. Adding up these
             * values gives the peak of a block. */
            std::vector<i64> mAliasLiveDelta;

            /** @brief For each resource in the plan, the resources that used its memory before it. Its first barrier
             * must wait for all of them and not only for the most recent one, because nothing orders them relative to
             * each other. */
            std::vector<FrameGraphResourceEntryID> mAliasPredecessors;

            /** @brief The range of each resource in `mAliasPredecessors`, indexed by entry. */
            std::vector<u32> mAliasPredecessorBegin;
            std::vector<u32> mAliasPredecessorCount;

            /** @brief The names. They are in separate arrays, because compiling and recording never read them. */
            std::vector<StaticString> mPassNames;
            std::vector<StaticString> mResourceNames;

            FrameGraphAliasingReport mAliasingReport;

            FrameGraphStatistics mStats{};

            /** @brief Where the final barriers start in `mBarriers`. */
            usize mFinalBarrierBegin{ 0 };

            /** @brief The number that the handles of this frame's imports have. The passes of the frame have the
             * numbers after it. It is never 0, because that means an empty handle. */
            u32 mImportNumber{ 1 };

            bool mCompiled{ false };
            bool mInSetup{ false };

            /** @brief Whether the previous frame was invalid. If so, this frame's mistakes aren't logged again. */
            bool mWasInvalid{ false };

            /** @brief Whether a mistake was reported. It is atomic and mutable, because passes that are recorded at the
             * same time report mistakes through a const graph. */
            mutable std::atomic<bool> mIsInvalid{ false };
        };

    } // namespace detail

} // namespace Vulkyrie
