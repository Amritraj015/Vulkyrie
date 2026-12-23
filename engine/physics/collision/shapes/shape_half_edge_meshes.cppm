export module vulkyrie.physics.world:internal.collision.shapes.shape_half_edge_meshes;

import vulkyrie.physics.types.half_edge_mesh;

namespace Vulkyrie {

    /** @brief Builds the edge mesh every `BoxShape` shares: the 8 vertices and 6 faces of a box. Vertices and faces are in the order of
     * `BoxShape::GetVertexPosition` and `BoxShape::GetFaceNormal`, so an index means the same thing in the mesh and in the shape.
     * @returns The edge mesh, with its half-edges computed. */
    [[nodiscard]] HalfEdgeMesh CreateBoxHalfEdgeMesh();

    /** @brief Builds the edge mesh every `TriangleShape` shares: 3 vertices and the two faces of a double-sided triangle. Face 0 is the front face and face
     * 1 the back face, matching `TriangleShape::GetFaceNormal`.
     * @returns The edge mesh, with its half-edges computed. */
    [[nodiscard]] HalfEdgeMesh CreateTriangleHalfEdgeMesh();

} // namespace Vulkyrie
