module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.shapes.convex_polyhedron_shape;

import std;
import glm;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.convex_shape;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.types.half_edge_mesh;

export namespace Vulkyrie {

    /** @brief The base class of all convex shapes with flat faces and straight edges, such as boxes, triangles and
     * convex meshes. It gives access to the faces, half-edges and vertices. */
    class ConvexPolyhedronShape : public ConvexShape {
    public:
        /** @brief Creates a convex polyhedron.
         * @param name The specific name of the shape, such as Box or Triangle.
         * @param margin The distance that is added around the shape on all sides.
         * @param id The identifier of the shape within its overlapping pair.
         */
        explicit ConvexPolyhedronShape(CollisionShapeName name, f32 margin = 0.0f, u32 id = 0);

        VE_DELETE_MOVE_AND_COPY(ConvexPolyhedronShape);

        /** @brief Destructor for the ConvexPolyhedronShape class. */
        virtual ~ConvexPolyhedronShape() override = default;

        /** @brief Get the number of faces of the convex polyhedron shape.
         * @returns The number of faces of the convex polyhedron shape. This is typically equal to the number of flat surfaces that make up the shape.
         */
        virtual size_t GetFacesCount() const = 0;

        /** @brief Get the number of vertices of the convex polyhedron shape.
         * @returns The number of vertices of the convex polyhedron shape. This is typically equal to the number of corners or points where edges meet on the
         * shape.
         */
        virtual size_t GetVerticesCount() const = 0;

        /** @brief Get the number of half edges of the convex polyhedron shape.
         * @returns The number of half edges of the convex polyhedron shape. This is typically equal to twice the number of edges, since each edge is
         * represented by two half edges in a half-edge data structure.
         */
        virtual size_t GetHalfEdgesCount() const = 0;

        /** @brief Returns the position of a vertex.
         * @param vertexIndex The index of the vertex, from 0 to GetVerticesCount() - 1.
         * @returns The position of the vertex in the shape's local space.
         */
        virtual glm::vec3 GetVertexPosition(size_t vertexIndex) const = 0;

        /** @brief Returns the normal of a face.
         * @param faceIndex The index of the face, from 0 to GetFacesCount() - 1.
         * @returns The unit vector that points outward from the face, in the shape's local space.
         */
        virtual glm::vec3 GetFaceNormal(size_t faceIndex) const = 0;

        /** @brief Get the centroid of the convex polyhedron shape.
         * @returns The centroid of the convex polyhedron shape as a glm::vec3. The centroid is the geometric center of the shape, calculated as the average
         * position of all its vertices.
         */
        virtual glm::vec3 GetCentroid() const = 0;

        /** @brief Get a face of the convex polyhedron shape by index.
         * @param faceIndex The index of the face to retrieve. The valid range is from 0 to GetFacesCount() - 1.
         * @returns A const reference to the `HalfEdgeMesh::Face` at the given index.
         */
        virtual const HalfEdgeMesh::Face &GetFace(size_t faceIndex) const = 0;

        /** @brief Get a half-edge of the convex polyhedron shape by index.
         * @param edgeIndex The index of the half-edge to retrieve. The valid range is from 0 to GetHafEdgesCount() - 1.
         * @returns A const reference to the `HalfEdgeMesh::Edge` at the given index.
         */
        virtual const HalfEdgeMesh::Edge &GetHalfEdge(size_t edgeIndex) const = 0;

        /** @brief Get all half-edges of the convex polyhedron shape.
         * @returns A const reference to a vector containing all `HalfEdgeMesh::Edge` instances of the shape.
         */
        virtual const std::vector<HalfEdgeMesh::Edge> &GetHalfEdges() const = 0;

        /** @brief Get a vertex of the convex polyhedron shape by index.
         * @param vertexIndex The index of the vertex to retrieve. The valid range is from 0 to GetVerticesCount() - 1.
         * @returns A const reference to the `HalfEdgeMesh::Vertex` at the given index.
         */
        virtual const HalfEdgeMesh::Vertex &GetVertex(size_t vertexIndex) const = 0;

        /** @brief Finds the face whose normal points most directly against a direction. SAT clips this face against the
         * reference face of the other shape to get the contact points.
         * @param direction The direction in the shape's local space. It doesn't have to be normalized.
         * @returns The index of the face whose normal has the smallest dot product with the direction.
         */
        [[nodiscard]] VE_INLINE size_t FindMostAntiParallelFaceIndex(const glm::vec3 &direction) const {
            f32 minDotProduct = std::numeric_limits<f32>::max();
            size_t mostAntiParallelFaceIndex = 0;

            for (size_t i = 0; i < GetFacesCount(); ++i) {
                const glm::vec3 faceNormal = GetFaceNormal(i);
                const f32 dotProduct = glm::dot(faceNormal, direction);

                if (dotProduct < minDotProduct) {
                    minDotProduct = dotProduct;
                    mostAntiParallelFaceIndex = i;
                }
            }

            return mostAntiParallelFaceIndex;
        }

        /** @brief Check if the collision shape is polyhedral.
         * @returns True if the collision shape is polyhedral, false otherwise.
         */
        VE_INLINE constexpr bool IsPolyhedral() const override {
            return true;
        }
    };

} // namespace Vulkyrie
