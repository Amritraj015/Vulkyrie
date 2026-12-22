module;

#include "vulkyrie_macros.h"

#include <cstddef>

module vulkyrie.physics.collision.shapes.shape_half_edge_meshes;

import vulkyrie.core.logger;

namespace Vulkyrie {

    HalfEdgeMesh CreateBoxHalfEdgeMesh() {
        HalfEdgeMesh mesh(6, 8, 24);

        // Vertex indices match the ordering of BoxShape::GetVertexPosition.
        for (size_t v = 0; v < 8; ++v) {
            [[maybe_unused]] const size_t vertexIndex = mesh.AddVertex(v);
            VASSERT(vertexIndex == v, "Box shape half-edge mesh vertices must be added in order.");
        }

        // Faces are counter-clockwise as seen from outside the box, in the order of BoxShape::GetFaceNormal: +Z, +X, -Z, -X, -Y, +Y.
        mesh.AddFace({ 0, 1, 2, 3 });
        mesh.AddFace({ 1, 5, 6, 2 });
        mesh.AddFace({ 5, 4, 7, 6 });
        mesh.AddFace({ 4, 0, 3, 7 });
        mesh.AddFace({ 4, 5, 1, 0 });
        mesh.AddFace({ 3, 2, 6, 7 });

        mesh.ComputeHalfEdges();

        VASSERT(mesh.GetHalfEdgeCount() == 24, "Box shape half-edge mesh should have 24 half-edges after construction.");

        return mesh;
    }

    HalfEdgeMesh CreateTriangleHalfEdgeMesh() {
        HalfEdgeMesh mesh(2, 3, 6);

        // Vertex indices match the ordering of TriangleShape::GetVertexPosition.
        for (size_t v = 0; v < 3; ++v) {
            [[maybe_unused]] const size_t vertexIndex = mesh.AddVertex(v);
            VASSERT(vertexIndex == v, "Triangle shape half-edge mesh vertices must be added in order.");
        }

        // Face 0 is the front face, face 1 the back face (reversed winding), matching TriangleShape::GetFaceNormal.
        mesh.AddFace({ 0, 1, 2 });
        mesh.AddFace({ 0, 2, 1 });

        mesh.ComputeHalfEdges();

        VASSERT(mesh.GetHalfEdgeCount() == 6, "Triangle shape half-edge mesh should have 6 half-edges after construction.");

        return mesh;
    }

} // namespace Vulkyrie
