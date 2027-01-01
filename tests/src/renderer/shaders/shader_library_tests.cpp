#include <catch2/catch_test_macros.hpp>

import std;
import tests.core.temporary_directory;
import tests.renderer.shaders.shader_test_support;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.renderer.shaders.shader_library;
import vulkyrie.rhi.shader_types;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;
using Vulkyrie::Tests::TemporaryDirectory;

// The shader blobs point into the library. A copied library would contain pointers into the original one, so copying
// must not compile.
static_assert(!std::is_copy_constructible_v<ShaderLibrary> && !std::is_copy_assignable_v<ShaderLibrary>);

namespace {

    // This is a stage for OpenCL, which Vulkan doesn't use.
    constexpr u32 kKernel = 6;

    /** @brief Returns whether the name of the entry point is stored in the bytes of the shader. These exist as long as
     * the library does. */
    [[nodiscard]] bool nameIsInBytes(const ShaderBlob &blob) {
        const auto *name = reinterpret_cast<const std::byte *>(blob.EntryPoint);
        const std::byte *begin = blob.Bytes.data();

        return std::greater_equal<>{}(name, begin) && std::less<>{}(name, begin + blob.Bytes.size());
    }

    /** @brief Returns the `SourceHash` of `shader.main` if `shader.spv` contains these bytes. */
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
    const std::vector<std::byte> bytes = CompiledShader({ { kVertex, "vertexMain" }, { kFragment, "fragmentMain" }, { kCompute, "cull" } });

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

    // All three have the same bytes, so only their names can make the hashes different.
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
        // These are the task and mesh stages of the NVIDIA extension. The common ones follow.
        { 5267, ShaderStage::Task },
        { 5268, ShaderStage::Mesh },
        { 5364, ShaderStage::Task },
        { 5365, ShaderStage::Mesh },
        // These are ray generation, intersection, any hit, closest hit, miss and callable.
        { 5313, ShaderStage::RayTracing },
        { 5314, ShaderStage::RayTracing },
        { 5315, ShaderStage::RayTracing },
        { 5316, ShaderStage::RayTracing },
        { 5317, ShaderStage::RayTracing },
        { 5318, ShaderStage::RayTracing },
    } };

    const TemporaryDirectory directory;

    for (const auto &[number, stage] : kStages) {
        directory.Write(std::format("stage{}.spv", number), CompiledShader({ { number, "main" } }));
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
        directory.Write(std::format("shader{}.spv", i), CompiledShader({ { kCompute, "main" } }, i));
    }

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

    for (u32 i = 0; i < kFileCount; ++i) {
        CAPTURE(i);

        const ShaderEntry *shader = library.Find(std::format("shader{}.main", i));
        REQUIRE(shader != nullptr);

        CHECK(std::ranges::equal(shader->Blob.Bytes, CompiledShader({ { kCompute, "main" } }, i)));

        // Check this before reading the name. If the name were stored anywhere else, its memory might already be freed.
        REQUIRE(nameIsInBytes(shader->Blob));
        CHECK(std::string_view{ shader->Blob.EntryPoint } == "main");
    }
}

TEST_CASE("ShaderLibrary::Load - gives a shader a new key only when its contents change", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> original = CompiledShader({ { kCompute, "main" } }, 1);
    const std::vector<std::byte> edited = CompiledShader({ { kCompute, "main" } }, 2);

    CHECK(sourceHashOf(original) == sourceHashOf(original));
    CHECK(sourceHashOf(original) != sourceHashOf(edited));
}

TEST_CASE("ShaderLibrary::Load - reads only the .spv files directly in the directory", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> shader = CompiledShader({ { kCompute, "main" } });

    const TemporaryDirectory directory;
    directory.Write("shader.spv", shader);
    directory.Write("shader.spv.json", std::as_bytes(std::span{ "{}" }));
    directory.Write("notes.txt", std::as_bytes(std::span{ "not a shader" }));

    std::filesystem::create_directory(directory.Path() / "nested");
    directory.Write(std::filesystem::path{ "nested" } / "other.spv", shader);

    // This is a directory, even though its name looks like a shader file.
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
    directory.Write("shader.spv", CompiledShader({ { kCompute, "main" } }));

    ShaderLibrary library;
    CHECK(library.Load(directory.Path() / "missing") == StatusCode::FailedToLoadSpirvShaders);

    // A file, not a directory.
    CHECK(library.Load(directory.Path() / "shader.spv") == StatusCode::FailedToLoadSpirvShaders);
}

