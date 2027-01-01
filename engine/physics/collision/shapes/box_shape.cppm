module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.shapes.box_shape;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.convex_polyhedron_shape;
import vulkyrie.physics.types.half_edge_mesh;

export namespace Vulkyrie {

    /** @brief A box that is centered at the origin of its local space. It is defined by its half extents, which are
     * half of its size along each axis. */
    class BoxShape final : public ConvexPolyhedronShape {
    public:
        /** @brief Creates a box.
         * @param halfExtents Half of the box's size along each axis. All components must be positive.
         * @param boxHalfEdgeMesh The edge mesh from `CreateBoxHalfEdgeMesh`. The shape keeps a reference to it, so it
         * must outlive the shape.
         */
        explicit BoxShape(const glm::vec3 &halfExtents, HalfEdgeMesh &boxHalfEdgeMesh);

        VE_DELETE_MOVE_AND_COPY(BoxShape);

        /** @brief Destructor for the BoxShape class. */
        ~BoxShape() override = default;

        /** @brief Get the half extents of the box shape.
         * @returns The half extents of the box shape as a glm::vec3, where each component represents half the size of the box along that axis.
         */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetHalfExtents() const {
            return _halfExtents;
        }

        /** @brief Set the half extents of the box shape.
         * @param halfExtents The new half extents of the box shape as a glm::vec3, where each component represents half the size of the box along that
         * axis. All components must be positive.
         */
        void SetHalfExtents(const glm::vec3 &halfExtents) {
            _halfExtents = halfExtents;

            markSizeChanged();
        }

        /** @brief Get the number of faces of the box shape.
         * @returns The number of faces of the box shape, which is always 6 for a box.
         */
        [[nodiscard]] VE_INLINE constexpr size_t GetFacesCount() const override {
            return 6;
        }

        /** @brief Get the number of vertices of the box shape.
         * @returns The number of vertices of the box shape, which is always 8 for a box.
         */
        [[nodiscard]] VE_INLINE constexpr size_t GetVerticesCount() const override {
            return 8;
        }

        /** @brief Get the number of half edges of the box shape.
         * @returns The number of half edges of the box shape, which is always 24 for a box (each of the 12 edges has 2 half edges).
         */
        [[nodiscard]] VE_INLINE constexpr size_t GetHalfEdgesCount() const override {
            return 24;
        }

        /** @brief Returns the position of a vertex.
         * @param vertexIndex The index of the vertex, from 0 to 7.
         * @returns The position of the vertex in the shape's local space. The vertices are in the same order as in the
         * edge mesh from `CreateBoxHalfEdgeMesh`.
         */
        [[nodiscard]] VE_INLINE glm::vec3 GetVertexPosition(size_t vertexIndex) const override {
            VASSERT(vertexIndex < GetVerticesCount(), "Vertex index out of bounds for box shape.");

            switch (vertexIndex) {
                case 0:
                    return glm::vec3(-_halfExtents.x, -_halfExtents.y, _halfExtents.z);
                case 1:
                    return glm::vec3(_halfExtents.x, -_halfExtents.y, _halfExtents.z);
                case 2:
                    return glm::vec3(_halfExtents.x, _halfExtents.y, _halfExtents.z);
                case 3:
                    return glm::vec3(-_halfExtents.x, _halfExtents.y, _halfExtents.z);
                case 4:
                    return glm::vec3(-_halfExtents.x, -_halfExtents.y, -_halfExtents.z);
                case 5:
                    return glm::vec3(_halfExtents.x, -_halfExtents.y, -_halfExtents.z);
                case 6:
                    return glm::vec3(_halfExtents.x, _halfExtents.y, -_halfExtents.z);
                case 7:
                    return glm::vec3(-_halfExtents.x, _halfExtents.y, -_halfExtents.z);
            }

            VASSERT(false, "Invalid vertex index for box shape.");

            return glm::vec3(0.0f);
        }

        /** @brief Returns the normal of a face.
         * @param faceIndex The index of the face, from 0 to 5.
         * @returns The unit vector that points outward from the face, in the shape's local space. The faces are in the
         * same order as in the edge mesh from `CreateBoxHalfEdgeMesh`.
         */
        [[nodiscard]] VE_INLINE glm::vec3 GetFaceNormal(size_t faceIndex) const override {
            VASSERT(faceIndex < GetFacesCount(), "Face index out of bounds for box shape.");

            switch (faceIndex) {
                case 0:
                    return glm::vec3(0.0f, 0.0f, 1.0f);
                case 1:
                    return glm::vec3(1.0f, 0.0f, 0.0f);
                case 2:
                    return glm::vec3(0.0f, 0.0f, -1.0f);
                case 3:
                    return glm::vec3(-1.0f, 0.0f, 0.0f);
                case 4:
                    return glm::vec3(0.0f, -1.0f, 0.0f);
                case 5:
                    return glm::vec3(0.0f, 1.0f, 0.0f);
            }

            VASSERT(false, "Invalid face index for box shape.");

            return glm::vec3(0.0f);
        }

        /** @brief Get the centroid of the box shape.
         * @returns The centroid of the box shape as a glm::vec3. For a box defined in local space with its center at the origin, the centroid is simply (0,
         * 0, 0).
         */
        [[nodiscard]] VE_INLINE glm::vec3 GetCentroid() const override {
            return glm::vec3(0.0f);
        }

