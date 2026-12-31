module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.renderer.frame_graph.frame_graph;

import std;
import vulkyrie.core.logger;
import vulkyrie.memory.memory_scope;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.memory_types;

namespace Vulkyrie::detail {

    namespace {

        /** @brief Sentinel for "this pass/resource has no position in the execution order". */
        constexpr u32 UNORDERED = std::numeric_limits<u32>::max();

        /** @brief Rounds an offset up to the next multiple of a power-of-two alignment. */
        [[nodiscard]] u64 AlignUp(u64 value, u64 alignment) {
            return (value + alignment - 1) & ~(alignment - 1);
        }

    } // namespace

    // ===========================================================================================
    // Construction and lifetime
    // ===========================================================================================

    FrameGraphCore::FrameGraphCore(const FrameGraphConfig &config) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        // Reserve everything up front so a graph rebuilt every frame stops allocating after frame one. The
        // multipliers are rough shapes of a real graph: most resources are read by more than one pass, and most
        // passes write fewer resources than they read.
        mPassNodes.reserve(config.ExpectedPasses);
        mPassNames.reserve(config.ExpectedPasses);
        mResourceNodes.reserve(config.ExpectedResources);
        mResourceNames.reserve(config.ExpectedResources);
        mNextVersion.reserve(config.ExpectedResources);
        mEntryStates.reserve(config.ExpectedResources);
        mImports.reserve(config.ExpectedResources);
        mLatestVersionOfEntry.reserve(config.ExpectedResources);
        mCreates.reserve(config.ExpectedResources);
        mReads.reserve(static_cast<size_t>(config.ExpectedResources) * 2);
        mWrites.reserve(config.ExpectedResources);
        mBarriers.reserve(static_cast<size_t>(config.ExpectedResources) * 2);
        mExecutionOrder.reserve(config.ExpectedPasses);
        mInDegrees.reserve(config.ExpectedPasses);
        mReadyPasses.reserve(config.ExpectedPasses);
        mEdges.reserve(static_cast<size_t>(config.ExpectedPasses) * 4);
        mCullWorklist.reserve(config.ExpectedResources);
        mCurrentUsages.reserve(config.ExpectedResources);
        mPassUsages.reserve(config.ExpectedResources);
        mAliasCandidates.reserve(config.ExpectedResources);
        mAliasPlacements.reserve(config.ExpectedResources);
        mAliasLiveDelta.reserve(config.ExpectedPasses + 1);
        mAliasPredecessors.reserve(config.ExpectedResources);
        mAliasPredecessorBegin.reserve(config.ExpectedResources);
        mAliasPredecessorCount.reserve(config.ExpectedResources);
    }

    void FrameGraphCore::Reset() {
        // Past every number of this frame, so that no handle stays valid. Starting over long before the numbers run out keeps 0
        // unused, and only a handle that is two billion passes old could match again.
        mImportNumber += static_cast<u32>(mPassNodes.size()) + 1;

        if (mImportNumber > std::numeric_limits<u32>::max() / 2) {
            mImportNumber = 1;
        }

        // clear() rather than shrinking: every buffer keeps its capacity, which is what makes the next frame
        // allocation-free.
        mPassNodes.clear();
        mPassNames.clear();
        mResourceNodes.clear();
        mResourceNames.clear();
        mNextVersion.clear();
        mEntryStates.clear();
        mImports.clear();
        mLatestVersionOfEntry.clear();
        mCreates.clear();
        mReads.clear();
        mWrites.clear();
        mBarriers.clear();
        mExecutionOrder.clear();
        mInDegrees.clear();
        mReadyPasses.clear();
        mEdges.clear();
        mCullWorklist.clear();
        mCurrentUsages.clear();
        mPassUsages.clear();
        mAliasCandidates.clear();
        mAliasPlacements.clear();
        mAliasLiveDelta.clear();
        mAliasPredecessors.clear();
        mAliasPredecessorBegin.clear();
        mAliasPredecessorCount.clear();

        mWasInvalid = IsInvalid();
        mFinalBarrierBegin = 0;
        mIsInvalid.store(false, std::memory_order_relaxed);

        mAliasingReport = FrameGraphAliasingReport{};
        mCompiled = false;
        mInSetup = false;
    }

    void FrameGraphCore::DropPasses() {
        mExecutionOrder.clear();
        mBarriers.clear();

        buildBarriers();
    }

    // ===========================================================================================
    // Graph construction
    // ===========================================================================================

    PassNode &FrameGraphCore::CreatePassNode(StaticString name) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        const auto passID = FrameGraphPassID{ static_cast<u32>(mPassNodes.size()) };

        mPassNames.push_back(name);

        return mPassNodes.emplace_back(
            PassNode{ passID, static_cast<u32>(mCreates.size()), static_cast<u32>(mReads.size()), static_cast<u32>(mWrites.size()) });
    }

    FrameGraphCore::DeclaredResource FrameGraphCore::DeclareTransient(StaticString name, FrameGraphPassID producer, const ResourceMemoryRequirements &memory) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        const auto entryID = FrameGraphResourceEntryID{ static_cast<u32>(mEntryStates.size()) };

        mEntryStates.push_back(EntryState{ .IsTransient = true });

        if (memory.Size > 0) {
            mAliasCandidates.push_back(AliasCandidate{
                .EntryIndex = entryID.Get(),
                .Size = memory.Size,
                .Alignment = std::max<u64>(memory.Alignment, 1),
                .MemoryTypeBits = memory.MemoryTypeBits,
            });
        }

        const FrameGraphResourceID resourceID = createResourceNode(name, entryID, producer);

        return DeclaredResource{ .EntryID = entryID, .Handle = { .ID = resourceID, .DeclaredBy = GetPassNumber(producer.Get()) } };
    }

    FrameGraphCore::DeclaredResource FrameGraphCore::DeclareImport(StaticString name, const ImportState &state) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        const auto entryID = FrameGraphResourceEntryID{ static_cast<u32>(mEntryStates.size()) };

        mEntryStates.push_back(EntryState{ .IsTransient = false });
        mImports.push_back(Import{ .EntryID = entryID, .State = state });

        const FrameGraphResourceID resourceID = createResourceNode(name, entryID, FrameGraphPassID{});

        return DeclaredResource{ .EntryID = entryID, .Handle = { .ID = resourceID, .DeclaredBy = mImportNumber } };
    }

    void FrameGraphCore::AssertContiguousRanges([[maybe_unused]] const PassNode &passNode) const {
        // Each pass's accesses must be one contiguous run in each graph-level array. They are, because a pass's
        // setup runs to completion before the next begins - this asserts that invariant rather than assuming it.
        VASSERT(passNode.mCreateBegin + passNode.mCreateCount == mCreates.size(), "Frame graph create range is not contiguous; was AddPass re-entered?");
        VASSERT(passNode.mReadBegin + passNode.mReadCount == mReads.size(), "Frame graph read range is not contiguous; was AddPass re-entered?");
        VASSERT(passNode.mWriteBegin + passNode.mWriteCount == mWrites.size(), "Frame graph write range is not contiguous; was AddPass re-entered?");
    }

    FrameGraphResourceID FrameGraphCore::createResourceNode(StaticString name, FrameGraphResourceEntryID entryID, FrameGraphPassID producer) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        const auto resourceID = FrameGraphResourceID{ static_cast<u32>(mResourceNodes.size()) };

        mResourceNames.push_back(name);
        mResourceNodes.push_back(ResourceNode{ resourceID, entryID, producer });
        mNextVersion.push_back(FrameGraphResourceID{});

        if (mLatestVersionOfEntry.size() <= entryID.Get()) {
            mLatestVersionOfEntry.resize(entryID.Get() + 1, FrameGraphResourceID{});
        }

        // Link the previous version to this one so Compile can derive write-after-read edges in O(1) per read.
        const FrameGraphResourceID previous = mLatestVersionOfEntry[entryID.Get()];

        if (previous.IsValid()) {
            mNextVersion[previous.Get()] = resourceID;
        }

        mLatestVersionOfEntry[entryID.Get()] = resourceID;

        return resourceID;
    }

    void FrameGraphCore::RegisterCreate(PassNode &passNode, FrameGraphResourceID resourceID) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        mCreates.push_back(resourceID);
        ++passNode.mCreateCount;
    }

    FrameGraphResourceID FrameGraphCore::registerRead(PassNode &passNode, FrameGraphResourceID resourceID, const ResourceUsage &usage) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        for (u32 i = 0; i < passNode.mReadCount; ++i) {
            ResourceAccess &access = mReads[passNode.mReadBegin + i];

            if (access.Resource == resourceID) {
                mergeUsage(passNode.mPassID, resourceID, access.Usage, usage);

                return resourceID;
            }
        }

        mReads.push_back(ResourceAccess{ .Resource = resourceID, .Usage = usage });
        ++passNode.mReadCount;

        return resourceID;
    }

    FrameGraphResourceID FrameGraphCore::RegisterWrite(PassNode &passNode, FrameGraphResourceID resourceID, const ResourceUsage &usage) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        for (u32 i = 0; i < passNode.mWriteCount; ++i) {
            ResourceAccess &access = mWrites[passNode.mWriteBegin + i];

            if (access.Resource == resourceID) {
                mergeUsage(passNode.mPassID, resourceID, access.Usage, usage);
                return resourceID;
            }
        }

        mWrites.push_back(ResourceAccess{ .Resource = resourceID, .Usage = usage });
        ++passNode.mWriteCount;

        return resourceID;
    }

    FrameGraphResourceID FrameGraphCore::createNextVersion(FrameGraphResourceID resourceID, FrameGraphPassID producer) {
        const StaticString name = mResourceNames[resourceID.Get()];
        const FrameGraphResourceEntryID entryID = mResourceNodes[resourceID.Get()].mResourceEntryID;

        // Every version shares the original's name.
        return createResourceNode(name, entryID, producer);
    }

    bool FrameGraphCore::checkUsable(const PassNode &passNode, FrameGraphUntypedHandle handle) const {
        if (!IsFromThisFrame(handle)) [[unlikely]] {
            ReportInvalid(std::format("The pass \"{}\" reads or writes a resource through a handle that is empty or from an earlier frame.",
                                      GetPassName(passNode.mPassID)));

            return false;
        }

        // The latest node for an entry is by definition its current version, so a handle naming any earlier node
        // is stale. `createResourceNode` keeps this up to date for every entry it touches.
        if (mLatestVersionOfEntry[GetEntryID(handle.ID).Get()] != handle.ID) [[unlikely]] {
            ReportInvalid(std::format("The pass \"{}\" reads or writes an old version of the resource \"{}\". Another pass has written it since, so use the "
                                      "handle that this `Write` returned.",
                                      GetPassName(passNode.mPassID),
                                      GetResourceName(handle.ID)));

            return false;
        }

        return true;
    }

    void FrameGraphCore::mergeUsage(FrameGraphPassID passID, FrameGraphResourceID resourceID, ResourceUsage &target, const ResourceUsage &addition) const {
        // An empty usage says nothing, not even which queue, so it can't contradict the other one.
        if (ResourceUsage{} == addition) {
            return;
        }

        if (ResourceUsage{} == target) {
            target = addition;
            return;
        }

        target.Stages |= addition.Stages;
        target.Access |= addition.Access;

        if (target.Queue != addition.Queue) [[unlikely]] {
            ReportInvalid(std::format(
                "The pass \"{}\" uses the resource \"{}\" on two queues, but a pass runs on one.", GetPassName(passID), GetResourceName(resourceID)));
        }

        if (ImageLayout::Undefined == target.Layout) {
            target.Layout = addition.Layout;
        } else if (ImageLayout::Undefined != addition.Layout && target.Layout != addition.Layout) [[unlikely]] {
            ReportInvalid(std::format("The pass \"{}\" uses the resource \"{}\" in two image layouts, but an image is in one layout per pass.",
                                      GetPassName(passID),
                                      GetResourceName(resourceID)));
        }
    }

    bool FrameGraphCore::passCreatesResource(const PassNode &passNode, FrameGraphResourceID resourceID) const {
        // Usually another pass produced it, and then nothing is searched.
        if (mResourceNodes[resourceID.Get()].mProducer != passNode.mPassID) {
            return false;
        }

        for (u32 i = 0; i < passNode.mCreateCount; ++i) {
            if (mCreates[passNode.mCreateBegin + i] == resourceID) {
                return true;
            }
        }

        return false;
    }

    FrameGraphUntypedHandle FrameGraphCore::ReadImpl(PassNode &passNode, FrameGraphUntypedHandle handle, const ResourceUsage &usage) {
        if (!checkUsable(passNode, handle)) [[unlikely]] {
            return {};
        }

        if (passCreatesResource(passNode, handle.ID)) [[unlikely]] {
            ReportInvalid(std::format("The pass \"{}\" reads the resource \"{}\", which it creates itself, so there is nothing in it yet.",
                                      GetPassName(passNode.mPassID),
                                      GetResourceName(handle.ID)));

            return {};
        }

        return { .ID = registerRead(passNode, handle.ID, usage), .DeclaredBy = GetPassNumber(passNode.mPassID.Get()) };
    }

    FrameGraphUntypedHandle FrameGraphCore::WriteImpl(PassNode &passNode, FrameGraphUntypedHandle handle, const ResourceUsage &usage) {
        if (!checkUsable(passNode, handle)) [[unlikely]] {
            return {};
        }

        const u32 passNumber = GetPassNumber(passNode.mPassID.Get());

        if (!mEntryStates[GetEntryID(handle.ID).Get()].IsTransient) {
            // An imported resource is observable outside the graph, so writing one is a side effect by definition.
            passNode.MarkSideEffect();
        }

        if (passCreatesResource(passNode, handle.ID)) {
            return { .ID = RegisterWrite(passNode, handle.ID, usage), .DeclaredBy = passNumber };
        }

        // Writing a resource the pass did not create renames it: the pass consumes the current version and
        // produces the next one. That is what forces two passes modifying the same resource into a defined order
        // and makes a stale handle detectable.
        const FrameGraphResourceID previous = registerRead(passNode, handle.ID, ResourceUsage{});

        return { .ID = RegisterWrite(passNode, createNextVersion(previous, passNode.GetPassID()), usage), .DeclaredBy = passNumber };
    }

    // ===========================================================================================
    // Mistakes
    // ===========================================================================================

    void FrameGraphCore::ReportInvalid(std::string_view message) const {
        VASSERT(false, "Invalid frame graph: {}", message);

        // The next frame usually repeats the mistake, and one mistake often causes others.
        if (!mIsInvalid.exchange(true, std::memory_order_relaxed) && !mWasInvalid) {
            VERROR("Invalid frame graph: {} No pass is recorded until this is fixed.", message);
        }
    }

    void FrameGraphCore::ReportUndeclared(u32 passNumber, FrameGraphUntypedHandle handle) const {
        const StaticString pass = GetPassName(FrameGraphPassID{ passNumber - GetPassNumber(0) });

        if (IsFromThisFrame(handle)) {
            ReportInvalid(
                std::format("The pass \"{}\" uses the resource \"{}\" through a handle that isn't its own. It must declare the resource, and keep the "
                            "handle that its `Create`, `Read` or `Write` returned.",
                            pass,
                            GetResourceName(handle.ID)));
        } else {
            ReportInvalid(std::format("The pass \"{}\" uses a handle that is empty or from an earlier frame.", pass));
        }
    }

    bool FrameGraphCore::HasContents(const PassNode &passNode, FrameGraphResourceID resourceID) const {
        if (mResourceNodes[resourceID.Get()].mProducer.IsValid()) {
            return !passCreatesResource(passNode, resourceID);
        }

        const auto import = std::ranges::find(mImports, GetEntryID(resourceID), &Import::EntryID);

        return import != mImports.end() && ImageLayout::Undefined != import->State.Initial.Layout;
    }

    // ===========================================================================================
    // Compilation
    // ===========================================================================================

    void FrameGraphCore::Compile() {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        computeReferenceCounts();
        cullUnreferencedPasses();
        buildExecutionOrder();
        computeResourceLifetimes();

        // Aliasing before barriers, not after: a transient that inherits another's bytes needs a discard at its
        // first use, and only the plan knows which resources those are.
        buildAliasingPlan();
        buildBarriers();

        mCompiled = true;
    }

    void FrameGraphCore::computeReferenceCounts() {
        for (PassNode &pass : mPassNodes) {
            // Creating a resource registers a write for it, so the write list already holds each distinct output
            // exactly once. Counting creates as well would seed 2 for a single output, and the pass could never be culled.
            pass.mLiveOutputCount = pass.mWriteCount;

            for (u32 i = 0; i < pass.mReadCount; ++i) {
                ++mResourceNodes[mReads[pass.mReadBegin + i].Resource.Get()].mTotalConsumers;
            }
        }
    }

    void FrameGraphCore::cullUnreferencedPasses() {
        for (const ResourceNode &node : mResourceNodes) {
            if (node.mTotalConsumers == 0) {
                mCullWorklist.push_back(node.mResourceID);
            }
        }

        while (!mCullWorklist.empty()) {
            const FrameGraphResourceID resourceID = mCullWorklist.back();
            mCullWorklist.pop_back();

            const FrameGraphPassID producerID = mResourceNodes[resourceID.Get()].mProducer;

            // Imported resources have no producer in the graph.
            if (!producerID.IsValid()) {
                continue;
            }

            PassNode &producer = mPassNodes[producerID.Get()];

            if (producer.mHasSideEffects) {
                continue;
            }

            VASSERT(producer.mLiveOutputCount >= 1, "Pass producer has no live outputs left to decrement.");

            // Release-safe floor: the assertion above compiles out, and an unguarded decrement would wrap to
            // 0xFFFFFFFF and resurrect the pass instead of trapping.
            if (producer.mLiveOutputCount == 0) {
                continue;
            }

            if (--producer.mLiveOutputCount == 0) {
                for (u32 i = 0; i < producer.mReadCount; ++i) {
                    ResourceNode &consumed = mResourceNodes[mReads[producer.mReadBegin + i].Resource.Get()];

                    if (consumed.mTotalConsumers > 0 && --consumed.mTotalConsumers == 0) {
                        mCullWorklist.push_back(consumed.mResourceID);
                    }
                }
            }
        }
    }

    void FrameGraphCore::buildExecutionOrder() {
        mInDegrees.assign(mPassNodes.size(), 0);

        const auto addEdge = [this](FrameGraphPassID predecessor, FrameGraphPassID successor) {
            if (!predecessor.IsValid() || !successor.IsValid() || predecessor == successor) {
                return;
            }

            if (!mPassNodes[predecessor.Get()].ShouldExecute() || !mPassNodes[successor.Get()].ShouldExecute()) {
                return;
            }

            mEdges.emplace_back(predecessor.Get(), successor.Get());
        };

        for (const PassNode &pass : mPassNodes) {
            if (!pass.ShouldExecute()) {
                continue;
            }

            for (u32 i = 0; i < pass.mReadCount; ++i) {
                const FrameGraphResourceID readID = mReads[pass.mReadBegin + i].Resource;

                // Read-after-write: whoever produced this version must run first.
                addEdge(mResourceNodes[readID.Get()].mProducer, pass.mPassID);

                // Write-after-read: whoever produces the *next* version (writes to this resource) must
                // run after this reader, or the reader would observe data that has already been overwritten.
                const FrameGraphResourceID nextID = mNextVersion[readID.Get()];

                if (nextID.IsValid()) {
                    addEdge(pass.mPassID, mResourceNodes[nextID.Get()].mProducer);
                }
            }
        }

        std::ranges::sort(mEdges);

        for (const auto &[predecessor, successor] : mEdges) {
            ++mInDegrees[successor];
        }

        for (u32 passIndex = 0; passIndex < mPassNodes.size(); ++passIndex) {
            if (mPassNodes[passIndex].ShouldExecute() && mInDegrees[passIndex] == 0) {
                mReadyPasses.push_back(passIndex);
            }
        }

        // A min-heap rather than a queue: among all valid topological orders this picks the one closest to
        // declaration order, so a graph already declared in dependency order compiles to exactly that order.
        const auto lowestFirst = std::greater<u32>{};
        std::ranges::make_heap(mReadyPasses, lowestFirst);

        while (!mReadyPasses.empty()) {
            std::ranges::pop_heap(mReadyPasses, lowestFirst);
            const u32 passIndex = mReadyPasses.back();
            mReadyPasses.pop_back();

            mPassNodes[passIndex].mExecutionIndex = static_cast<u32>(mExecutionOrder.size());
            mExecutionOrder.push_back(passIndex);

            const auto successors = std::ranges::equal_range(mEdges, passIndex, std::less<u32>{}, &std::pair<u32, u32>::first);

            for (const auto &[predecessor, successor] : successors) {
                if (--mInDegrees[successor] == 0) {
                    mReadyPasses.push_back(successor);
                    std::ranges::push_heap(mReadyPasses, lowestFirst);
                }
            }
        }

        const auto executableCount = static_cast<size_t>(std::ranges::count_if(mPassNodes, [](const PassNode &pass) { return pass.ShouldExecute(); }));

        if (mExecutionOrder.size() != executableCount) {
            // Not reachable through the Builder - handles only flow forward, so derived edges cannot form a cycle -
            // but a future graph source could produce one.
            ReportInvalid(std::format("{} of {} passes depend on each other in a cycle.", executableCount - mExecutionOrder.size(), executableCount));
        }
    }

    void FrameGraphCore::computeResourceLifetimes() {
        const auto touch = [this](FrameGraphResourceID resourceID, u32 order) {
            EntryState &state = mEntryStates[mResourceNodes[resourceID.Get()].mResourceEntryID.Get()];

            if (state.FirstUse == UNORDERED) {
                state.FirstUse = order;
            }

            state.LastUse = order;
        };

        for (u32 order = 0; order < mExecutionOrder.size(); ++order) {
            const PassNode &pass = mPassNodes[mExecutionOrder[order]];

            for (u32 i = 0; i < pass.mCreateCount; ++i) {
                touch(mCreates[pass.mCreateBegin + i], order);
            }

            for (u32 i = 0; i < pass.mWriteCount; ++i) {
                touch(mWrites[pass.mWriteBegin + i].Resource, order);
            }

            for (u32 i = 0; i < pass.mReadCount; ++i) {
                touch(mReads[pass.mReadBegin + i].Resource, order);
            }
        }
    }

    void FrameGraphCore::buildAliasingPlan() {
        // Empty on a backend that doesn't share memory.
        if (mAliasCandidates.empty()) {
            return;
        }

        // A resource that no surviving pass uses takes no memory.
        std::erase_if(mAliasCandidates, [this](const AliasCandidate &candidate) { return mEntryStates[candidate.EntryIndex].FirstUse == UNORDERED; });

        for (AliasCandidate &candidate : mAliasCandidates) {
            const EntryState &state = mEntryStates[candidate.EntryIndex];
            candidate.FirstUse = state.FirstUse;
            candidate.LastUse = state.LastUse;
        }

        mAliasPredecessorBegin.assign(mEntryStates.size(), 0);
        mAliasPredecessorCount.assign(mEntryStates.size(), 0);

        // Grouped by memory-type mask first, then largest-first within a group.
        //
        // The grouping is what keeps the plan sound: a block is one allocation, made from one memory type, so two
        // resources whose masks differ cannot share bytes however disjoint their lifetimes are. Bucketing by the
        // exact mask is conservative - a resource compatible with two buckets is packed into only one - but it
        // never places a resource somewhere it could not be bound, which the alternative of ignoring the masks
        // does routinely, e.g. a device-local render target over a host-visible readback buffer.
        //
        // Largest-first inside a group because every transient is placed at an offset into that group's block, so
        // a big resource laid down early leaves gaps beside it that the smaller ones can then fill. The
        // alternative - walking candidates by first use and handing each a region reused whole - sizes every
        // region to the largest thing that ever occupies it, which on a frame mixing 32 MB targets with 4 KB
        // scratch costs multiples of the peak demand.
        std::ranges::sort(mAliasCandidates, [](const AliasCandidate &lhs, const AliasCandidate &rhs) {
            if (lhs.MemoryTypeBits != rhs.MemoryTypeBits) {
                return lhs.MemoryTypeBits < rhs.MemoryTypeBits;
            }

            if (lhs.Size != rhs.Size) {
                return lhs.Size > rhs.Size;
            }

            // First use, then entry index, break ties so the plan does not depend on the sort's stability.
            return lhs.FirstUse != rhs.FirstUse ? lhs.FirstUse < rhs.FirstUse : lhs.EntryIndex < rhs.EntryIndex;
        });

        u64 aliasedBytes = 0;
        u64 totalBytes = 0;
        i64 peakLiveBytes = 0;

        u32 blockBegin = 0;
        u32 blockIndex = 0;

        while (blockBegin < mAliasCandidates.size()) {
            const u32 memoryTypeBits = mAliasCandidates[blockBegin].MemoryTypeBits;

            u32 blockEnd = blockBegin;

            while (blockEnd < mAliasCandidates.size() && mAliasCandidates[blockEnd].MemoryTypeBits == memoryTypeBits) {
                ++blockEnd;
            }

            // Offsets are per block, so the placement list starts empty for each one.
            mAliasPlacements.clear();

            u64 highWater = 0;

            for (u32 index = blockBegin; index < blockEnd; ++index) {
                AliasCandidate &candidate = mAliasCandidates[index];
                u64 offset = 0;

                // Sweep the placements in offset order, pushing past everything whose lifetime overlaps this
                // candidate until a wide enough gap opens up. Because they are ordered, the first such gap is the
                // lowest one, and anything at a higher offset than the end of it cannot conflict - hence the early
                // exit.
                for (const u32 placedIndex : mAliasPlacements) {
                    const AliasCandidate &placed = mAliasCandidates[placedIndex];

                    // Tested before the lifetime check, not after: everything from here on sits at this offset or
                    // higher, so nothing left can reach back into the gap and the answer is already settled.
                    if (placed.Offset >= offset + candidate.Size) {
                        break;
                    }

                    // Disjoint lifetimes may share bytes, which is the whole point of the plan.
                    if (placed.LastUse < candidate.FirstUse || candidate.LastUse < placed.FirstUse) {
                        continue;
                    }

                    offset = std::max(offset, AlignUp(placed.Offset + placed.Size, candidate.Alignment));
                }

                candidate.Offset = offset;
                candidate.BlockIndex = blockIndex;
                highWater = std::max(highWater, offset + candidate.Size);

                const auto position = std::ranges::upper_bound(mAliasPlacements, offset, {}, [this](u32 i) { return mAliasCandidates[i].Offset; });
                mAliasPlacements.insert(position, index);
            }

            // Peak live bytes for this block, as a running sum over a per-position delta: the floor its high water
            // is measured against. Summed across blocks, because bytes in one block can never cover the other.
            mAliasLiveDelta.assign(mExecutionOrder.size() + 1, 0);

            for (u32 index = blockBegin; index < blockEnd; ++index) {
                const AliasCandidate &candidate = mAliasCandidates[index];

                totalBytes += candidate.Size;

                mAliasLiveDelta[candidate.FirstUse] += static_cast<i64>(candidate.Size);
                mAliasLiveDelta[candidate.LastUse + 1] -= static_cast<i64>(candidate.Size);

                EntryState &state = mEntryStates[candidate.EntryIndex];
                state.AliasOffset = candidate.Offset;
                state.AliasBlock = candidate.BlockIndex;
                state.IsAliased = true;
            }

            i64 liveBytes = 0;
            i64 blockPeak = 0;

            for (const i64 delta : mAliasLiveDelta) {
                liveBytes += delta;
                blockPeak = std::max(blockPeak, liveBytes);
            }

            peakLiveBytes += blockPeak;

            // Record, for every candidate, the earlier occupants of the bytes it is taking over, so `buildBarriers`
            // can source its discard from all of them. Every one is needed, not just the most recent: when a large
            // resource takes over the space of several smaller ones that never overlapped each other, nothing has
            // ordered those smaller ones against one another, so naming only the last of them leaves the rest
            // without a source scope.
            for (u32 index = blockBegin; index < blockEnd; ++index) {
                const AliasCandidate &candidate = mAliasCandidates[index];

                const auto begin = static_cast<u32>(mAliasPredecessors.size());
                const u64 candidateEnd = candidate.Offset + candidate.Size;

                // Walked through the offset-ordered placement list rather than the size-ordered candidate list, so
                // the scan stops at the first placement starting past this candidate's last byte instead of
                // running to the end every time.
                for (const u32 placedIndex : mAliasPlacements) {
                    const AliasCandidate &other = mAliasCandidates[placedIndex];

                    if (other.Offset >= candidateEnd) {
                        break;
                    }

                    // A candidate never matches itself: it shares all its own bytes, but its own last use is never
                    // before its own first use.
                    if (candidate.Offset < other.Offset + other.Size && other.LastUse < candidate.FirstUse) {
                        mAliasPredecessors.push_back(FrameGraphResourceEntryID{ other.EntryIndex });
                    }
                }

                mAliasPredecessorBegin[candidate.EntryIndex] = begin;
                mAliasPredecessorCount[candidate.EntryIndex] = static_cast<u32>(mAliasPredecessors.size()) - begin;
            }

            aliasedBytes += highWater;

            blockBegin = blockEnd;
            ++blockIndex;
        }

        mAliasingReport = FrameGraphAliasingReport{ .UnaliasedBytes = totalBytes,
                                                    .AliasedBytes = aliasedBytes,
                                                    .PeakLiveBytes = static_cast<u64>(peakLiveBytes),
                                                    .ResourceCount = static_cast<u32>(mAliasCandidates.size()),
                                                    .BlockCount = blockIndex };
    }

    void FrameGraphCore::buildBarriers() {
        mCurrentUsages.assign(mEntryStates.size(), ResourceUsage{});

        for (const Import &import : mImports) {
            mCurrentUsages[import.EntryID.Get()] = import.State.Initial;
        }

        const auto transition = [this](u32 entryIndex, const ResourceUsage &desired) {
            ResourceUsage &current = mCurrentUsages[entryIndex];

            ResourceUsage before = current;
            bool aliasing = false;

            // The first declared use of a transient that inherited another's bytes has to discard them. Only the stage
            // and access masks are carried over - they are what the discard must wait on - while the layout stays
            // zero, because the contents being replaced were never this resource's to transition from.
            if (!mAliasPredecessors.empty() && mAliasPredecessorCount[entryIndex] > 0) {
                const u32 begin = mAliasPredecessorBegin[entryIndex];

                for (u32 i = 0; i < mAliasPredecessorCount[entryIndex]; ++i) {
                    const ResourceUsage &predecessor = mCurrentUsages[mAliasPredecessors[begin + i].Get()];

                    before.Stages |= predecessor.Stages;
                    before.Access |= predecessor.Access;
                }

                // Consumed, so every later access to this resource is an ordinary transition.
                mAliasPredecessorCount[entryIndex] = 0;
                aliasing = true;
            }

            // Repeating a read needs no barrier. Repeating a write does, or the second write can overtake the first. A discard
            // is emitted regardless: "these bytes now hold something else" is not something the backend can derive.
            if (!aliasing && current == desired && !IsWriteAccess(desired.Access)) {
                return;
            }

            mBarriers.push_back(ResourceBarrier{ .Entry = FrameGraphResourceEntryID{ entryIndex }, .Before = before, .After = desired });

            current = desired;
        };

        const auto addUsage = [this](FrameGraphPassID passID, const ResourceAccess &access) {
            // Nothing declared, so nothing to wait for. This is every access in a graph without usages, and the read that
            // `Write` registers only for its order. A barrier for one would move the image to `Undefined` and lose its contents.
            if (ResourceUsage{} == access.Usage) {
                return;
            }

            const u32 entryIndex = GetEntryID(access.Resource).Get();
            const auto existing = std::ranges::find(mPassUsages, entryIndex, &std::pair<u32, ResourceUsage>::first);

            if (existing == mPassUsages.end()) {
                mPassUsages.emplace_back(entryIndex, access.Usage);
            } else {
                mergeUsage(passID, access.Resource, existing->second, access.Usage);
            }
        };

        for (const u32 passIndex : mExecutionOrder) {
            PassNode &pass = mPassNodes[passIndex];
            pass.mBarrierBegin = static_cast<u32>(mBarriers.size());

            // All of the pass's accesses first, then one barrier per entry: two barriers in one batch have no order between them.
            mPassUsages.clear();

            for (u32 i = 0; i < pass.mReadCount; ++i) {
                addUsage(pass.mPassID, mReads[pass.mReadBegin + i]);
            }

            for (u32 i = 0; i < pass.mWriteCount; ++i) {
                addUsage(pass.mPassID, mWrites[pass.mWriteBegin + i]);
            }

            for (const auto &[entryIndex, usage] : mPassUsages) {
                transition(entryIndex, usage);
            }

            pass.mBarrierCount = static_cast<u32>(mBarriers.size()) - pass.mBarrierBegin;
        }

        mFinalBarrierBegin = mBarriers.size();

        for (const Import &import : mImports) {
            if (ResourceUsage{} != import.State.Final) {
                transition(import.EntryID.Get(), import.State.Final);
            }
        }
    }

    std::string FrameGraphCore::ToDot() const {
        std::ostringstream out;

        out << "digraph FrameGraph {\n";
        out << "    rankdir=LR;\n";
        out << "    node [fontname=\"Helvetica\", fontsize=10];\n";
        out << "    edge [fontname=\"Helvetica\", fontsize=8];\n\n";

        for (const PassNode &pass : mPassNodes) {
            const bool culled = !pass.ShouldExecute();

            out << "    P" << pass.mPassID.Get() << " [shape=box, style=\"filled,rounded\", fillcolor=\"" << (culled ? "#f0f0f0" : "#cfe2ff") << "\", label=\""
                << mPassNames[pass.mPassID.Get()].View();

            if (culled) {
                out << "\\n(culled)";
            } else {
                out << "\\n#" << pass.mExecutionIndex;
            }

            out << "\"];\n";
        }

        out << "\n";

        for (const ResourceNode &node : mResourceNodes) {
            const EntryState &state = mEntryStates[node.mResourceEntryID.Get()];

            out << "    R" << node.mResourceID.Get() << " [shape=ellipse, style=filled, fillcolor=\"" << (state.IsTransient ? "#d7f2d7" : "#ffe5b4")
                << "\", label=\"" << mResourceNames[node.mResourceID.Get()].View() << "\\n#" << node.mResourceID.Get() << "\"];\n";
        }

        out << "\n";

        for (const PassNode &pass : mPassNodes) {
            for (u32 i = 0; i < pass.mCreateCount; ++i) {
                out << "    P" << pass.mPassID.Get() << " -> R" << mCreates[pass.mCreateBegin + i].Get() << " [style=dashed, label=\"create\"];\n";
            }

            for (u32 i = 0; i < pass.mWriteCount; ++i) {
                const FrameGraphResourceID written = mWrites[pass.mWriteBegin + i].Resource;

                // A created resource already has a dashed "create" arrow; the implied write would duplicate it.
                if (!passCreatesResource(pass, written)) {
                    out << "    P" << pass.mPassID.Get() << " -> R" << written.Get() << " [label=\"write\"];\n";
                }
            }

            for (u32 i = 0; i < pass.mReadCount; ++i) {
                out << "    R" << mReads[pass.mReadBegin + i].Resource.Get() << " -> P" << pass.mPassID.Get() << " [label=\"read\"];\n";
            }
        }

        out << "}\n";

        return out.str();
    }

} // namespace Vulkyrie::detail
