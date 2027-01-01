module;

#include "vulkyrie_macros.hpp"

export module tests.support.profiler_session;

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.debug.profiler;

#if VE_PROFILING

export namespace Vulkyrie::Tests {

    /** @brief Turns the profiler on until the end of the scope. It starts without any times. The whole program shares
     * one profiler, so every test must turn it off again. */
    class ProfilerSession final {
    public:
        ProfilerSession() {
            Profiler::SetEnabled(true);
        }

        VE_DELETE_MOVE_AND_COPY(ProfilerSession);

        ~ProfilerSession() {
            Profiler::SetEnabled(false);
        }
    };

    /** @brief Returns the row with a name. There can also be rows from other code, such as the job system.
     * @param name The name.
     * @returns The row, or null if nothing was measured with this name. It is valid as long as the result of
     * `Profiler::Rows`. */
    [[nodiscard]] const ProfileRow *FindRow(std::string_view name) {
        const std::span<const ProfileRow> rows = Profiler::Rows();
        const auto row = std::ranges::find(rows, name, [](const ProfileRow &candidate) { return candidate.Name.View(); });

        return rows.end() == row ? nullptr : &*row;
    }

    /** @brief Returns the row with a name. If there is none, the test fails.
     * @param name The name.
     * @returns The row. It is valid as long as the result of `Profiler::Rows`. */
    [[nodiscard]] const ProfileRow &GetRow(std::string_view name) {
        const ProfileRow *row = FindRow(name);
        if (nullptr == row) throw std::runtime_error(std::format("Nothing was measured under \"{}\"", name));

        return *row;
    }

} // namespace Vulkyrie::Tests

#endif
