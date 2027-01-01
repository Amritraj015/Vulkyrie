module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.common.transient_registry;

import std;
import vulkyrie.core.logger;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.rhi.resource_types;
import vulkyrie.core.types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.memory_types;
import vulkyrie.rhi.pipeline_types;

export namespace Vulkyrie {

    /** @brief Identifies a registered texture descriptor.
     *
     * A descriptor is hashed once, when it is registered. After that, the id is a simple array index, so declaring a
     * transient resource in every frame needs no hashing. See `TransientRegistry`. */
    using TransientTextureID = Handle<struct TransientTextureTag>;

    /** @brief Identifies a registered buffer descriptor. It works like `TransientTextureID`. */
    using TransientBufferID = Handle<struct TransientBufferTag>;

    /** @brief Assigns an id to each descriptor of a transient resource, so that the work for a descriptor is only done
     * once and not in every frame.
     *
     * Registering a descriptor hashes it, checks whether it is already registered, asks the backend how much memory it
     * needs, and returns an id. After that, the id replaces the descriptor. The frame graph declares transient
     * resources with it, `Compile` uses it to read the memory requirements, and `TransientPool` uses it to find
     * matching resources. All three only need an array index.
     *
     * Register descriptors at startup, or when a descriptor changes. A resize, for example, leads to a new descriptor,
     * and the old id is then no longer used. The registry isn't thread-safe, and nothing should be registered while a
     * frame is being recorded.
     *
     * @tparam B The renderer backend that provides the memory requirements. */
    template <RendererBackend B> class TransientRegistry final {
    public:
        /** @brief Creates an empty registry.
         * @param context The backend's context, which is asked once for the memory requirements of each descriptor.
         * @param expectedTextures The number of texture descriptors to reserve memory for.
         * @param expectedBuffers The number of buffer descriptors to reserve memory for. */
        explicit TransientRegistry(typename B::Context &context, size_t expectedTextures, size_t expectedBuffers)
            : mContext(context) {
            mTextures.reserve(expectedTextures);
            mBuffers.reserve(expectedBuffers);
        }

        VE_DELETE_MOVE_AND_COPY(TransientRegistry);

        ~TransientRegistry() = default;

        /** @brief Registers a texture descriptor. If it is already registered, this returns its existing id.
         * @param descriptor The descriptor to register. */
        [[nodiscard]] TransientTextureID Register(const TextureDescriptor &descriptor) {
            return TransientTextureID{ registerIn(mTextures, mTexturesByHash, descriptor, [this](const TextureDescriptor &d) {
                return mContext.GetImageMemoryRequirements(d);
            }) };
        }

        /** @brief Registers a buffer descriptor. If it is already registered, this returns its existing id.
         * @param descriptor The descriptor to register. */
        [[nodiscard]] TransientBufferID Register(const BufferDescriptor &descriptor) {
            return TransientBufferID{ registerIn(mBuffers, mBuffersByHash, descriptor, [this](const BufferDescriptor &d) {
                return mContext.GetBufferMemoryRequirements(d);
            }) };
        }

        /** @brief Returns the descriptor that an id belongs to.
         * @param id The id of the descriptor. */
        [[nodiscard]] VE_INLINE const TextureDescriptor &Descriptor(TransientTextureID id) const {
            VASSERT(id.IsValid() && id.Get() < mTextures.size(), "Transient texture id is out of range; was it registered with this device?");

            return mTextures[id.Get()].Descriptor;
        }

        /** @brief Returns the descriptor that an id belongs to.
         * @param id The id of the descriptor. */
        [[nodiscard]] VE_INLINE const BufferDescriptor &Descriptor(TransientBufferID id) const {
            VASSERT(id.IsValid() && id.Get() < mBuffers.size(), "Transient buffer id is out of range; was it registered with this device?");

            return mBuffers[id.Get()].Descriptor;
        }

        /** @brief Returns the memory requirements of a descriptor. The backend was asked for them when the descriptor
         * was registered.
         * @param id The id of the descriptor. */
        [[nodiscard]] VE_INLINE const ResourceMemoryRequirements &Requirements(TransientTextureID id) const {
            VASSERT(id.IsValid() && id.Get() < mTextures.size(), "Transient texture id is out of range; was it registered with this device?");

            return mTextures[id.Get()].Requirements;
        }

        /** @brief Returns the memory requirements of a descriptor. The backend was asked for them when the descriptor
         * was registered.
         * @param id The id of the descriptor. */
        [[nodiscard]] VE_INLINE const ResourceMemoryRequirements &Requirements(TransientBufferID id) const {
            VASSERT(id.IsValid() && id.Get() < mBuffers.size(), "Transient buffer id is out of range; was it registered with this device?");

            return mBuffers[id.Get()].Requirements;
        }

        /** @brief Returns the number of registered texture descriptors. */
        [[nodiscard]] VE_INLINE u32 TextureCount() const noexcept {
            return static_cast<u32>(mTextures.size());
        }

        /** @brief Returns the number of registered buffer descriptors. */
        [[nodiscard]] VE_INLINE u32 BufferCount() const noexcept {
            return static_cast<u32>(mBuffers.size());
        }

    private:
        /** @brief A registered descriptor and everything that was derived from it. */
        template <typename TDescriptor> struct Registration final {
            TDescriptor Descriptor{};
            ResourceMemoryRequirements Requirements{};
        };

        /** @brief Registers a descriptor if it is new, and returns its index in any case.
         *
         * This is the only place that hashes a descriptor of a transient resource. It only runs during registration,
         * never during a frame.
         * @param registrations The registered descriptors, in the order of their ids.
         * @param byHash The indices of the descriptors with a certain hash, for finding duplicates.
         * @param descriptor The descriptor to register.
         * @param askBackend Called with the descriptor if it is new. It returns the memory requirements. */
        template <typename TDescriptor, typename TQuery>
        [[nodiscard]] u32 registerIn(std::vector<Registration<TDescriptor>> &registrations,
                                     std::unordered_map<u64, std::vector<u32>> &byHash,
                                     const TDescriptor &descriptor,
                                     TQuery &&askBackend) {
            const u64 hash = HashDescriptor(descriptor);

            std::vector<u32> &candidates = byHash[hash];

            // Different descriptors can have the same hash, so compare the descriptors themselves before returning an
            // existing id.
            for (const u32 index : candidates) {
                if (registrations[index].Descriptor == descriptor) {
                    return index;
                }
            }

            const auto index = static_cast<u32>(registrations.size());

            registrations.push_back(Registration<TDescriptor>{ .Descriptor = descriptor, .Requirements = askBackend(descriptor) });
            candidates.push_back(index);

            return index;
        }

        typename B::Context &mContext;

        std::vector<Registration<TextureDescriptor>> mTextures;
        std::vector<Registration<BufferDescriptor>> mBuffers;

        /** @brief Finds duplicates during registration. It isn't used for anything else. */
        std::unordered_map<u64, std::vector<u32>> mTexturesByHash;
        std::unordered_map<u64, std::vector<u32>> mBuffersByHash;
    };

} // namespace Vulkyrie
