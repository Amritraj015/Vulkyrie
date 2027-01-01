#include <catch2/catch_test_macros.hpp>

import std;
import tests.renderer.shaders.shader_test_support;
import tests.support.mock_backend;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.renderer.shaders.shader_library;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.shader_types;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;

namespace {

    /** @brief A cache, and a shader library with a vertex and a fragment shader. */
    struct Fixture final {
        Fixture() {
            LoadTestShaders(Library, { { kVertex, "vertexMain" }, { kFragment, "fragmentMain" } });
        }

        [[nodiscard]] ShaderKey Key(const std::string &entryPoint) const {
            const ShaderEntry *shader = Library.Find("test." + entryPoint);
            REQUIRE(shader != nullptr);

            return shader->Key;
        }

        DeviceCreationInfo Info{};
        ShaderLibrary Library;
        MockContext Context{ Info };
        DeletionQueue<MockBackend> Queue{ Context, Info };
        std::optional<ShaderModuleCache<MockBackend>> Cache{ std::in_place, Context, Library, Queue };
    };

} // namespace

TEST_CASE("ShaderModuleCache::Get - creates each module once", "[renderer][shadermodulecache]") {
    Fixture fixture;
    REQUIRE(fixture.Cache->Size() == 0);

    const auto vertex = fixture.Cache->Get(fixture.Key("vertexMain"));
    const auto fragment = fixture.Cache->Get(fixture.Key("fragmentMain"));
    REQUIRE(vertex.has_value());
    REQUIRE(fragment.has_value());
    CHECK(vertex->Id != fragment->Id);

    const auto vertexAgain = fixture.Cache->Get(fixture.Key("vertexMain"));
    const auto fragmentAgain = fixture.Cache->Get(fixture.Key("fragmentMain"));
    REQUIRE(vertexAgain.has_value());
    REQUIRE(fragmentAgain.has_value());
    CHECK(vertexAgain->Id == vertex->Id);
    CHECK(fragmentAgain->Id == fragment->Id);

    CHECK(fixture.Cache->Size() == 2);

    // Each module must be created from its own shader.
    REQUIRE(fixture.Context.CreatedShaderModules.size() == 2);
    CHECK(fixture.Context.CreatedShaderModules[0].Id == vertex->Id);
    CHECK(fixture.Context.CreatedShaderModules[0].Name == "vertexMain");
    CHECK(fixture.Context.CreatedShaderModules[0].Stage == ShaderStage::Vertex);
    CHECK(fixture.Context.CreatedShaderModules[1].Id == fragment->Id);
    CHECK(fixture.Context.CreatedShaderModules[1].Name == "fragmentMain");
    CHECK(fixture.Context.CreatedShaderModules[1].Stage == ShaderStage::Fragment);
}

TEST_CASE("ShaderModuleCache::Get - reports a shader that isn't loaded", "[renderer][shadermodulecache]") {
    Fixture fixture;

    ShaderKey otherContents = fixture.Key("vertexMain");
    ++otherContents.SourceHash;

    ShaderKey otherStage = fixture.Key("vertexMain");
    otherStage.ShaderStage = ShaderStage::Compute;

    for (const ShaderKey &key : { ShaderKey{}, otherContents, otherStage }) {
        CAPTURE(key.SourceHash);

        const auto shaderModule = fixture.Cache->Get(key);
        REQUIRE_FALSE(shaderModule.has_value());
        CHECK(shaderModule.error() == StatusCode::ShaderNotFound);
    }

    CHECK(fixture.Cache->Size() == 0);
    CHECK(fixture.Context.CreatedShaderModules.empty());
}

TEST_CASE("ShaderModuleCache::Get - tries again after a failure", "[renderer][shadermodulecache]") {
    Fixture fixture;
    fixture.Context.FailingNames.insert("vertexMain");

    const auto failed = fixture.Cache->Get(fixture.Key("vertexMain"));
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error() == StatusCode::FailedToCreateVulkanShaderModule);
    CHECK(fixture.Cache->Size() == 0);

    fixture.Context.FailingNames.clear();

    const auto shaderModule = fixture.Cache->Get(fixture.Key("vertexMain"));
    REQUIRE(shaderModule.has_value());
    CHECK(shaderModule->Valid());
    CHECK(fixture.Cache->Size() == 1);
}

TEST_CASE("ShaderModuleCache::Clear - frees the modules through the deletion queue", "[renderer][shadermodulecache]") {
    Fixture fixture;

    const auto vertex = fixture.Cache->Get(fixture.Key("vertexMain"));
    const auto fragment = fixture.Cache->Get(fixture.Key("fragmentMain"));
    REQUIRE(vertex.has_value());
    REQUIRE(fragment.has_value());

    fixture.Cache->Clear();
    CHECK(fixture.Cache->Size() == 0);

    // The GPU may still use the modules, so they must not be destroyed yet.
    CHECK(fixture.Context.DestroyedShaderModules.empty());
    CHECK(fixture.Queue.PendingCount() == 2);

    // This must be a new module, and not one of those that are waiting to be destroyed.
    const auto vertexAgain = fixture.Cache->Get(fixture.Key("vertexMain"));
    REQUIRE(vertexAgain.has_value());
    CHECK(vertexAgain->Id != vertex->Id);

    fixture.Queue.Flush();
    std::ranges::sort(fixture.Context.DestroyedShaderModules);
    CHECK(fixture.Context.DestroyedShaderModules == std::vector<u32>{ vertex->Id, fragment->Id });
}

TEST_CASE("ShaderModuleCache - frees its modules when it is destroyed", "[renderer][shadermodulecache]") {
    Fixture fixture;

    const auto vertex = fixture.Cache->Get(fixture.Key("vertexMain"));
    REQUIRE(vertex.has_value());

    fixture.Cache.reset();
    CHECK(fixture.Context.DestroyedShaderModules.empty());

    fixture.Queue.Flush();
    CHECK(fixture.Context.DestroyedShaderModules == std::vector<u32>{ vertex->Id });
}
