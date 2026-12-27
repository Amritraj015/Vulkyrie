export module vulkyrie.rhi.memory_types;

import std;
import vulkyrie.core.types;

export namespace Vulkyrie {

    enum class MemoryDomain : u8 {
        DeviceLocal,  // VRAM. Everything the GPU reads more than once.
        HostUpload,   // write-combined, CPU-write / GPU-read. Staging + per-frame constants.
        HostReadback, // cached, GPU-write / CPU-read. Query results, screenshots, GPU feedback.
        DeviceUpload, // resizable BAR: VRAM the CPU can write directly, or system memory when that is full. Best for small hot updates.
    };

    /** @brief What a transient resource needs from an aliasing allocator, as the driver reports it.
     *
     * Not a CPU-side estimate. A packer that guesses low places two resources overlapping when their real extents
     * do not fit, so this has to come from the backend: `vkGetDeviceImageMemoryRequirements` /
     * `vkGetDeviceBufferMemoryRequirements` answer it from a descriptor without creating anything. */
    struct ResourceMemoryRequirements {
    public:
        u64 Size = 0;

        /** @brief Must be a power of two. */
        u64 Alignment = 1;

        /** @brief Which memory types can back this resource, one bit per device memory type.
         *
         * Two resources may only share an allocation if their masks intersect, because the allocation is made from
         * one memory type. All-ones means "no constraint", which is what a backend without the notion reports. */
        u32 MemoryTypeBits = std::numeric_limits<u32>::max();
    };

    /** @brief Where a transient aliasing plan put a resource. Handed to resource types that opt into the placed
     * `Acquire` overload.
     *
     * Passed by value: trivially-copyable and small enough to travel in registers, where a reference would force it
     * into memory on a call the execute path makes once per acquired resource. */
    struct ResourcePlacement {
    public:
        /** @brief Byte offset into the block. Only meaningful when `IsAliased` is set. */
        u64 Offset = 0;

        /** @brief Which block the offset is into. The plan packs one block per distinct memory-type mask, since
         * resources that cannot be backed by the same memory type cannot share bytes. */
        u32 BlockIndex = 0;

        /** @brief Whether the plan placed this resource at all. False for imported resources, for types that report
         * no memory requirements, for resources no surviving pass touches, and on backends that cannot bind two
         * resources to one allocation (`B::kHasMemoryAliasing == false`) - in each case the resource type should
         * allocate exactly as it would without a plan. */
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
