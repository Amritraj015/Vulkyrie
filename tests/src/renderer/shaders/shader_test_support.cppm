module;

#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

export module tests.renderer.shaders.shader_test_support;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.renderer.shaders.shader_library;

// Small valid shader files, so that a test needs no shader compiler.
export namespace Vulkyrie::RendererTests {

    // The numbers SPIR-V gives the stages (its "execution models").
    inline constexpr u32 kVertex = 0;
    inline constexpr u32 kTessellationControl = 1;
    inline constexpr u32 kTessellationEvaluation = 2;
    inline constexpr u32 kFragment = 4;
    inline constexpr u32 kCompute = 5;
    inline constexpr u32 kTask = 5364;
    inline constexpr u32 kMesh = 5365;

    struct TestEntryPoint final {
        u32 Stage;
        std::string_view Name;
    };

    /** @brief Returns the bytes of a small valid SPIR-V file. Its entry points all run one empty function.
     * @param generator A number in the header that tools use to say who wrote the file. Any value is valid. */
    [[nodiscard]] std::vector<std::byte> CompiledShader(std::initializer_list<TestEntryPoint> entryPoints, u32 generator = 0) {
        // The header, `OpCapability Shader` and `OpMemoryModel Logical GLSL450`.
        std::vector<u32> words{ 0x07230203, 0x00010600, generator, 5, 0, 0x00020011, 1, 0x0003000E, 0, 1 };

        for (const TestEntryPoint &entryPoint : entryPoints) {
            // The name, ending in at least one zero byte.
            std::vector<u32> name(entryPoint.Name.size() / sizeof(u32) + 1);
            std::memcpy(name.data(), entryPoint.Name.data(), entryPoint.Name.size());

            words.push_back(static_cast<u32>((3 + name.size()) << 16 | 15));
            words.push_back(entryPoint.Stage);
            words.push_back(3);
            words.append_range(name);
        }

        // `void` is 1, the function's type is 2, the function is 3 and its only block is 4.
        words.append_range(std::array<u32, 14>{ 0x00020013, 1, 0x00030021, 2, 1, 0x00050036, 1, 3, 0, 2, 0x000200F8, 4, 0x000100FD, 0x00010038 });

        const std::span<const std::byte> bytes = std::as_bytes(std::span{ words });

        return std::vector<std::byte>(bytes.begin(), bytes.end());
    }

    /** @brief A new, empty directory, deleted with everything in it at the end of the test. */
    class TemporaryDirectory final {
    public:
        TemporaryDirectory() {
            std::random_device random;

            // `create_directory` returns false for one that exists, such as that of a test in another process.
            do {
                mPath = std::filesystem::temp_directory_path() / std::format("vulkyrie-shader-tests-{:08x}{:08x}", random(), random());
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

    /** @brief Loads one shader file, `test.spv`, with these entry points. `Find("test.<name>")` returns each of them.
     * @param library An empty library. */
    void LoadTestShaders(ShaderLibrary &library, std::initializer_list<TestEntryPoint> entryPoints) {
        const TemporaryDirectory directory;
        directory.Write("test.spv", CompiledShader(entryPoints));

        REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);
    }

} // namespace Vulkyrie::RendererTests
