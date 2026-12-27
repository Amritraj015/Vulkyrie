#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.renderer.shaders.shader_library;
import vulkyrie.rhi.shader_types;

using namespace Vulkyrie;

// The blobs point into the library, so a copy would point into the original.
static_assert(!std::is_copy_constructible_v<ShaderLibrary> && !std::is_copy_assignable_v<ShaderLibrary>);

namespace {

    // The numbers SPIR-V gives the stages (its "execution models").
    constexpr u32 kVertex = 0;
    constexpr u32 kFragment = 4;
    constexpr u32 kCompute = 5;

    // An OpenCL stage. Vulkan has no use for it.
    constexpr u32 kKernel = 6;

    struct TestEntryPoint final {
        u32 Stage;
        std::string_view Name;
    };

    /** @brief Returns the bytes of a small valid SPIR-V file. Its entry points all run one empty function.
     * @param generator A number in the header that tools use to say who wrote the file. Any value is valid. */
    [[nodiscard]] std::vector<std::byte> compiledShader(std::initializer_list<TestEntryPoint> entryPoints, u32 generator = 0) {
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
                mPath = std::filesystem::temp_directory_path() / std::format("vulkyrie-shader-library-tests-{:08x}{:08x}", random(), random());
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

    /** @brief Returns whether the entry point's name lies inside the shader's own bytes, which live as long as the library. */
    [[nodiscard]] bool nameIsInBytes(const ShaderBlob &blob) {
        const auto *name = reinterpret_cast<const std::byte *>(blob.EntryPoint);
        const std::byte *begin = blob.Bytes.data();

        return std::greater_equal<>{}(name, begin) && std::less<>{}(name, begin + blob.Bytes.size());
    }

    /** @brief Returns the `SourceHash` of `shader.main` when `shader.spv` holds these bytes. */
    [[nodiscard]] u64 sourceHashOf(std::span<const std::byte> bytes) {
        const TemporaryDirectory directory;
        directory.Write("shader.spv", bytes);

        ShaderLibrary library;
        REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

        const ShaderEntry *shader = library.Find("shader.main");
        REQUIRE(shader != nullptr);

        return shader->Key.SourceHash;
    }

} // namespace

TEST_CASE("ShaderLibrary::Load - finds both entry points of the engine's triangle shader", "[renderer][shaderlibrary]") {
    ShaderLibrary library;
    REQUIRE(library.Load(std::filesystem::path{ VULKYRIE_TESTS_DIRECTORY } / "assets" / "shaders") == StatusCode::Successful);

    const ShaderEntry *vertex = library.Find("triangle.vertexMain");
    REQUIRE(vertex != nullptr);
    CHECK(vertex->Blob.Stage == ShaderStage::Vertex);
    CHECK(std::string_view{ vertex->Blob.EntryPoint } == "vertexMain");

    const ShaderEntry *fragment = library.Find("triangle.fragmentMain");
    REQUIRE(fragment != nullptr);
    CHECK(fragment->Blob.Stage == ShaderStage::Fragment);
    CHECK(std::string_view{ fragment->Blob.EntryPoint } == "fragmentMain");

    CHECK(vertex->Key.SourceHash != fragment->Key.SourceHash);
}

TEST_CASE("ShaderLibrary::Load - fills in the blob and the key of every entry point", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> bytes = compiledShader({ { kVertex, "vertexMain" }, { kFragment, "fragmentMain" }, { kCompute, "cull" } });

    const TemporaryDirectory directory;
    directory.Write("mesh.spv", bytes);

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

    std::set<u64> hashes;

    for (const auto &[name, stage] :
         { std::pair{ "vertexMain", ShaderStage::Vertex }, std::pair{ "fragmentMain", ShaderStage::Fragment }, std::pair{ "cull", ShaderStage::Compute } }) {
        CAPTURE(name);

        const ShaderEntry *shader = library.Find(std::format("mesh.{}", name));
        REQUIRE(shader != nullptr);

        CHECK(std::ranges::equal(shader->Blob.Bytes, bytes));
        CHECK(shader->Blob.Stage == stage);
        CHECK(std::string_view{ shader->Blob.EntryPoint } == name);

        CHECK(shader->Key.Valid());
        CHECK(shader->Key.ShaderStage == stage);
        CHECK(shader->Key.ShaderTarget == ShaderTarget::SpirV);

        hashes.insert(shader->Key.SourceHash);
    }

    // The bytes are the same for all three, so only the names tell the hashes apart.
    CHECK(hashes.size() == 3);
}

TEST_CASE("ShaderLibrary::Load - recognises every stage", "[renderer][shaderlibrary]") {
    constexpr std::array<std::pair<u32, ShaderStage>, 16> kStages{ {
        { 0, ShaderStage::Vertex },
        { 1, ShaderStage::TessellationControl },
        { 2, ShaderStage::TessellationEvaluation },
        { 3, ShaderStage::Geometry },
        { 4, ShaderStage::Fragment },
        { 5, ShaderStage::Compute },
        { 5267, ShaderStage::Task }, // NVIDIA's own task and mesh stages, then the shared ones.
        { 5268, ShaderStage::Mesh },
        { 5364, ShaderStage::Task },
        { 5365, ShaderStage::Mesh },
        { 5313, ShaderStage::RayTracing }, // Ray generation, intersection, any hit, closest hit, miss and callable.
        { 5314, ShaderStage::RayTracing },
        { 5315, ShaderStage::RayTracing },
        { 5316, ShaderStage::RayTracing },
        { 5317, ShaderStage::RayTracing },
        { 5318, ShaderStage::RayTracing },
    } };

    const TemporaryDirectory directory;

    for (const auto &[number, stage] : kStages) {
        directory.Write(std::format("stage{}.spv", number), compiledShader({ { number, "main" } }));
    }

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

    for (const auto &[number, stage] : kStages) {
        CAPTURE(number);

        const ShaderEntry *shader = library.Find(std::format("stage{}.main", number));
        REQUIRE(shader != nullptr);

        CHECK(shader->Blob.Stage == stage);
        CHECK(shader->Key.ShaderStage == stage);
    }
}

TEST_CASE("ShaderLibrary::Load - keeps every blob valid however many files it loads", "[renderer][shaderlibrary]") {
    constexpr u32 kFileCount = 100;

    const TemporaryDirectory directory;

    for (u32 i = 0; i < kFileCount; ++i) {
        directory.Write(std::format("shader{}.spv", i), compiledShader({ { kCompute, "main" } }, i));
    }

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

    for (u32 i = 0; i < kFileCount; ++i) {
        CAPTURE(i);

        const ShaderEntry *shader = library.Find(std::format("shader{}.main", i));
        REQUIRE(shader != nullptr);

        CHECK(std::ranges::equal(shader->Blob.Bytes, compiledShader({ { kCompute, "main" } }, i)));

        // Checked before the name is read: anywhere else, it would be memory that the library doesn't keep.
        REQUIRE(nameIsInBytes(shader->Blob));
        CHECK(std::string_view{ shader->Blob.EntryPoint } == "main");
    }
}

TEST_CASE("ShaderLibrary::Load - gives a shader a new key only when its contents change", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> original = compiledShader({ { kCompute, "main" } }, 1);
    const std::vector<std::byte> edited = compiledShader({ { kCompute, "main" } }, 2);

    CHECK(sourceHashOf(original) == sourceHashOf(original));
    CHECK(sourceHashOf(original) != sourceHashOf(edited));
}

TEST_CASE("ShaderLibrary::Load - reads only the .spv files directly in the directory", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> shader = compiledShader({ { kCompute, "main" } });

    const TemporaryDirectory directory;
    directory.Write("shader.spv", shader);
    directory.Write("shader.spv.json", std::as_bytes(std::span{ "{}" }));
    directory.Write("notes.txt", std::as_bytes(std::span{ "not a shader" }));

    std::filesystem::create_directory(directory.Path() / "nested");
    directory.Write(std::filesystem::path{ "nested" } / "other.spv", shader);

    // A directory, despite its name.
    std::filesystem::create_directory(directory.Path() / "directory.spv");

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

    CHECK(library.Find("shader.main") != nullptr);
    CHECK(library.Find("other.main") == nullptr);
}

TEST_CASE("ShaderLibrary::Load - accepts an empty directory", "[renderer][shaderlibrary]") {
    const TemporaryDirectory directory;

    ShaderLibrary library;
    CHECK(library.Load(directory.Path()) == StatusCode::Successful);
}

TEST_CASE("ShaderLibrary::Load - reports a directory it can't open", "[renderer][shaderlibrary]") {
    const TemporaryDirectory directory;
    directory.Write("shader.spv", compiledShader({ { kCompute, "main" } }));

    ShaderLibrary library;
    CHECK(library.Load(directory.Path() / "missing") == StatusCode::FailedToLoadSpirvShaders);

    // A file, not a directory.
    CHECK(library.Load(directory.Path() / "shader.spv") == StatusCode::FailedToLoadSpirvShaders);
}

TEST_CASE("ShaderLibrary::Load - rejects a file that isn't a valid shader", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> valid = compiledShader({ { kCompute, "main" } });
    const std::span<const std::byte> bytes{ valid };

    std::vector<std::byte> wrongFirstWord = valid;
    wrongFirstWord[0] = std::byte{ 0 };

    // The first instruction follows the 20-byte header, and the upper half of its first word is its length.
    std::vector<std::byte> emptyInstruction = valid;
    emptyInstruction[22] = std::byte{ 0 };

    struct BadFile final {
        std::string_view What;
        std::span<const std::byte> Bytes;
        StatusCode Expected;
    };

    // A file cut off after its header isn't here: spirv-reflect can crash on one.
    const std::array<BadFile, 7> badFiles{ {
        { "empty", bytes.first(0), StatusCode::FailedToLoadSpirvShaders },
        { "one byte", bytes.first(1), StatusCode::FailedToLoadSpirvShaders },
        { "one byte short of a header", bytes.first(19), StatusCode::FailedToLoadSpirvShaders },
        { "only a header", bytes.first(20), StatusCode::FailedToReflectSpirvShader },
        { "not a whole number of words", bytes.first(bytes.size() - 1), StatusCode::FailedToReflectSpirvShader },
        { "wrong first word", wrongFirstWord, StatusCode::FailedToReflectSpirvShader },
        { "an instruction of length 0", emptyInstruction, StatusCode::FailedToReflectSpirvShader },
    } };

    for (const BadFile &badFile : badFiles) {
        CAPTURE(badFile.What);

        const TemporaryDirectory directory;
        directory.Write("shader.spv", badFile.Bytes);

        ShaderLibrary library;
        CHECK(library.Load(directory.Path()) == badFile.Expected);
        CHECK(library.Find("shader.main") == nullptr);
    }
}

TEST_CASE("ShaderLibrary::Load - keeps nothing of a file that isn't a valid shader", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> valid = compiledShader({ { kCompute, "main" } });

    const TemporaryDirectory directory;
    directory.Write("shader.spv", std::span{ valid }.first(20));

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::FailedToReflectSpirvShader);

