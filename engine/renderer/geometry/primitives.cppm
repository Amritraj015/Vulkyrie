module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.geometry.primitives;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.renderer.geometry.mesh;

export namespace Vulkyrie {

    /** @brief Builds a sphere centered on the origin, with its poles on the Y axis. The triangles are counter-clockwise
     * when seen from outside. Each vertex has 8 floats: the position, the unit normal and the texture coordinates.
     * @param radius The radius of the sphere. It must be finite and greater than 0.
     * @param stacks The number of horizontal bands from pole to pole. It must be at least 2.
     * @param sectors The number of divisions around the Y axis. It must be at least 3.
     * @returns The mesh, with (stacks + 1) * (sectors + 1) vertices and stacks * sectors * 6 indices.
     */
    [[nodiscard]] Mesh MakeSphere(f32 radius, u32 stacks, u32 sectors) {
        VASSERT(std::isfinite(radius) && radius > 0.0F, "A sphere's radius must be finite and greater than 0, got {}.", radius);
        VASSERT(stacks >= 2, "A sphere needs at least 2 stacks, got {}.", stacks);
        VASSERT(sectors >= 3, "A sphere needs at least 3 sectors, got {}.", sectors);

        const f32 pi = std::numbers::pi_v<f32>;
        const f32 sectorsAsFloat = static_cast<f32>(sectors);
        const f32 stacksAsFloat = static_cast<f32>(stacks);

        Mesh mesh{};

        // Each vertex has 8 attributes (position, normal, texCoords)
        mesh.Vertices.reserve((stacks + 1) * (sectors + 1) * 8);

        for (u32 i = 0; i <= stacks; ++i) {
            const f32 v = (f32)i / stacksAsFloat;
            const f32 phi = v * pi;

            for (u32 j = 0; j <= sectors; ++j) {
                const f32 u = (f32)j / sectorsAsFloat;
                const f32 theta = u * 2 * pi;

                const f32 x = radius * std::sin(phi) * std::cos(theta);
                const f32 y = radius * std::cos(phi);
                const f32 z = radius * std::sin(phi) * std::sin(theta);

                mesh.Vertices.push_back(x);          // x
                mesh.Vertices.push_back(y);          // y
                mesh.Vertices.push_back(z);          // z
                mesh.Vertices.push_back(x / radius); // nx
                mesh.Vertices.push_back(y / radius); // ny
                mesh.Vertices.push_back(z / radius); // nz
                mesh.Vertices.push_back(u);          // u
                mesh.Vertices.push_back(v);          // v
            }
        }

        // Each stack and sector contributes 6 indices (2 triangles)
        mesh.Indices.reserve(stacks * sectors * 6);

        for (u32 i = 0; i < stacks; ++i) {
            for (u32 j = 0; j < sectors; ++j) {
                const u32 first = i * (sectors + 1) + j;
                const u32 second = first + sectors + 1;

                mesh.Indices.push_back(first);
                mesh.Indices.push_back(first + 1);
                mesh.Indices.push_back(second);
                mesh.Indices.push_back(second);
                mesh.Indices.push_back(first + 1);
                mesh.Indices.push_back(second + 1);
            }
        }

        return mesh;
    }

} // namespace Vulkyrie
