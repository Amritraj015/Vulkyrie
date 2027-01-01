module;

#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

export module tests.core.temporary_directory;

import std;

export namespace Vulkyrie::Tests {

    /** @brief A new, empty directory. It is deleted with everything in it at the end of the test. */
    class TemporaryDirectory final {
    public:
        TemporaryDirectory() {
            std::random_device random;

            // `create_directory` returns false if the directory already exists, for example because a test in another
            // process has created it.
            do {
                mPath = std::filesystem::temp_directory_path() / std::format("vulkyrie-tests-{:08x}{:08x}", random(), random());
            } while (!std::filesystem::create_directory(mPath));
        }

        VE_DELETE_MOVE_AND_COPY(TemporaryDirectory);

        ~TemporaryDirectory() {
            std::error_code error;
            std::filesystem::remove_all(mPath, error);
        }

        [[nodiscard]] const std::filesystem::path &Path() const {
            return mPath;
        }

        void Write(const std::filesystem::path &name, std::span<const std::byte> bytes) const {
            std::ofstream file(mPath / name, std::ios::binary);
            file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            file.close();

            REQUIRE(file.good());
        }

    private:
        std::filesystem::path mPath;
    };

} // namespace Vulkyrie::Tests
