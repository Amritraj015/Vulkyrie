module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.frame_graph.frame_graph_blackboard;

import std;
import vulkyrie.core.logger;
import vulkyrie.memory.allocators.arena_allocator;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;

export namespace Vulkyrie {

    /** @brief Stores data that passes share with each other, such as the handles of a G-buffer or of the shadow atlas.
     * Each value is found by its type, and the graph doesn't have to know about it.
     *
     * A blackboard only contains a few entries, so it uses an array with a linear search, which is faster here than a
     * hash map. An `unordered_map<type_index, any>` would allocate a node for every `Set`, and a second time for every
     * value that is too large for the buffer inside `std::any`, which is true for most pass data. The values are stored
     * in an arena instead. It grows by adding chunks, so references stay valid. */
    class FrameGraphBlackboard final {
    public:
        /** @brief Creates an empty blackboard.
         * @param arenaBytes The initial size of the arena. It grows if a frame needs more. */
        explicit FrameGraphBlackboard(size_t arenaBytes = 4096)
            : mArena{ arenaBytes, MemoryTag::Rendering } {
            mEntries.reserve(INITIAL_ENTRY_CAPACITY);
        }

        ~FrameGraphBlackboard() {
            runDestructors();
        }

        VE_DELETE_COPY(FrameGraphBlackboard);

        FrameGraphBlackboard(FrameGraphBlackboard &&) = default;
        FrameGraphBlackboard &operator=(FrameGraphBlackboard &&) = default;

        /** @brief Constructs a value of type T in the blackboard. There must not be one yet.
         * @returns A reference to the stored value, which is valid until the blackboard is cleared or destroyed. */
        template <typename T, typename... TArgs> T &Set(TArgs &&...args) {
            VASSERT(!Contains<T>(), "Blackboard already contains an entry for this type.");

            T *value = mArena.Emplace<T>(std::forward<TArgs>(args)...);

            Entry entry{ .TypeID = FrameGraphTypeID<T>(), .Data = value, .Destroy = nullptr };

            if constexpr (!std::is_trivially_destructible_v<T>) {
                entry.Destroy = [](void *data) { std::destroy_at(static_cast<T *>(data)); };
            }

            mEntries.push_back(entry);

            return *value;
        }

        /** @brief Returns the value of type T. It must exist in the blackboard. */
        template <typename T> [[nodiscard]] T &Get() {
            return const_cast<T &>(std::as_const(*this).template Get<T>());
        }

        /** @brief Returns the value of type T. It must exist in the blackboard. */
        template <typename T> [[nodiscard]] const T &Get() const {
            const T *value = TryGet<T>();

            VASSERT(nullptr != value, "Blackboard does not contain an entry for this type.");

            return *value;
        }

        /** @brief Returns a pointer to the value of type T, or nullptr if the blackboard has none. */
        template <typename T> [[nodiscard]] T *TryGet() {
            return const_cast<T *>(std::as_const(*this).template TryGet<T>());
        }

        // TODO: This needs to be re-written, this sucks!
        /** @brief Returns a pointer to the value of type T, or nullptr if the blackboard has none. */
        template <typename T> [[nodiscard]] const T *TryGet() const {
            const u16 typeID = FrameGraphTypeID<T>();

            for (const Entry &entry : mEntries) {
                if (entry.TypeID == typeID) {
                    return static_cast<const T *>(entry.Data);
                }
            }

            return nullptr;
        }

        /** @brief Returns whether the blackboard has a value of type T. */
        template <typename T> [[nodiscard]] bool Contains() const {
            return TryGet<T>() != nullptr;
        }

        /** @brief Destroys every value. The memory of the arena is kept, so the next frame doesn't allocate. */
        void Clear() {
            runDestructors();
            mEntries.clear();
            mArena.Reset();
        }

        /** @brief Returns the number of stored values. */
        [[nodiscard]] VE_INLINE size_t Size() const {
            return mEntries.size();
        }

    private:
        /** @brief The number of entries to reserve memory for. More than this is unusual. */
        static constexpr size_t INITIAL_ENTRY_CAPACITY = 16;

        /** @brief A stored value: its type id, its address in the arena, and the function that destroys it. */
        struct Entry {
        public:
            u16 TypeID = 0;
            void *Data = nullptr;
            void (*Destroy)(void *) = nullptr;
        };

        /** @brief Destroys every stored value. The memory in the arena is freed separately. */
        void runDestructors() {
            for (Entry &entry : mEntries) {
                if (entry.Destroy != nullptr) {
                    entry.Destroy(entry.Data);
                }
            }
        }

        /** @brief The stored entries. A lookup searches them one after another. */
        std::vector<Entry> mEntries;

        /** @brief The memory of the stored values. It grows by adding chunks, so references stay valid. */
        ArenaAllocator mArena;
    };

} // namespace Vulkyrie
