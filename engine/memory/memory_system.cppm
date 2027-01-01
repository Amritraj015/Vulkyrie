export module vulkyrie.memory.memory_system;

export namespace Vulkyrie {

    /** @brief Starts and stops the memory library.
     *
     * Counting allocations also works without `Initialize`, because the counters and the replaced `operator new` and
     * `operator delete` only use static storage that is constant-initialized. This class gives `main` explicit
     * functions for startup and shutdown, as `Logger` and the profiler have them. Later phases will use them to set up
     * budgets, the allocator hooks of other libraries and the leak check.
     */
    class MemorySystem final {
    public:
        MemorySystem() = delete;

        /** @brief Logs that the memory library is ready. Call it once, after the logger was initialized. */
        static void Initialize();

        /** @brief Logs the final memory report. Call it when the program ends. */
        static void Shutdown();
    };

} // namespace Vulkyrie