    // A library that kept the bad file's bytes would count as loaded and refuse this.
    directory.Write("shader.spv", valid);
    CHECK(library.Load(directory.Path()) == StatusCode::Successful);
    CHECK(library.Find("shader.main") != nullptr);
}

TEST_CASE("ShaderLibrary::Load - refuses a second call and keeps the first shaders", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> original = compiledShader({ { kCompute, "main" } }, 1);
    const std::vector<std::byte> edited = compiledShader({ { kCompute, "main" } }, 2);

    const TemporaryDirectory directory;
    directory.Write("shader.spv", original);

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

    const ShaderEntry *shader = library.Find("shader.main");
    REQUIRE(shader != nullptr);
    const u64 sourceHash = shader->Key.SourceHash;

    directory.Write("shader.spv", edited);
    directory.Write("added.spv", edited);
    CHECK(library.Load(directory.Path()) == StatusCode::ShaderLibraryAlreadyLoaded);

    // The same entry, unchanged, and nothing new beside it.
    REQUIRE(library.Find("shader.main") == shader);
    CHECK(std::ranges::equal(shader->Blob.Bytes, original));
    CHECK(shader->Key.SourceHash == sourceHash);
    CHECK(library.Find("added.main") == nullptr);
}

TEST_CASE("ShaderLibrary::Load - rejects a stage it doesn't know", "[renderer][shaderlibrary]") {
    const TemporaryDirectory directory;
    directory.Write("shader.spv", compiledShader({ { kVertex, "vertexMain" }, { kKernel, "kernelMain" } }));

    ShaderLibrary library;
    CHECK(library.Load(directory.Path()) == StatusCode::FailedToReflectSpirvShader);
    CHECK(library.Find("shader.kernelMain") == nullptr);
}

TEST_CASE("ShaderLibrary::Find - returns null for a name that isn't loaded", "[renderer][shaderlibrary]") {
    const TemporaryDirectory directory;
    directory.Write("shader.spv", compiledShader({ { kVertex, "vertexMain" } }));

    ShaderLibrary library;
    CHECK(library.Find("shader.vertexMain") == nullptr);

    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);
    CHECK(library.Find("shader.vertexMain") != nullptr);

    for (const char *name : { "",
                              ".",
                              "shader",
                              "vertexMain",
                              "shader.",
                              ".vertexMain",
                              "shader.fragmentMain",
                              "other.vertexMain",
                              "shader.VertexMain",
                              "shader.spv.vertexMain" }) {
        CAPTURE(name);
        CHECK(library.Find(name) == nullptr);
    }
}
