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

        /** @brief Everything `Compile` needs to know about one resource entry, with none of the type erasure.
         *
         * Split out of the entry itself so the compile walks scan a packed 24-byte POD instead of dragging
         * trampoline pointers through cache for data they never read - and, more importantly, so the whole compile
         * pipeline can stay non-template while the resource objects it plans for are backend-typed. */
        struct EntryState final {
            /** @brief Execution-order position of the first pass that touches this resource, or `~0U` if unused.
             * Together with `LastUse` this is the interval the aliasing allocator packs. */
            u32 FirstUse = std::numeric_limits<u32>::max();

            /** @brief Execution-order position of the last pass that touches this resource, or `~0U` if unused. */
            u32 LastUse = std::numeric_limits<u32>::max();

            /** @brief Offset the byte-packing aliasing plan assigned; meaningful only when `IsAliased` is set. */
            u64 AliasOffset = 0;

            /** @brief Which block of the aliasing plan `AliasOffset` is an offset into. The plan packs one block
             * per distinct memory-type mask, because an allocation is made from one memory type and two resources
             * that cannot share a memory type cannot share bytes. */
            u32 AliasBlock = 0;

            /** @brief Whether the graph owns this resource's lifetime, as opposed to it being imported. */
            bool IsTransient = true;

            /** @brief Whether the aliasing plan placed this resource. */
            bool IsAliased = false;

            /** @brief Returns where the byte-packing plan put this resource, for types taking the placed `Acquire`. */
            [[nodiscard]] VE_INLINE ResourcePlacement Placement() const noexcept {
                return ResourcePlacement{ .Offset = AliasOffset, .BlockIndex = AliasBlock, .IsAliased = IsAliased };
            }
        };

        // 24 bytes, which is what makes the compile walks cheap to scan. Growing past this should be a deliberate
        // decision, not a side effect of adding a field.
        static_assert(sizeof(EntryState) <= 24, "EntryState exceeded its 24-byte budget; see the note above before raising it.");

        /** @brief The backend-agnostic half of a frame graph: topology, culling, ordering, lifetimes, the aliasing
         * plan and the barrier batches. Works entirely in ids - it never sees a resource object, a pass body or a
         * backend, which is what lets it stay a single non-template translation unit instead of being instantiated
         * once per backend.
         *
         * Not a public API. `FrameGraph<B>` owns one of these and is the only thing that talks to it. */
        class FrameGraphCore final {
        public:
            /** @brief One newly declared resource: the entry backing it and a handle to its first version. */
            struct DeclaredResource final {
                FrameGraphResourceEntryID EntryID{};
                FrameGraphUntypedHandle Handle{};
            };

            explicit FrameGraphCore(const FrameGraphConfig &config);

            VE_DELETE_MOVE_AND_COPY(FrameGraphCore);

            ~FrameGraphCore() = default;

            // --- Construction ---------------------------------------------------------------------------------

            /** @brief Appends a pass node whose access ranges start at the current end of the graph-level arrays. */
            [[nodiscard]] PassNode &CreatePassNode(StaticString name);

            /** @brief Creates the entry and the first version of a resource that the graph owns.
             * @param name A human-readable identifier, stored by pointer.
             * @param producer The pass that creates the resource.
             * @param memory What the resource needs in the memory plan. A `Size` of zero keeps it out of the plan, as for a type
             * without `GetMemoryRequirements`, and everything on a backend that doesn't share memory.
             * @returns The entry, and the creating pass's handle to the first version. */
            [[nodiscard]] DeclaredResource DeclareTransient(StaticString name, FrameGraphPassID producer, const ResourceMemoryRequirements &memory);

            /** @brief Creates the entry and the first version of a resource that something else owns.
             * @param name A human-readable identifier, stored by pointer.
             * @param state How the resource arrives, and how it must be left.
             * @returns The entry, and a handle to the first version, which no pass declared. */
            [[nodiscard]] DeclaredResource DeclareImport(StaticString name, const ImportState &state);

            /** @brief Records that a pass materializes a resource, adding it to the pass's create range. */
            void RegisterCreate(PassNode &passNode, FrameGraphResourceID resourceID);

            /** @brief Records a write, merging into an existing access if the pass already writes the resource. */
            FrameGraphResourceID RegisterWrite(PassNode &passNode, FrameGraphResourceID resourceID, const ResourceUsage &usage);

            /** @brief Registers a read for a pass.
             * @param passNode The pass that reads.
             * @param handle The resource to read.
             * @param usage How the pass reads it.
             * @returns The pass's own handle to the resource. Empty if the pass can't read it, which makes the graph invalid. */
            [[nodiscard]] FrameGraphUntypedHandle ReadImpl(PassNode &passNode, FrameGraphUntypedHandle handle, const ResourceUsage &usage);

            /** @brief Registers a write for a pass, renaming the resource when the pass did not create it.
             * @param passNode The pass that writes.
             * @param handle The resource to write.
             * @param usage How the pass writes it.
             * @returns The pass's own handle to the new version. Empty if the pass can't write it, which makes the graph invalid. */
            [[nodiscard]] FrameGraphUntypedHandle WriteImpl(PassNode &passNode, FrameGraphUntypedHandle handle, const ResourceUsage &usage);

            // --- Compilation ----------------------------------------------------------------------------------

            /** @brief Culls, orders and analyses the graph. */
            void Compile();

            /** @brief Returns the graph to empty while keeping every buffer's capacity. */
            void Reset();

            /** @brief Takes every pass out of the graph. Only the final barriers are left, and they take each import straight from its
             * `Initial` to its `Final` state. */
            void DropPasses();

            // --- Mistakes -------------------------------------------------------------------------------------

            /** @brief Reports a mistake in how the graph is used. A Debug build stops here. A Release build marks the graph invalid
             * until `Reset`, and logs only the first mistake of several invalid frames in a row. Several threads may call it at once.
             * @param message What is wrong, as a whole sentence that names the pass and the resource. */
            void ReportInvalid(std::string_view message) const;

            /** @brief Reports a pass that uses a handle that isn't its own.
             * @param passNumber The number of the pass, from `GetPassNumber`.
             * @param handle The handle it used. */
            void ReportUndeclared(u32 passNumber, FrameGraphUntypedHandle handle) const;

            /** @brief Returns whether a resource holds anything when a pass starts: another pass wrote it, or it was imported with
             * contents.
             * @param passNode The pass that is about to use it.
             * @param resourceID The version it's about to use. */
            [[nodiscard]] bool HasContents(const PassNode &passNode, FrameGraphResourceID resourceID) const;

            /** @brief Returns what happens to an attachment after a pass. It's kept if a later pass uses it, or if something outside the
             * graph owns it. Only valid after `Compile`.
             * @param passIndex The pass that draws into it, which must not be culled.
             * @param entryID The attachment. */
            [[nodiscard]] VE_INLINE StoreOp GetStoreOp(u32 passIndex, FrameGraphResourceEntryID entryID) const {
                const EntryState &state = GetEntryState(entryID);

                return !state.IsTransient || state.LastUse > mPassNodes[passIndex].mExecutionIndex ? StoreOp::Store : StoreOp::DontCare;
            }

            /** @brief Returns whether a mistake was reported since the last `Reset`. Nothing from such a graph may reach the GPU. */
            [[nodiscard]] VE_INLINE bool IsInvalid() const noexcept {
                return mIsInvalid.load(std::memory_order_relaxed);
            }

            /** @brief Returns the number that every handle declared by a pass carries.
             * @param passIndex The pass to look up. */
            [[nodiscard]] VE_INLINE u32 GetPassNumber(u32 passIndex) const noexcept {
                return mImportNumber + 1 + passIndex;
            }

            /** @brief Returns whether a handle refers to a resource of this frame. False for an empty one, and for one that was kept
             * from an earlier frame.
             * @param handle The handle to check. */
            [[nodiscard]] VE_INLINE bool IsFromThisFrame(FrameGraphUntypedHandle handle) const noexcept {
                // Smaller numbers wrap around, so this checks both ends. The id is checked for a handle of another graph.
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

            /** @brief Returns the compile-time state of one resource entry. */
            [[nodiscard]] VE_INLINE const EntryState &GetEntryState(FrameGraphResourceEntryID entryID) const {
                VASSERT(entryID.IsValid() && entryID.Get() < mEntryStates.size(), "Resource entry ID is out of range.");

                return mEntryStates[entryID.Get()];
            }

            /** @brief Returns the entry backing a resource version. */
            [[nodiscard]] VE_INLINE FrameGraphResourceEntryID GetEntryID(FrameGraphResourceID resourceID) const {
                VASSERT(resourceID.IsValid() && resourceID.Get() < mResourceNodes.size(), "Resource ID is out of range.");

                return mResourceNodes[resourceID.Get()].mResourceEntryID;
            }

            /** @brief Returns the resources one pass creates. */
            [[nodiscard]] VE_INLINE std::span<const FrameGraphResourceID> GetCreates(u32 passIndex) const {
                const PassNode &pass = mPassNodes[passIndex];

                return { mCreates.data() + pass.mCreateBegin, pass.mCreateCount };
            }

            /** @brief Returns one pass's read accesses. */
            [[nodiscard]] VE_INLINE std::span<const ResourceAccess> GetReads(u32 passIndex) const {
                const PassNode &pass = mPassNodes[passIndex];

                return { mReads.data() + pass.mReadBegin, pass.mReadCount };
            }

            /** @brief Returns one pass's write accesses. */
            [[nodiscard]] VE_INLINE std::span<const ResourceAccess> GetWrites(u32 passIndex) const {
                const PassNode &pass = mPassNodes[passIndex];

                return { mWrites.data() + pass.mWriteBegin, pass.mWriteCount };
            }

            /** @brief Returns the barriers to emit before one pass. */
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

            /** @brief Returns the name a resource was declared with, whichever version is meant.
             * @param entryID The resource to look up. */
            [[nodiscard]] VE_INLINE StaticString GetEntryName(FrameGraphResourceEntryID entryID) const {
                VASSERT(entryID.IsValid() && entryID.Get() < mLatestVersionOfEntry.size(), "Resource entry ID is out of range.");

                return GetResourceName(mLatestVersionOfEntry[entryID.Get()]);
            }

            /** @brief Returns what to ask the transient pool for on behalf of an entry. Only valid after `Compile`.
             * @param entryID The entry to look up.
             * @returns When the entry is in use, and what its last pass does with it. */
            [[nodiscard]] VE_INLINE TransientRequest GetTransientRequest(FrameGraphResourceEntryID entryID) const {
                const EntryState &state = mEntryStates[entryID.Get()];

                return TransientRequest{ .Lifetime = { .FirstUse = state.FirstUse, .LastUse = state.LastUse }, .FinalUsage = mCurrentUsages[entryID.Get()] };
            }

            /** @brief Returns the barriers to emit after the last pass, which leave every import as its `ImportState` asks. */
            [[nodiscard]] VE_INLINE std::span<const ResourceBarrier> GetFinalBarriers() const {
                return std::span{ mBarriers }.subspan(mFinalBarrierBegin);
            }

            /** @brief Renders the compiled graph as a GraphViz DOT document. */
            [[nodiscard]] std::string ToDot() const;

            /** @brief Asserts that a pass's accesses form one contiguous run in each graph-level array. They do,
             * because a pass's setup runs to completion before the next begins - this checks that invariant rather
             * than assuming it. */
            void AssertContiguousRanges(const PassNode &passNode) const;

        private:
            /** @brief One imported resource and its states. */
            struct Import final {
                FrameGraphResourceEntryID EntryID{};
                ImportState State{};
            };

            /** @brief Appends a resource version node and links it to the previous version of the same entry. */
            [[nodiscard]] FrameGraphResourceID createResourceNode(StaticString name, FrameGraphResourceEntryID entryID, FrameGraphPassID producer);

            /** @brief Records a read, merging into an existing access if the pass already reads the resource.
             * @param usage Empty for a read that only orders two passes. */
            FrameGraphResourceID registerRead(PassNode &passNode, FrameGraphResourceID resourceID, const ResourceUsage &usage);

            /** @brief Produces the next version of a resource, so two passes writing it are forced into an order. */
            [[nodiscard]] FrameGraphResourceID createNextVersion(FrameGraphResourceID resourceID, FrameGraphPassID producer);

            /** @brief Checks that a pass can read or write a resource through a handle, and reports why not.
             * @param passNode The pass that uses the handle.
             * @param handle The handle it got. Only one to the current version of a resource in this frame is usable. */
            [[nodiscard]] bool checkUsable(const PassNode &passNode, FrameGraphUntypedHandle handle) const;

            /** @brief Returns whether a pass creates the given resource, scanning only that pass's create range. */
            [[nodiscard]] bool passCreatesResource(const PassNode &passNode, FrameGraphResourceID resourceID) const;

            /** @brief Folds a second access to the same resource within one pass into the first, and reports a contradiction.
             *
             * Stage and access masks union. A queue and a layout do not: a pass runs on one queue, and an image is in exactly one
             * layout for the duration of a pass. So a second access either agrees, names no layout at all, or is a mistake.
             * @param passID The pass, for the report.
             * @param resourceID The resource, for the report.
             * @param target The first access, which receives the union.
             * @param addition The second access. */
            void mergeUsage(FrameGraphPassID passID, FrameGraphResourceID resourceID, ResourceUsage &target, const ResourceUsage &addition) const;

            void computeReferenceCounts();
            void cullUnreferencedPasses();
            void buildExecutionOrder();
            void computeResourceLifetimes();
            void buildAliasingPlan();
            void buildBarriers();

            /** @brief One transient resource competing for storage in the aliasing plan, and the offset it was given. */
            struct AliasCandidate {
            public:
                u32 EntryIndex = 0;
                u64 Size = 0;
                u64 Alignment = 1;
                u32 FirstUse = 0;
                u32 LastUse = 0;
                u64 Offset = 0;

                /** @brief Which memory types can back this resource. Candidates are packed per distinct mask. */
                u32 MemoryTypeBits = 0;

                /** @brief Index of the block this candidate was packed into. */
                u32 BlockIndex = 0;
            };

            /** @brief Every pass declared this frame, indexed by `FrameGraphPassID`. */
            std::vector<PassNode> mPassNodes;

            /** @brief Every resource version declared this frame, indexed by `FrameGraphResourceID`. */
            std::vector<ResourceNode> mResourceNodes;

            /** @brief Compile-time state of every resource entry, indexed by `FrameGraphResourceEntryID`. The
             * resource objects themselves live in the typed facade at the same indices. */
            std::vector<EntryState> mEntryStates;

            /** @brief Every import of this frame. */
            std::vector<Import> mImports;

            /** @brief For each ResourceNode version, the index of the ResourceNode holding the next version of the same entry,
             * or an invalid id. Lets `Compile` derive write-after-read edges without a per-entry search. */
            std::vector<FrameGraphResourceID> mNextVersion;

            /** @brief What each pass materializes, as the range `PassNode::mCreateBegin` names. */
            std::vector<FrameGraphResourceID> mCreates;

            /** @brief What each pass reads, as the range `PassNode::mReadBegin` names. */
            std::vector<ResourceAccess> mReads;

            /** @brief What each pass writes, as the range `PassNode::mWriteBegin` names. */
            std::vector<ResourceAccess> mWrites;

            /** @brief Barriers to emit before each pass, as the range `PassNode::mBarrierBegin` names, then the final ones. From
             * `Compile`. */
            std::vector<ResourceBarrier> mBarriers;

            /** @brief The surviving passes in the order they run, as indices into `mPassNodes`. */
            std::vector<u32> mExecutionOrder;

            /** @brief Ordering: predecessors each pass is still waiting on. */
            std::vector<u32> mInDegrees;

            /** @brief Ordering: min-heap of passes whose predecessors have all been placed. */
            std::vector<u32> mReadyPasses;

            /** @brief Ordering: `(predecessor, successor)` pairs, sorted so `equal_range` finds a pass's successors. */
            std::vector<std::pair<u32, u32>> mEdges;

            /** @brief Culling: resource versions found to have no consumers, whose producers are still to be walked. */
            std::vector<FrameGraphResourceID> mCullWorklist;

            /** @brief Barriers: the usage each entry is currently in, indexed by entry. After `Compile` it is the entry's final
             * usage, which `GetTransientRequest` returns, so it must stay until `Reset`. */
            std::vector<ResourceUsage> mCurrentUsages;

            /** @brief Barriers: the entries the current pass uses and everything it does with each, one element per entry. */
            std::vector<std::pair<u32, ResourceUsage>> mPassUsages;

            /** @brief The newest version node of each entry, indexed by entry. Links versions as they are declared,
             * and is what makes a stale handle a mismatch rather than a search. */
            std::vector<FrameGraphResourceID> mLatestVersionOfEntry;

            /** @brief Aliasing: the transients being packed, grouped by memory type then largest first. */
            std::vector<AliasCandidate> mAliasCandidates;

            /** @brief Aliasing: candidates already placed in the current block, in offset order. Indices into
             * `mAliasCandidates`, so the sweep for a free gap can stop at the first placement past it. */
            std::vector<u32> mAliasPlacements;

            /** @brief Aliasing: per-position size deltas, summed to find a block's peak live bytes. */
            std::vector<i64> mAliasLiveDelta;

            /** @brief Aliasing: for each placed entry, the entries whose bytes it took over. Its discard has to wait
             * on all of them, not only the most recent - nothing orders those earlier occupants against each other. */
            std::vector<FrameGraphResourceEntryID> mAliasPredecessors;

            /** @brief Range into `mAliasPredecessors`, indexed by entry. */
            std::vector<u32> mAliasPredecessorBegin;
            std::vector<u32> mAliasPredecessorCount;

            /** @brief Names, in side arrays because compiling and recording never read them. */
            std::vector<StaticString> mPassNames;
            std::vector<StaticString> mResourceNames;

            FrameGraphAliasingReport mAliasingReport;

            /** @brief Where the final barriers begin in `mBarriers`. */
            usize mFinalBarrierBegin = 0;

            /** @brief The number that this frame's imports carry. Its passes have the ones after it. Never 0, which means empty. */
            u32 mImportNumber = 1;

            bool mCompiled = false;
            bool mInSetup = false;

            /** @brief Whether the frame before was invalid, so that a mistake repeated every frame is logged once. */
            bool mWasInvalid = false;

            /** @brief Atomic, and writable through a const graph, because passes that are recorded at the same time report through one. */
            mutable std::atomic<bool> mIsInvalid = false;
        };

    } // namespace detail

} // namespace Vulkyrie
