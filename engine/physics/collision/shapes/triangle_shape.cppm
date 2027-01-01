module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.shapes.triangle_shape;

import std;
import glm;
import vulkyrie.core.constants;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.collision.shapes.convex_polyhedron_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.types.half_edge_mesh;

export namespace Vulkyrie {

    /** @brief Decides which sides of a triangle a ray can hit. The front side is the one from which the vertices appear
     * in counter-clockwise order. */
    enum class TriangleRaycastSide : i32 {
        /** @brief Raycast against front triangle. */
        Front,

        /** @brief Raycast against back triangle. */
        Back,

        /** @brief Raycast against both front and back triangles. */
        FrontAndBack
    };

    /** @brief A single triangle of a concave mesh or a height field. Only ConcaveMeshShape and HeightFieldShape create
     * these shapes, for the triangles that a collision query has to test.
     *
     * A triangle stores the positions of its three vertices, a smooth normal for each vertex, and a reference to a
     * HalfEdgeMesh that all triangles of the mesh share.
     *
     * It is a ConvexPolyhedronShape, so the collision algorithms can use it directly. It has 2 faces (front and back),
     * 3 vertices and 6 half-edges. Its margin and its volume are always 0. */
    class TriangleShape : public ConvexPolyhedronShape {
    public:
        /** @brief Creates a triangle for collision detection.
         * @param vertices The positions of the three vertices in local space. The triangle must have an area greater
         * than zero.
         * @param vertexNormals The smooth normals of the three vertices.
         * @param shapeID An identifier that could tell the triangles of a mesh apart from one frame to the next. The
         * engine doesn't use it yet.
         * @param halfEdgeStructure The faces, edges and vertices that all triangles share. The shape keeps a reference
         * to it, so it must outlive the shape.
         */
        explicit TriangleShape(const glm::vec3 vertices[3], const glm::vec3 vertexNormals[3], u32 shapeID, HalfEdgeMesh &halfEdgeStructure);

        /** @brief Creates a triangle for raycasting only. All of its normals are zero, so calling a method that needs a
         * normal, such as GetFaceNormal(), triggers an assertion.
         * @param vertices The positions of the three vertices in local space.
         * @param shapeID An identifier that could tell the triangles of a mesh apart from one frame to the next. The
         * engine doesn't use it yet.
         * @param halfEdgeStructure The faces, edges and vertices that all triangles share. The shape keeps a reference
         * to it, so it must outlive the shape.
         */
        explicit TriangleShape(const glm::vec3 vertices[3], u32 shapeID, HalfEdgeMesh &halfEdgeStructure);

        VE_DELETE_MOVE_AND_COPY(TriangleShape);

        /** @brief Default destructor for TriangleShape. */
        virtual ~TriangleShape() override = default;

        /** @brief Makes the contact between a triangle and another shape smooth. It does nothing if neither of the two
         * shapes is a triangle.
         *
         * Without it, a shape that slides across a mesh bumps into the edges between two triangles, although the
         * surface is smooth there. To avoid this, the contact normal is replaced by the smooth normal of the mesh at
         * the contact point, which is interpolated between the normals of the three vertices. The contact point on the
         * other shape is then moved to match the new normal. The technique is described in "Game Physics Pearls" (van
         * den Bergen & Gregorius, ch. 5).
         *
         * @param shapeOne The first shape of the pair. Only one of the two shapes may be a triangle.
         * @param shapeTwo The second shape of the pair.
         * @param localContactPointShapeOne The contact point in the local space of shapeOne. It is changed if shapeTwo
         * is the triangle.
         * @param localContactPointShapeTwo The contact point in the local space of shapeTwo. It is changed if shapeOne
         * is the triangle.
         * @param shapeOneToWorld The world transform of shapeOne.
         * @param shapeTwoToWorld The world transform of shapeTwo.
         * @param penetrationDepth The penetration depth of the contact.
         * @param outSmoothVertexNormal The contact normal in world space, pointing from shape one to shape two. It is
         * replaced by the smooth normal.
         */
        VE_INLINE static void ComputeSmoothTriangleMeshContact(const CollisionShape *shapeOne,
                                                               const CollisionShape *shapeTwo,
                                                               glm::vec3 &localContactPointShapeOne,
                                                               glm::vec3 &localContactPointShapeTwo,
                                                               const TransformComponent &shapeOneToWorld,
                                                               const TransformComponent &shapeTwoToWorld,
                                                               const f32 penetrationDepth,
                                                               glm::vec3 &outSmoothVertexNormal) {
            VASSERT(shapeOne->GetName() != CollisionShapeName::Triangle || shapeTwo->GetName() != CollisionShapeName::Triangle,
                    "At most one of the shapes can be a triangle shape when computing smooth triangle mesh contact.");

            const bool isShape1Triangle = shapeOne->GetName() == CollisionShapeName::Triangle;

            if (isShape1Triangle || shapeTwo->GetName() == CollisionShapeName::Triangle) {
                const TriangleShape *triangleShape =
                    isShape1Triangle ? static_cast<const TriangleShape *>(shapeOne) : static_cast<const TriangleShape *>(shapeTwo);

                // Compute the world-to-local inverse of the other shape's transform.
                const TransformComponent &otherToWorld = isShape1Triangle ? shapeTwoToWorld : shapeOneToWorld;
                const TransformComponent worldToOther = otherToWorld.Inverse();

                // Compute the smooth triangle mesh contact normal and recompute the local contact point on the other shape.
                triangleShape->computeSmoothMeshContact(isShape1Triangle ? localContactPointShapeOne : localContactPointShapeTwo,
                                                        isShape1Triangle ? shapeOneToWorld : shapeTwoToWorld,
                                                        worldToOther,
                                                        penetrationDepth,
                                                        isShape1Triangle,
                                                        isShape1Triangle ? localContactPointShapeTwo : localContactPointShapeOne,
                                                        outSmoothVertexNormal);
            }
        }

