module;

#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

export module tests.renderer.shaders.shader_test_support;

import std;
import tests.core.temporary_directory;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.renderer.shaders.shader_library;

// Creates small valid shader files, so that the tests don't need a shader compiler.
export namespace Vulkyrie::RendererTests {

    // The numbers that SPIR-V uses for the stages, which it calls execution models.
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

    /** @brief Returns the bytes of a small valid SPIR-V file. All of its entry points run the same empty function.
     * @param generator A number in the header that identifies the tool that wrote the file. Any value is valid. */
    [[nodiscard]] std::vector<std::byte> CompiledShader(std::initializer_list<TestEntryPoint> entryPoints, u32 generator = 0) {
        // The header, `OpCapability Shader` and `OpMemoryModel Logical GLSL450`.
        std::vector<u32> words{ 0x07230203, 0x00010600, generator, 5, 0, 0x00020011, 1, 0x0003000E, 0, 1 };

        for (const TestEntryPoint &entryPoint : entryPoints) {
            // The name must end with at least one zero byte.
            std::vector<u32> name(entryPoint.Name.size() / sizeof(u32) + 1);
            std::memcpy(name.data(), entryPoint.Name.data(), entryPoint.Name.size());

            words.push_back(static_cast<u32>((3 + name.size()) << 16 | 15));
            words.push_back(entryPoint.Stage);
            words.push_back(3);
            words.append_range(name);
        }

        // The ids are 1 for `void`, 2 for the type of the function, 3 for the function and 4 for its only block.
        words.append_range(std::array<u32, 14>{ 0x00020013, 1, 0x00030021, 2, 1, 0x00050036, 1, 3, 0, 2, 0x000200F8, 4, 0x000100FD, 0x00010038 });

        const std::span<const std::byte> bytes = std::as_bytes(std::span{ words });

        return std::vector<std::byte>(bytes.begin(), bytes.end());
    }

    /** @brief Loads a shader file named `test.spv` with these entry points. `Find("test.<name>")` then returns each of
     * them.
     * @param library An empty library. */
    void LoadTestShaders(ShaderLibrary &library, std::initializer_list<TestEntryPoint> entryPoints) {
        const Tests::TemporaryDirectory directory;
        directory.Write("test.spv", CompiledShader(entryPoints));

        REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);
    }

} // namespace Vulkyrie::RendererTests