TEST_CASE("ShaderLibrary::Load - rejects a file that isn't a valid shader", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> valid = CompiledShader({ { kCompute, "main" } });
    const std::span<const std::byte> bytes{ valid };

    std::vector<std::byte> wrongFirstWord = valid;
    wrongFirstWord[0] = std::byte{ 0 };

    // The first instruction starts after the header, which has 20 bytes. The upper half of its first word is its
    // length.
    std::vector<std::byte> emptyInstruction = valid;
    emptyInstruction[22] = std::byte{ 0 };

    struct BadFile final {
        std::string_view What;
        std::span<const std::byte> Bytes;
        StatusCode Expected;
    };

    // This list doesn't contain a file that ends right after its header, because spirv-reflect can crash with one.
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
    const std::vector<std::byte> valid = CompiledShader({ { kCompute, "main" } });

    const TemporaryDirectory directory;
    directory.Write("shader.spv", std::span{ valid }.first(20));

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::FailedToReflectSpirvShader);

    // If the library had kept the bytes of the bad file, it would count as loaded, and this call would fail.
    directory.Write("shader.spv", valid);
    CHECK(library.Load(directory.Path()) == StatusCode::Successful);
    CHECK(library.Find("shader.main") != nullptr);
}

TEST_CASE("ShaderLibrary::Load - refuses a second call and keeps the first shaders", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> original = CompiledShader({ { kCompute, "main" } }, 1);
    const std::vector<std::byte> edited = CompiledShader({ { kCompute, "main" } }, 2);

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

    // The library must still contain the same entry, unchanged, and no others.
    REQUIRE(library.Find("shader.main") == shader);
    CHECK(std::ranges::equal(shader->Blob.Bytes, original));
    CHECK(shader->Key.SourceHash == sourceHash);
    CHECK(library.Find("added.main") == nullptr);
}

TEST_CASE("ShaderLibrary::Load - rejects a stage it doesn't know", "[renderer][shaderlibrary]") {
    const TemporaryDirectory directory;
    directory.Write("shader.spv", CompiledShader({ { kVertex, "vertexMain" }, { kKernel, "kernelMain" } }));

    ShaderLibrary library;
    CHECK(library.Load(directory.Path()) == StatusCode::FailedToReflectSpirvShader);
    CHECK(library.Find("shader.kernelMain") == nullptr);
}

TEST_CASE("ShaderLibrary::Find - returns null for a name that isn't loaded", "[renderer][shaderlibrary]") {
    const TemporaryDirectory directory;
    directory.Write("shader.spv", CompiledShader({ { kVertex, "vertexMain" } }));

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

TEST_CASE("ShaderLibrary::Find - finds the same shader by key as by name", "[renderer][shaderlibrary]") {
    const TemporaryDirectory directory;
    directory.Write("first.spv", CompiledShader({ { kVertex, "vertexMain" }, { kFragment, "fragmentMain" } }, 1));
    directory.Write("second.spv", CompiledShader({ { kVertex, "vertexMain" } }, 2));

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

    for (const char *name : { "first.vertexMain", "first.fragmentMain", "second.vertexMain" }) {
        CAPTURE(name);

        const ShaderEntry *shader = library.Find(name);
        REQUIRE(shader != nullptr);
        CHECK(library.Find(shader->Key) == shader);
    }
}

TEST_CASE("ShaderLibrary::Find - returns null for a key that isn't loaded", "[renderer][shaderlibrary]") {
    ShaderLibrary library;
    CHECK(library.Find(ShaderKey{}) == nullptr);

    LoadTestShaders(library, { { kVertex, "vertexMain" } });

    const ShaderEntry *shader = library.Find("test.vertexMain");
    REQUIRE(shader != nullptr);

    std::array<ShaderKey, 3> changed{};
    changed.fill(shader->Key);
    ++changed[0].SourceHash;
    changed[1].ShaderStage = ShaderStage::Fragment;
    changed[2].ShaderTarget = ShaderTarget::Count;

    for (const ShaderKey &key : changed) {
        CHECK(library.Find(key) == nullptr);
    }

    CHECK(library.Find(ShaderKey{}) == nullptr);
}

TEST_CASE("ShaderLibrary::Find - finds a shader that two files hold", "[renderer][shaderlibrary]") {
    const std::vector<std::byte> shader = CompiledShader({ { kVertex, "vertexMain" } });

    const TemporaryDirectory directory;
    directory.Write("original.spv", shader);
    directory.Write("copy.spv", shader);

    ShaderLibrary library;
    REQUIRE(library.Load(directory.Path()) == StatusCode::Successful);

    const ShaderEntry *original = library.Find("original.vertexMain");
    const ShaderEntry *copy = library.Find("copy.vertexMain");
    REQUIRE(original != nullptr);
    REQUIRE(copy != nullptr);

    // Both files have the same contents and therefore the same key, so the library may return either of them.
    CHECK(original->Key == copy->Key);

    const ShaderEntry *found = library.Find(original->Key);
    CHECK((found == original || found == copy));
}