        /** @brief Returns the local-space AABB of the triangle, expanded by the collision margin on each side.
         * @returns The axis-aligned bounding box in local space.
         */
        [[nodiscard]] VE_INLINE virtual AABB GetLocalAABB() const override {
            const glm::vec3 xAxis = glm::vec3(_vertices[0].x, _vertices[1].x, _vertices[2].x);
            const glm::vec3 yAxis = glm::vec3(_vertices[0].y, _vertices[1].y, _vertices[2].y);
            const glm::vec3 zAxis = glm::vec3(_vertices[0].z, _vertices[1].z, _vertices[2].z);

            glm::vec3 min = glm::vec3(
                glm::min(xAxis.x, glm::min(xAxis.y, xAxis.z)), glm::min(yAxis.x, glm::min(yAxis.y, yAxis.z)), glm::min(zAxis.x, glm::min(zAxis.y, zAxis.z)));
            glm::vec3 max = glm::vec3(
                glm::max(xAxis.x, glm::max(xAxis.y, xAxis.z)), glm::max(yAxis.x, glm::max(yAxis.y, yAxis.z)), glm::max(zAxis.x, glm::max(zAxis.y, zAxis.z)));

            min -= glm::vec3(GetMargin());
            max += glm::vec3(GetMargin());

            return AABB(min, max);
        }

        /** @brief Returns a zero inertia tensor. A triangle is an infinitely thin 2D surface with no volume, so a meaningful inertia tensor is undefined.
         * @param mass Unused.
         * @returns A zero vector.
         */
        VE_INLINE constexpr virtual glm::vec3 GetLocalInertiaTensor([[maybe_unused]] f32 mass) const override {
            // A triangle is a 2D shape in 3D space, so it has no volume and thus an inertia tensor of zero.
            return glm::vec3(0.0f);
        }

        /** @brief Computes the world-space AABB enclosing the triangle by transforming all three vertices and taking the component-wise min/max.
         * @param transform The world-space transform to apply to the triangle's vertices.
         * @returns The axis-aligned bounding box enclosing the transformed triangle.
         */
        virtual AABB ComputeTransformedAABB(const TransformComponent &transform) const override;

        /** @brief Returns the local-space position of a triangle vertex.
         * @param vertexIndex Index of the vertex (0, 1, or 2).
         * @returns The position of the specified vertex in local space.
         */
        [[nodiscard]] VE_INLINE virtual glm::vec3 GetVertexPosition(size_t vertexIndex) const override {
            VASSERT(vertexIndex < 3, "Vertex index out of bounds for triangle shape. A triangle shape only has 3 vertices.");

            return _vertices[vertexIndex];
        }

        /** @brief Returns the unit normal of one of the two faces, in local space.
         * @param faceIndex The index of the face. 0 is the front face and 1 is the back face, whose normal points in
         * the opposite direction.
         * @returns The unit vector that points outward from the face.
         */
        [[nodiscard]] VE_INLINE virtual glm::vec3 GetFaceNormal(size_t faceIndex) const override {
            VASSERT(faceIndex < 2, "Face index out of bounds for triangle shape. A triangle shape only has 2 faces (front and back).");
            VASSERT(glm::length2(_normal) > 0.0f, "Normal vector of the triangle shape should not be a zero vector.");

            return faceIndex == 0 ? _normal : -_normal;
        }

        /** @brief Returns 2. A triangle exposes both a front and a back face to the collision system.
         * @returns 2.
         */
        [[nodiscard]] VE_INLINE constexpr virtual size_t GetFacesCount() const override {
            return 2;
        }

        /** @brief Returns 3. A triangle has exactly three vertices.
         * @returns 3.
         */
        [[nodiscard]] VE_INLINE constexpr virtual size_t GetVerticesCount() const override {
            return 3;
        }

