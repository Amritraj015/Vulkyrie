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

        /** @brief The value for a pass or resource that has no position in the execution order. */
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

        // Reserve all memory now, so that a graph that is rebuilt in every frame stops allocating after the first one.
        // The factors are estimates: most resources are read by more than one pass, and most passes write fewer
        // resources than they read.
        mPassNodes.reserve(config.ExpectedPasses);
        mPassNames.reserve(config.ExpectedPasses);
        mResourceNodes.reserve(config.ExpectedResources);
        mResourceNames.reserve(config.ExpectedResources);
        mEntryStates.reserve(config.ExpectedResources);
        mImports.reserve(config.ExpectedResources);
        mLatestVersionOfEntry.reserve(config.ExpectedResources);
        mCreates.reserve(config.ExpectedResources);
        mReads.reserve(static_cast<size_t>(config.ExpectedResources) * 2);
        mWrites.reserve(config.ExpectedResources);
        mBarriers.reserve(static_cast<size_t>(config.ExpectedResources) * 2);
        mExecutionOrder.reserve(config.ExpectedPasses);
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
        // Continue with a number that this frame didn't use, so that none of its handles stay valid. The numbers start
        // again at 1 long before they run out, so 0 is never used. A handle could only become valid again after about
        // two billion passes.
        mImportNumber += static_cast<u32>(mPassNodes.size()) + 1;

        if (mImportNumber > std::numeric_limits<u32>::max() / 2) {
            mImportNumber = 1;
        }

        // Clear the statistics.
        mStats = {};

        // clear() keeps the capacity of every vector, so the next frame doesn't allocate.
        mPassNodes.clear();
        mPassNames.clear();
        mResourceNodes.clear();
        mResourceNames.clear();
        mEntryStates.clear();
        mImports.clear();
        mLatestVersionOfEntry.clear();
        mCreates.clear();
        mReads.clear();
        mWrites.clear();
        mBarriers.clear();
        mExecutionOrder.clear();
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
        // All accesses of a pass must be next to each other in these arrays. That is always the case if the setup
        // function of one pass ends before the next one starts, which this checks.
        VASSERT(passNode.mCreateBegin + passNode.mCreateCount == mCreates.size(), "Frame graph create range is not contiguous; was AddPass re-entered?");
        VASSERT(passNode.mReadBegin + passNode.mReadCount == mReads.size(), "Frame graph read range is not contiguous; was AddPass re-entered?");
        VASSERT(passNode.mWriteBegin + passNode.mWriteCount == mWrites.size(), "Frame graph write range is not contiguous; was AddPass re-entered?");
    }

    FrameGraphResourceID FrameGraphCore::createResourceNode(StaticString name, FrameGraphResourceEntryID entryID, FrameGraphPassID producer) {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        const auto resourceID = FrameGraphResourceID{ static_cast<u32>(mResourceNodes.size()) };

        mResourceNames.push_back(name);
        mResourceNodes.push_back(ResourceNode{ resourceID, entryID, producer });

        if (mLatestVersionOfEntry.size() <= entryID.Get()) {
            mLatestVersionOfEntry.resize(entryID.Get() + 1, FrameGraphResourceID{});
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

        // Every version has the same name.
        return createResourceNode(name, entryID, producer);
    }

    bool FrameGraphCore::checkUsable(const PassNode &passNode, FrameGraphUntypedHandle handle) const {
        if (!IsFromThisFrame(handle)) [[unlikely]] {
            ReportInvalid(std::format("The pass \"{}\" reads or writes a resource through a handle that is empty or from an earlier frame.",
                                      GetPassName(passNode.mPassID)));

            return false;
        }

        // Only the latest version of a resource may be used, so a handle to any earlier one is stale.
        // `createResourceNode` updates the latest version.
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
        // An empty usage doesn't specify anything, not even a queue, so it can't contradict the other usage.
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
        // Usually, another pass produced the resource, and no search is needed.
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
            // Code outside of the graph can see an imported resource, so writing one is always a side effect.
            passNode.MarkSideEffect();
        }

        if (passCreatesResource(passNode, handle.ID)) {
            return { .ID = RegisterWrite(passNode, handle.ID, usage), .DeclaredBy = passNumber };
        }

        // The pass didn't create this resource, so the write reads the current version and produces a new one. That
        // puts all passes that modify the same resource in a fixed order, and makes it possible to detect a stale
        // handle.
        const FrameGraphResourceID previous = registerRead(passNode, handle.ID, ResourceUsage{});

        return { .ID = RegisterWrite(passNode, createNextVersion(previous, passNode.GetPassID()), usage), .DeclaredBy = passNumber };
    }

    // ===========================================================================================
    // Mistakes
    // ===========================================================================================

    void FrameGraphCore::ReportInvalid(std::string_view message) const {
        VASSERT(false, "Invalid frame graph: {}", message);

        // Only log the first mistake, because one mistake often causes others, and the next frame usually repeats it.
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

        const u32 passCount = static_cast<u32>(mPassNodes.size());
        mStats.PassesDeclared = passCount;
        mStats.PassesCulled = passCount - static_cast<u32>(GetExecutionOrder().size());

        computeResourceLifetimes();

        // Build the aliasing plan before the barriers. If a transient resource takes over memory from another one, its
        // first use must discard the old contents, and only the plan knows which resources do that.
        buildAliasingPlan();
        buildBarriers();

        mCompiled = true;
    }

    void FrameGraphCore::computeReferenceCounts() {
        for (PassNode &pass : mPassNodes) {
            // Creating a resource also registers a write, so the list of writes already contains each output exactly
            // once. If created resources were counted as well, a single output would count twice, and the pass could
            // never be culled.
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

            // An imported resource has no producer in the graph.
            if (!producerID.IsValid()) {
                continue;
            }

            PassNode &producer = mPassNodes[producerID.Get()];

            if (producer.mHasSideEffects) {
                continue;
            }

            VASSERT(producer.mLiveOutputCount >= 1, "Pass producer has no live outputs left to decrement.");

            // The assert above doesn't exist in Release. Without this check, the decrement would wrap around to
            // 0xFFFFFFFF, and the pass would count as used.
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
        // No sort is needed, because the order in which the passes were added already satisfies every dependency. A
        // pass can only read what an earlier pass wrote, because it needs the handle that the earlier pass returned. It
        // can't read a version that has been overwritten since, because `checkUsable` rejects the old handle.
        for (PassNode &pass : mPassNodes) {
            if (pass.ShouldExecute()) {
                pass.mExecutionIndex = static_cast<u32>(mExecutionOrder.size());
                mExecutionOrder.push_back(pass.mPassID.Get());
            }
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
        // This is empty if the backend doesn't support memory aliasing.
        if (mAliasCandidates.empty()) {
            return;
        }

        // A resource that isn't used by any remaining pass needs no memory.
        std::erase_if(mAliasCandidates, [this](const AliasCandidate &candidate) { return mEntryStates[candidate.EntryIndex].FirstUse == UNORDERED; });

        for (AliasCandidate &candidate : mAliasCandidates) {
            const EntryState &state = mEntryStates[candidate.EntryIndex];
            candidate.FirstUse = state.FirstUse;
            candidate.LastUse = state.LastUse;
        }

        mAliasPredecessorBegin.assign(mEntryStates.size(), 0);
        mAliasPredecessorCount.assign(mEntryStates.size(), 0);

        // Sort by the mask of memory types first, and then from the largest to the smallest resource.
        //
        // Each block is one allocation from a single memory type, so resources that need different memory types can't
        // share memory. Every distinct mask therefore gets its own block. This can waste some memory, because a
        // resource that fits into two blocks is only put into one. But it never puts a resource into memory that it
        // can't use, such as a render target in device-local memory into the block of a host-visible readback buffer.
        //
        // Placing the largest resources first leaves gaps that smaller ones can fill later. The alternative would be to
        // go through the resources by first use and give each one a whole region that is free again. Each region would
        // then be as large as the largest resource that ever uses it. In a frame with both 32 MB render targets and 4
        // KB buffers, that would need several times as much memory.
        std::ranges::sort(mAliasCandidates, [](const AliasCandidate &lhs, const AliasCandidate &rhs) {
            if (lhs.MemoryTypeBits != rhs.MemoryTypeBits) {
                return lhs.MemoryTypeBits < rhs.MemoryTypeBits;
            }

            if (lhs.Size != rhs.Size) {
                return lhs.Size > rhs.Size;
            }

            // If two resources are equal so far, compare their first use and then their index, so that the plan is
            // always the same.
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

            // Offsets are relative to the block, so each block starts with an empty list.
            mAliasPlacements.clear();

            u64 highWater = 0;

            for (u32 index = blockBegin; index < blockEnd; ++index) {
                AliasCandidate &candidate = mAliasCandidates[index];
                u64 offset = 0;

                // Go through the resources that were already placed, in the order of their offsets. Move past each one
                // whose lifetime overlaps with this candidate, until there is a gap that is large enough. Because of
                // the order, the first such gap is also the lowest one.
                for (const u32 placedIndex : mAliasPlacements) {
                    const AliasCandidate &placed = mAliasCandidates[placedIndex];

                    // Check this before the lifetimes. All remaining resources start at this offset or later, so none
                    // of them can reach into the gap, and the search is done.
                    if (placed.Offset >= offset + candidate.Size) {
                        break;
                    }

                    // Their lifetimes don't overlap, so they may share memory.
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

            // Calculate the peak number of live bytes in this block, by adding up how the number changes at each
            // position in the execution order. The block can't be smaller than that. The peaks of all blocks are added
            // up, because one block can't use the memory of another one.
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

            // For each candidate, store all resources that used the same memory before it, so that `buildBarriers` can
            // wait for all of them. The most recent one isn't enough. If a large resource takes over the memory of
            // several smaller ones, nothing orders those smaller ones relative to each other, so the GPU may still be
            // using any of them.
            for (u32 index = blockBegin; index < blockEnd; ++index) {
                const AliasCandidate &candidate = mAliasCandidates[index];

                const auto begin = static_cast<u32>(mAliasPredecessors.size());
                const u64 candidateEnd = candidate.Offset + candidate.Size;

                // Search the list that is sorted by offset and not the one that is sorted by size. The search can then
                // stop at the first resource that starts after the end of this candidate.
                for (const u32 placedIndex : mAliasPlacements) {
                    const AliasCandidate &other = mAliasCandidates[placedIndex];

                    if (other.Offset >= candidateEnd) {
                        break;
                    }

                    // A candidate never finds itself here, because its last use is never before its first use.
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

            // This transient resource takes over memory from others, so its first declared use must discard the old
            // contents. The barrier has to wait for the stages and accesses of all previous users. Its old layout stays
            // `Undefined`, because the old contents belonged to other resources.
            if (!mAliasPredecessors.empty() && mAliasPredecessorCount[entryIndex] > 0) {
                const u32 begin = mAliasPredecessorBegin[entryIndex];

                for (u32 i = 0; i < mAliasPredecessorCount[entryIndex]; ++i) {
                    const ResourceUsage &predecessor = mCurrentUsages[mAliasPredecessors[begin + i].Get()];

                    before.Stages |= predecessor.Stages;
                    before.Access |= predecessor.Access;
                }

                // Only the first use needs this. After that, the resource has ordinary transitions.
                mAliasPredecessorCount[entryIndex] = 0;
                aliasing = true;
            }

            // Repeating the same read needs no barrier. Repeating the same write does, because otherwise the second
            // write could overtake the first one. If the memory belonged to another resource before, a barrier is
            // always needed, because the backend can't know that the contents have changed.
            if (!aliasing && current == desired && !IsWriteAccess(desired.Access)) {
                return;
            }

            mBarriers.push_back(ResourceBarrier{ .Entry = FrameGraphResourceEntryID{ entryIndex }, .Before = before, .After = desired });

            current = desired;
        };

        const auto addUsage = [this](FrameGraphPassID passID, const ResourceAccess &access) {
            // Without a declared usage, there is nothing to wait for. This is the case for every access in a graph
            // without usages, and for the read that `Write` only adds for the order. A barrier for it would move the
            // image to `Undefined`, and its contents would be lost.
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

            // Collect all accesses of the pass first, and then add one barrier per resource, because two barriers in
            // the same batch have no defined order.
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

                // A created resource already has a dashed "create" arrow, so don't draw another one for the write that
                // belongs to it.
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