        /** @brief Returns the AABB of the box in its local space.
         * @returns The AABB with the minimum corner -halfExtents and the maximum corner halfExtents.
         */
        [[nodiscard]] VE_INLINE AABB GetLocalAABB() const override {
            return AABB(-_halfExtents, _halfExtents);
        }

        /** @brief Computes the inertia tensor of a solid box in its local space.
         * @param mass The mass of the box.
         * @returns The diagonal of the tensor:
         * x = (1/3) * mass * (halfExtents.y² + halfExtents.z²)
         * y = (1/3) * mass * (halfExtents.x² + halfExtents.z²)
         * z = (1/3) * mass * (halfExtents.x² + halfExtents.y²)
         */
        [[nodiscard]] VE_INLINE glm::vec3 GetLocalInertiaTensor(f32 mass) const override {
            constexpr f32 oneThird = f32(1.0) / f32(3.0);
            const f32 factor = oneThird * mass;
            const f32 xSquare = _halfExtents.x * _halfExtents.x;
            const f32 ySquare = _halfExtents.y * _halfExtents.y;
            const f32 zSquare = _halfExtents.z * _halfExtents.z;

            return glm::vec3(factor * (ySquare + zSquare), factor * (xSquare + zSquare), factor * (xSquare + ySquare));
        }

        /** @brief Returns the volume of the box.
         * @returns The volume, which is 8 * halfExtents.x * halfExtents.y * halfExtents.z.
         */
        [[nodiscard]] VE_INLINE f32 GetVolume() const override {
            return 8.0f * _halfExtents.x * _halfExtents.y * _halfExtents.z;
        }

        /** @brief Checks whether a point is inside the box.
         * @param point The point to check, in the shape's local space.
         * @returns True if every component of the point is between -halfExtents and halfExtents, false otherwise.
         */
        [[nodiscard]] VE_INLINE bool ContainsPoint(const glm::vec3 &point) const override {
            return (point.x < _halfExtents.x && point.x > -_halfExtents.x && point.y < _halfExtents.y && point.y > -_halfExtents.y &&
                    point.z < _halfExtents.z && point.z > -_halfExtents.z);
        }

        /** @brief Get a face of the box shape by index.
         * @param faceIndex The index of the face to retrieve. The valid range is from 0 to GetFacesCount() - 1.
         * @returns A const reference to the `HalfEdgeMesh::Face` at the given index.
         */
        [[nodiscard]] VE_INLINE const HalfEdgeMesh::Face &GetFace(size_t faceIndex) const override {
            VASSERT(faceIndex < _boxShapeHalfEdgeMesh.GetFaceCount(), "Face index out of bounds for box shape.");

            return _boxShapeHalfEdgeMesh.GetFace(faceIndex);
        }

        /** @brief Get a half-edge of the box shape by index.
         * @param edgeIndex The index of the half-edge to retrieve. The valid range is from 0 to GetHafEdgesCount() - 1.
         * @returns A const reference to the `HalfEdgeMesh::Edge` at the given index.
         */
        [[nodiscard]] VE_INLINE const HalfEdgeMesh::Edge &GetHalfEdge(size_t edgeIndex) const override {
            VASSERT(edgeIndex < GetHalfEdgesCount(), "Half-edge index out of bounds for box shape.");

            return _boxShapeHalfEdgeMesh.GetHalfEdge(edgeIndex);
        }

        /** @brief Get all half-edges of the box shape.
         * @returns A const reference to a vector containing all `HalfEdgeMesh::Edge` instances of the shape.
         */
        [[nodiscard]] VE_INLINE const std::vector<HalfEdgeMesh::Edge> &GetHalfEdges() const override {
            return _boxShapeHalfEdgeMesh.GetHalfEdges();
        }

        /** @brief Get a vertex of the box shape by index.
         * @param vertexIndex The index of the vertex to retrieve. The valid range is from 0 to GetVerticesCount() - 1.
         * @returns A const reference to the `HalfEdgeMesh::Vertex` at the given index.
         */
        [[nodiscard]] VE_INLINE const HalfEdgeMesh::Vertex &GetVertex(size_t vertexIndex) const override {
            VASSERT(vertexIndex < GetVerticesCount(), "Vertex index out of bounds for box shape.");

            return _boxShapeHalfEdgeMesh.GetVertex(vertexIndex);
        }

        /** @brief Returns the point of the box that lies farthest in a direction, without the margin. This is always
         * one of its vertices.
         * @param direction The direction in the shape's local space. It doesn't have to be normalized.
         * @returns The support point in the shape's local space.
         */
        [[nodiscard]] VE_INLINE glm::vec3 GetLocalSupportPointWithoutMargin(const glm::vec3 &direction) const override {
            return glm::vec3(direction.x < f32(0.0) ? -_halfExtents.x : _halfExtents.x,
                             direction.y < f32(0.0) ? -_halfExtents.y : _halfExtents.y,
                             direction.z < f32(0.0) ? -_halfExtents.z : _halfExtents.z);
        }

    private:
        /** @brief The half extents of the box shape as a glm::vec3, where each component represents half the size of the box along that axis. All
         * components must be positive. */
        glm::vec3 _halfExtents;

        /** @brief A reference to the half-edge mesh representing the box shape. */
        HalfEdgeMesh &_boxShapeHalfEdgeMesh;
    };

} // namespace Vulkyrie