        /** @brief Returns 6. A triangle has 3 edges, each represented as two directed half-edges in the half-edge structure.
         * @returns 6.
         */
        [[nodiscard]] VE_INLINE constexpr virtual size_t GetHalfEdgesCount() const override {
            // A triangle has 3 edges, and each edge is represented by 2 half-edges
            // in a half-edge data structure, so the total number of half-edges is 6.
            return 6;
        }

        /** @brief Returns the centroid of the triangle, computed as the average of its three vertex positions.
         * @returns The centroid in local space.
         */
        [[nodiscard]] VE_INLINE virtual glm::vec3 GetCentroid() const override {
            return (_vertices[0] + _vertices[1] + _vertices[2]) / f32(3.0f);
        }

        /** @brief Returns 0. A triangle is an infinitely thin 2D surface and has no volume.
         * @returns 0.0f.
         */
        [[nodiscard]] VE_INLINE constexpr virtual f32 GetVolume() const override {
            return f32(0.0f);
        }

        /** @brief Returns the half-edge mesh face at the given index from the shared half-edge structure.
         * @param faceIndex Index of the face (0 or 1).
         * @returns A const reference to the requested face.
         */
        [[nodiscard]] VE_INLINE virtual const HalfEdgeMesh::Face &GetFace(size_t faceIndex) const override {
            VASSERT(faceIndex < GetFacesCount(), "Face index out of bounds for triangle shape. A triangle shape only has 2 faces (front and back).");

            return _halfEdgeStructure.GetFace(faceIndex);
        }

        /** @brief Returns the half-edge mesh vertex at the given index from the shared half-edge structure.
         * @param vertexIndex Index of the vertex (0, 1, or 2).
         * @returns A const reference to the requested vertex.
         */
        [[nodiscard]] VE_INLINE virtual const HalfEdgeMesh::Vertex &GetVertex(size_t vertexIndex) const override {
            VASSERT(vertexIndex < GetVerticesCount(), "Vertex index out of bounds for triangle shape. A triangle shape only has 3 vertices.");

            return _halfEdgeStructure.GetVertex(vertexIndex);
        }

        /** @brief Returns the half-edge at the given index from the shared half-edge structure.
         * @param edgeIndex Index of the half-edge (0 through 5).
         * @returns A const reference to the requested half-edge.
         */
        [[nodiscard]] VE_INLINE virtual const HalfEdgeMesh::Edge &GetHalfEdge(size_t edgeIndex) const override {
            VASSERT(edgeIndex < GetHalfEdgesCount(), "Half-edge index out of bounds for triangle shape. A triangle shape only has 6 half-edges.");

            return _halfEdgeStructure.GetHalfEdge(edgeIndex);
        }

        /** @brief Get all half-edges of the triangle shape.
         * @returns A const reference to a vector containing all `HalfEdgeMesh::Edge` instances of the shape.
         */
        [[nodiscard]] VE_INLINE const std::vector<HalfEdgeMesh::Edge> &GetHalfEdges() const override {
            return _halfEdgeStructure.GetHalfEdges();
        }

        /** @brief Returns the vertex that lies farthest in a direction, without the margin.
         * @param direction The direction in local space. It doesn't have to be normalized.
         * @returns The position of this vertex in local space.
         */
        [[nodiscard]] VE_INLINE virtual glm::vec3 GetLocalSupportPointWithoutMargin(const glm::vec3 &direction) const override {
            glm::vec3 dotProducts = glm::vec3(glm::dot(direction, _vertices[0]), glm::dot(direction, _vertices[1]), glm::dot(direction, _vertices[2]));

            // The vertex that lies farthest in the direction is the one with the largest dot product.
            if (dotProducts.x > dotProducts.y) {
                if (dotProducts.x > dotProducts.z) {
                    return _vertices[0];
                } else {
                    return _vertices[2];
                }
            } else {
                if (dotProducts.y > dotProducts.z) {
                    return _vertices[1];
                } else {
                    return _vertices[2];
                }
            }
        }

        /** @brief Always returns false. A triangle is an infinitely thin 2D surface and contains no interior volume.
         * @param point Unused.
         * @returns false.
         */
        [[nodiscard]] VE_INLINE constexpr virtual bool ContainsPoint([[maybe_unused]] const glm::vec3 &point) const override {
            // A triangle has no thickness, so it has no inside that could contain a point.
            return false;
        }

        /** @brief Returns which face(s) of this triangle are tested during ray intersection queries.
         * @returns The current TriangleRaycastSide setting (Front, Back, or FrontAndBack).
         */
        [[nodiscard]] VE_INLINE TriangleRaycastSide GetRaycastSide() const {
            return _raycastSide;
        }

