export module vulkyrie.rhi.memory_types;

import std;
import vulkyrie.core.types;

export namespace Vulkyrie {

    enum class MemoryDomain : u8 {
        // VRAM. Use it for everything that the GPU reads more than once.
        DeviceLocal,
        // Write-combined memory that the CPU writes and the GPU reads. Use it for staging buffers and per-frame
        // constants.
        HostUpload,
        // Cached memory that the GPU writes and the CPU reads. Use it for query results, screenshots and GPU feedback.
        HostReadback,
        // VRAM that the CPU can write directly (resizable BAR), or system memory if that is full. Use it for small data
        // that changes often.
        DeviceUpload,
    };

    /** @brief The size, the alignment and the memory types that a transient resource needs if it shares memory with
     * others.
     *
     * These values must come from the driver and can't be estimated on the CPU. If an estimate is too small, two
     * resources overlap in memory. Vulkan provides them without creating the resource, through
     * `vkGetDeviceImageMemoryRequirements` and `vkGetDeviceBufferMemoryRequirements`. */
    struct ResourceMemoryRequirements {
    public:
        u64 Size = 0;

        /** @brief The alignment, which must be a power of two. */
        u64 Alignment = 1;

        /** @brief The memory types that this resource can use. Each bit stands for one memory type of the device.
         *
         * An allocation is made from a single memory type, so two resources can only share one if their masks have a
         * bit in common. If all bits are set, there is no restriction. A backend without memory types always returns
         * that. */
        u32 MemoryTypeBits = std::numeric_limits<u32>::max();
    };

    /** @brief Where the plan for memory aliasing puts a transient resource. Resource types whose `Acquire` takes a
     * placement receive it.
     *
     * Pass it by value. It is trivially copyable and small enough for registers, and `Acquire` is called once for each
     * resource in every frame. */
    struct ResourcePlacement {
    public:
        /** @brief The offset in the block, in bytes. It only has a meaning if `IsAliased` is set. */
        u64 Offset = 0;

        /** @brief The block that the offset refers to. The plan has one block for each distinct mask of memory types,
         * because resources that need different memory types can't share memory. */
        u32 BlockIndex = 0;

        /** @brief Whether the plan gave this resource a place. If not, the resource type should allocate as if there
         * were no plan. This is false in the following cases:
         * - The resource is imported.
         * - Its type doesn't report memory requirements.
         * - No pass that survived culling uses it.
         * - The backend can't bind two resources to the same memory (`B::kHasMemoryAliasing == false`). */
        bool IsAliased = false;
    };

    static_assert(std::is_trivially_copyable_v<ResourcePlacement>, "ResourcePlacement must be trivially copyable so it can be passed in registers.");

    // struct HeapDescriptor {
    //     std::string_view DebugName;
    //     u64 SizeBytes = 0;
    //     MemoryDomain Domain = MemoryDomain::DeviceLocal;
    // };

    struct MemoryStats {
        u64 DeviceLocalUsed = 0;
        u64 DeviceLocalBudget = 0;
        u64 HostVisibleUsed = 0;
        u64 AllocationCount = 0;
        u64 BlockCount = 0;
    };

} // namespace Vulkyrie
