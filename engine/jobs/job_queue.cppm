module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.jobs.job_system:internal.job_queue;

import std;
import vulkyrie.core.logger;
import vulkyrie.jobs.job;
import vulkyrie.core.types;

namespace Vulkyrie {

    /** @brief A Chase-Lev work-stealing deque of packed job handles, with a fixed capacity.
     *
     * Each participating thread has one. The owning thread pushes and pops at the bottom, so it runs the newest job
     * first, whose data is most likely still in its cache. Other threads, called thieves, steal the oldest job from the
     * top with a CAS.
     *
     * The memory ordering follows Lê, Pop, Cocchini and Nardelli, "Correct and Efficient Work-Stealing for Weak Memory
     * Models" (PPoPP'13):
     * - The buffer slots are relaxed atomics, so a thief that reads a slot during a write is still defined behavior.
     * - In `TryPop`, a seq_cst fence orders the owner's decrement of bottom against the thieves' reads of top.
     * - In `TrySteal`, a seq_cst CAS on `_top` decides who gets the last element.
     *
     * The capacity is a power of two and never grows, so an index only needs a mask. The job system makes each queue
     * large enough for every job in the pool, so a full queue means that there is a bug elsewhere. Callers still handle
     * a failed `TryPush` by running the job inline.
     */
    class JobQueue final {
    public:
        /** @brief Creates a deque with `capacity` slots, which must be a power of two. */
        explicit JobQueue(std::size_t capacity)
            : _mask(capacity - 1)
            , _slots(new std::atomic<u64>[capacity]) {
            VASSERT(std::has_single_bit(capacity), "JobQueue capacity must be a power of two.");
        }

        VE_DELETE_MOVE_AND_COPY(JobQueue);

        ~JobQueue() = default;

        /** @brief Pushes a packed handle at the bottom. Only the owning thread may call this.
         * @param packedHandle The job to make available.
         * @returns False if the deque is full. The caller should then run the job inline.
         */
        [[nodiscard]] VE_INLINE bool TryPush(u64 packedHandle) {
            const i64 bottom = _bottom.load(std::memory_order_relaxed);
            const i64 top = _top.load(std::memory_order_acquire);

            if (bottom - top > static_cast<i64>(_mask)) {
                return false; // The deque is full.
            }

            _slots[static_cast<std::size_t>(bottom) & _mask].store(packedHandle, std::memory_order_relaxed);

            // This release store publishes the slot together with the new bottom.
            _bottom.store(bottom + 1, std::memory_order_release);
            return true;
        }

        /** @brief Pops the handle that was pushed last. Only the owning thread may call this.
         * @returns The packed handle, or `std::nullopt` if the deque was empty or a thief took the last element first.
         */
        [[nodiscard]] VE_INLINE std::optional<u64> TryPop() {
            const i64 bottom = _bottom.load(std::memory_order_relaxed) - 1;
            _bottom.store(bottom, std::memory_order_relaxed);

            // All threads must see the smaller bottom before the owner reads top. Otherwise, a thief and the owner
            // could both take the last element.
            std::atomic_thread_fence(std::memory_order_seq_cst);

            i64 top = _top.load(std::memory_order_relaxed);

            if (top > bottom) {
                // The deque is empty, so restore bottom.
                _bottom.store(bottom + 1, std::memory_order_relaxed);
                return std::nullopt;
            }

            u64 packedHandle = _slots[static_cast<std::size_t>(bottom) & _mask].load(std::memory_order_relaxed);

            if (top == bottom) {
                // This is the last element. Compete with the thieves for it, with the same CAS that they use.
                const bool won = _top.compare_exchange_strong(top, top + 1, std::memory_order_seq_cst, std::memory_order_relaxed);
                _bottom.store(bottom + 1, std::memory_order_relaxed);

                if (!won) {
                    return std::nullopt;
                }
            }

            return packedHandle;
        }

        /** @brief Steals the oldest handle. Any thread may call this.
         * @returns The packed handle, or `std::nullopt` if the deque looked empty or another thread was faster.
         */
        [[nodiscard]] VE_INLINE std::optional<u64> TrySteal() {
            i64 top = _top.load(std::memory_order_acquire);

            // Top must be read before bottom. This fence pairs with the one in TryPop.
            std::atomic_thread_fence(std::memory_order_seq_cst);

            const i64 bottom = _bottom.load(std::memory_order_acquire);

            if (top >= bottom) {
                return std::nullopt; // The deque is empty.
            }

            // Read the slot before claiming it. If the CAS succeeds, this value was the valid element.
            const u64 packedHandle = _slots[static_cast<std::size_t>(top) & _mask].load(std::memory_order_relaxed);

            if (!_top.compare_exchange_strong(top, top + 1, std::memory_order_seq_cst, std::memory_order_relaxed)) {
                // Another thief or the owner was faster.
                return std::nullopt;
            }

            return packedHandle;
        }

        /** @brief Returns whether the deque looks empty. The answer is only approximate, so it may only be used to
         * decide whether a thread should sleep, never for correctness. */
        [[nodiscard]] VE_INLINE bool LooksEmpty() const {
            return _top.load(std::memory_order_acquire) >= _bottom.load(std::memory_order_acquire);
        }

    private:
        /** @brief The end that thieves steal from. Thieves and the owner claim elements with a CAS on it. */
        alignas(VE_CACHE_LINE_SIZE) std::atomic<i64> _top{ 0 };

        /** @brief The owner's end. Only the owning thread writes it. It is on a different cache line than `_top`. */
        alignas(VE_CACHE_LINE_SIZE) std::atomic<i64> _bottom{ 0 };

        /** @brief The mask that turns a position into an index. It is the capacity minus one. */
        alignas(VE_CACHE_LINE_SIZE) std::size_t _mask;

        /** @brief The slots. They are relaxed atomics, so that a late thief may read a slot while the owner writes it.
         */
        Scope<std::atomic<u64>[]> _slots;
    };

} // namespace Vulkyrie