        /** @brief Sets which face(s) of this triangle are tested during ray intersection queries.
         * @param raycastSide The desired side to test (Front, Back, or FrontAndBack).
         */
        VE_INLINE void SetRaycastSide(TriangleRaycastSide raycastSide) {
            _raycastSide = raycastSide;
        }

    private:
        /** @brief The three vertex positions of the triangle in local space. */
        glm::vec3 _vertices[3];

        /** @brief The smooth normals of the three vertices in local space, which come from the mesh. Contacts on an
         * edge or a vertex interpolate them. They are zero if the triangle was created for raycasting only. */
        glm::vec3 _vertexNormals[3];

        /** @brief The unit normal of the front face in local space. It is zero if the triangle was created for
         * raycasting only. */
        glm::vec3 _normal;

        /** @brief Specifies which face(s) are tested during ray intersection queries (front, back, or both). Defaults to Front. */
        TriangleRaycastSide _raycastSide;

        /** @brief Reference to the shared HalfEdgeMesh that provides topological data (faces, half-edges, vertices) for this triangle. Shared across all
         * triangles of the parent concave mesh, so stored as a reference rather than a copy to avoid redundant allocations. */
        HalfEdgeMesh &_halfEdgeStructure;

        /** @brief Computes the smooth normal of the mesh at a contact point. Inside the triangle, this is the normal of
         * its face. On an edge or a vertex, it is interpolated between the normals of the vertices.
         * @param localContactPoint The contact point in the triangle's local space.
         * @returns The normal in local space. It has a length of 1.
         */
        [[nodiscard]] VE_INLINE glm::vec3 computeSmoothLocalContactNormalForTriangle(const glm::vec3 &localContactPoint) const {
            VASSERT(glm::length2(_normal) > 0.0f, "Normal vector of the triangle shape should not be a zero vector.");

            // Compute the barycentric coordinates of the local contact point with respect to the triangle vertices.
            const glm::vec3 v0 = _vertices[1] - _vertices[0];
            const glm::vec3 v1 = _vertices[2] - _vertices[0];
            const glm::vec3 v2 = localContactPoint - _vertices[0];

            const f32 d00 = glm::dot(v0, v0);
            const f32 d01 = glm::dot(v0, v1);
            const f32 d11 = glm::dot(v1, v1);
            const f32 d20 = glm::dot(v2, v0);
            const f32 d21 = glm::dot(v2, v1);

            const f32 denom = d00 * d11 - d01 * d01;
            VASSERT(denom != 0.0f, "Degenerate triangle shape with zero area should not be used for collision detection.");

            const f32 v = (d11 * d20 - d01 * d21) / denom;
            const f32 w = (d00 * d21 - d01 * d20) / denom;
            const f32 u = 1.0f - v - w;

            if (u > VE_K_MACHINE_EPSILON && v > VE_K_MACHINE_EPSILON && w > VE_K_MACHINE_EPSILON) {
                // If the contact point is strictly inside the triangle, we can directly use the triangle's normal for the contact normal.
                return _normal;
            }

            // Interpolate the vertex normals using the barycentric coordinates to get a smooth normal at the contact point.
            const glm::vec3 smoothNormal = u * _vertexNormals[0] + v * _vertexNormals[1] + w * _vertexNormals[2];

            // The normals of the vertices can cancel each other out. If the sum is shorter than sqrt(MACHINE_EPSILON) ≈
            // 3.4e-4, its direction consists mostly of rounding errors, and normalizing it would only amplify them. Use
            // the normal of the face instead.
            if (glm::length2(smoothNormal) < VE_K_MACHINE_EPSILON) {
                return _normal;
            }

            return glm::normalize(smoothNormal);
        }

        /** @brief Computes the smooth contact normal and the matching contact point on the other shape.
         * @param localContactPointTriangle The contact point in this triangle's local space.
         * @param triangleShapeToWorldTransform The world transform of this triangle.
         * @param worldToOtherShapeTransform The transform from world space to the local space of the other shape.
         * @param penetrationDepth The penetration depth of the contact.
         * @param isTriangleShape1 True if this triangle is shape one of the pair, false if it is shape two.
         * @param outNewLocalContactPointOtherShape Receives the new contact point in the other shape's local space.
         * @param outSmoothWorldContactTriangleNormal The contact normal in world space, pointing from shape one to
         * shape two. It is replaced by the smooth normal.
         */
        void computeSmoothMeshContact(glm::vec3 localContactPointTriangle,
                                      const TransformComponent &triangleShapeToWorldTransform,
                                      const TransformComponent &worldToOtherShapeTransform,
                                      const f32 penetrationDepth,
                                      const bool isTriangleShape1,
                                      glm::vec3 &outNewLocalContactPointOtherShape,
                                      glm::vec3 &outSmoothWorldContactTriangleNormal) const;
    };

} // namespace Vulkyrie
