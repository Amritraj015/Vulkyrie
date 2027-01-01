module;

#include "vulkyrie_macros.hpp"

export module tests.support.profiler_session;

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.debug.profiler;

#if VE_PROFILING

export namespace Vulkyrie::Tests {

    /** @brief Turns the profiler on, with no times in it, until the end of the scope. The whole program shares one profiler, so nobody may
     * leave it on. */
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

    /** @brief Returns the row of a name, or null if nothing was measured under it. Other code can have rows too, such as the job system.
     * @param name The name.
     * @returns The row, which is valid as long as `Profiler::Rows` is. */
    [[nodiscard]] const ProfileRow *FindRow(std::string_view name) {
        const std::span<const ProfileRow> rows = Profiler::Rows();
        const auto row = std::ranges::find(rows, name, [](const ProfileRow &candidate) { return candidate.Name.View(); });

        return rows.end() == row ? nullptr : &*row;
    }

    /** @brief Returns the row of a name. Without one, the test fails.
     * @param name The name.
     * @returns The row, which is valid as long as `Profiler::Rows` is. */
    [[nodiscard]] const ProfileRow &GetRow(std::string_view name) {
        const ProfileRow *row = FindRow(name);
        if (nullptr == row) throw std::runtime_error(std::format("Nothing was measured under \"{}\"", name));

        return *row;
    }

} // namespace Vulkyrie::Tests

#endif
