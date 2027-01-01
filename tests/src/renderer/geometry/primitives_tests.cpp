#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

import std;
import glm;
import vulkyrie;

using namespace Vulkyrie;

namespace {

    constexpr usize kFloatsPerVertex = 8;

    struct SphereParameters final {
        f32 Radius;
        u32 Stacks;
        u32 Sectors;
    };

    // The smallest allowed sphere, different numbers of sectors and stacks, and radii below and above 1.
    constexpr SphereParameters kSpheres[]{
        { 1.0F, 2, 3 },
        { 0.25F, 5, 12 },
        { 1.0F, 16, 32 },
        { 40.0F, 24, 7 },
    };

    [[nodiscard]] glm::vec3 ReadVec3(const Mesh &mesh, usize vertex, usize offset) {
        const usize base = (vertex * kFloatsPerVertex) + offset;
        return { mesh.Vertices[base], mesh.Vertices[base + 1], mesh.Vertices[base + 2] };
    }

} // namespace

TEST_CASE("MakeSphere - has the documented vertex and index counts", "[renderer][geometry]") {
    const SphereParameters sphere = GENERATE(from_range(std::begin(kSpheres), std::end(kSpheres)));
    const Mesh mesh = MakeSphere(sphere.Radius, sphere.Stacks, sphere.Sectors);

    REQUIRE(mesh.Vertices.size() == usize{ sphere.Stacks + 1 } * (sphere.Sectors + 1) * kFloatsPerVertex);
    REQUIRE(mesh.Indices.size() == usize{ sphere.Stacks } * sphere.Sectors * 6);
}

TEST_CASE("MakeSphere - every index names an existing vertex, and every vertex is used", "[renderer][geometry]") {
    const SphereParameters sphere = GENERATE(from_range(std::begin(kSpheres), std::end(kSpheres)));
    const Mesh mesh = MakeSphere(sphere.Radius, sphere.Stacks, sphere.Sectors);

    std::vector<bool> used(mesh.Vertices.size() / kFloatsPerVertex, false);
    for (const u32 index : mesh.Indices) {
        REQUIRE(index < used.size());
        used[index] = true;
    }

    REQUIRE(std::ranges::all_of(used, [](bool value) { return value; }));
}

TEST_CASE("MakeSphere - positions lie on the sphere and normals point straight out", "[renderer][geometry]") {
    const SphereParameters sphere = GENERATE(from_range(std::begin(kSpheres), std::end(kSpheres)));
    const Mesh mesh = MakeSphere(sphere.Radius, sphere.Stacks, sphere.Sectors);

    for (usize vertex = 0; vertex < mesh.Vertices.size() / kFloatsPerVertex; ++vertex) {
        const glm::vec3 position = ReadVec3(mesh, vertex, 0);
        const glm::vec3 normal = ReadVec3(mesh, vertex, 3);

        REQUIRE(glm::length(position) == Catch::Approx(sphere.Radius));
        REQUIRE(glm::length(normal) == Catch::Approx(1.0F));
        REQUIRE(glm::dot(position, normal) == Catch::Approx(sphere.Radius));
    }
}

TEST_CASE("MakeSphere - texture coordinates run from 0 to 1, top pole to bottom pole", "[renderer][geometry]") {
    constexpr u32 kStacks = 4;
    constexpr u32 kSectors = 8;
    const Mesh mesh = MakeSphere(2.0F, kStacks, kSectors);

    for (u32 stack = 0; stack <= kStacks; ++stack) {
        for (u32 sector = 0; sector <= kSectors; ++sector) {
            const usize base = ((usize{ stack } * (kSectors + 1)) + sector) * kFloatsPerVertex;

            REQUIRE(mesh.Vertices[base + 6] == Catch::Approx(static_cast<f32>(sector) / kSectors));
            REQUIRE(mesh.Vertices[base + 7] == Catch::Approx(static_cast<f32>(stack) / kStacks));
        }
    }

    REQUIRE(ReadVec3(mesh, 0, 0).y == Catch::Approx(2.0F));
    REQUIRE(ReadVec3(mesh, (mesh.Vertices.size() / kFloatsPerVertex) - 1, 0).y == Catch::Approx(-2.0F));
}

TEST_CASE("MakeSphere - every triangle is counter-clockwise seen from outside", "[renderer][geometry]") {
    const SphereParameters sphere = GENERATE(from_range(std::begin(kSpheres), std::end(kSpheres)));
    const Mesh mesh = MakeSphere(sphere.Radius, sphere.Stacks, sphere.Sectors);

    u32 zeroArea = 0;
    for (usize i = 0; i < mesh.Indices.size(); i += 3) {
        // For a radius of 1, the positions are the normals, so the same tolerance works for every radius.
        const glm::vec3 a = ReadVec3(mesh, mesh.Indices[i], 3);
        const glm::vec3 b = ReadVec3(mesh, mesh.Indices[i + 1], 3);
        const glm::vec3 c = ReadVec3(mesh, mesh.Indices[i + 2], 3);
        const glm::vec3 faceNormal = glm::cross(b - a, c - a);

        if (glm::length(faceNormal) < 1e-5F) {
            ++zeroArea;
            continue;
        }

        REQUIRE(glm::dot(faceNormal, a + b + c) > 0.0F);
    }

    // At each pole, one triangle per sector has two of its corners at the pole.
    REQUIRE(zeroArea == sphere.Sectors * 2);
}
