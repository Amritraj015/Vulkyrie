module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms:internal.sat.sat_algorithm;

import glm;
import vulkyrie.core.types;
import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;
import vulkyrie.physics.collision.shapes.capsule_shape;
import vulkyrie.physics.collision.shapes.convex_polyhedron_shape;
import vulkyrie.physics.collision.shapes.sphere_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.types.half_edge_mesh;

namespace Vulkyrie {

    /** @brief The SAT (Separating Axis Theorem) algorithm for narrow-phase collision detection. It checks whether two
     * convex shapes overlap, and computes the contact points if they do. It supports a convex polyhedron against a
     * sphere, a capsule or another convex polyhedron.
     *
     * Two convex shapes are separated if there is an axis on which their projections don't overlap. For two polyhedra,
     * only the normals of all faces and the cross products of all pairs of edges can be such an axis. The Gauss map
     * test sorts out most of the edge pairs before their penetration depth is computed.
     *
     * If no axis separates the shapes, the contact is built on the axis with the smallest penetration depth. Two faces
     * are clipped against each other with the Sutherland-Hodgman algorithm, which gives several contact points.
     *
     * Shapes that touched in the last frame usually still touch on the same axis. That axis is therefore stored for
     * each pair and tested first in the next frame. If it still gives a result, the search through all axes is skipped.
     */
    class SATAlgorithm final {
    public:
        /** @brief Creates the algorithm.
         * @param clipWithPreviousAxisIfStillColliding Decides what happens with two convex polyhedra that collided in
         * the last frame and still overlap on the same axis. True builds the contacts on that axis without testing the
         * other ones, which is faster and keeps the contacts stable during a simulation. False always searches for the
         * axis with the smallest penetration depth, which a single collision query needs. */
        SATAlgorithm(bool clipWithPreviousAxisIfStillColliding);

        VE_DELETE_MOVE_AND_COPY(SATAlgorithm);

        /** @brief Default destructor. */
        ~SATAlgorithm() = default;

        /** @brief Checks if the cross product of a polyhedron edge and the capsule's inner segment can be a separating
         * axis. This is the case if the two form a face of the Minkowski difference.
         * On the Gauss map, which is a unit sphere of face normals, the edge is an arc between the normals of its two
         * faces. The capsule's segment is the great circle whose plane is perpendicular to the segment. The two form a
         * face if the arc crosses that plane.
         * @param capsuleSegment The direction of the capsule's inner segment.
         * @param edgeAdjacentFaceOneNormal The outward normal of the first face at the edge, in the capsule's local
         * space.
         * @param edgeAdjacentFaceTwoNormal The outward normal of the second face at the edge, in the capsule's local
         * space.
         * @returns True if the cross product must be tested as a separating axis, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsMinkowskiFaceCapsuleVsEdge(const glm::vec3 &capsuleSegment,
                                                                  const glm::vec3 &edgeAdjacentFaceOneNormal,
                                                                  const glm::vec3 &edgeAdjacentFaceTwoNormal) const {
            return glm::dot(capsuleSegment, edgeAdjacentFaceOneNormal) * glm::dot(capsuleSegment, edgeAdjacentFaceTwoNormal) < 0.0f;
        }

        /** @brief Checks a range of pairs of a sphere and a convex polyhedron for collisions. It tests the normals of
         * all faces as separating axes. If none of them separates the shapes, the face with the smallest penetration
         * depth gives a single contact point.
         * @param batch The pairs to check, with their world transforms. Contact points are written into the same batch.
         * @param batchStartIndex The index of the first pair to check.
         * @param batchItemsCount The number of pairs to check.
         * @returns True if at least one pair collides, false otherwise. */
        bool PerformSphereVsConvexPolyhedronCollisionCheck(NarrowPhaseDataBatch &batch, size_t batchStartIndex, size_t batchItemsCount);

        /** @brief Checks a pair of a capsule and a convex polyhedron for a collision. It tests the normals of all faces
         * and the cross products of the capsule's inner segment with each edge as separating axes.
         * If a face has the smallest penetration depth, the capsule's inner segment is clipped against it, which gives
         * up to two contact points. If an edge has it, the closest points of the edge and the segment give a single
         * contact point.
         * @param batch The pairs, with their world transforms. Contact points are written into the same batch.
         * @param batchIndex The index of the pair to check.
         * @returns True if the pair collides, false otherwise. */
        bool PerformCapsuleVsConvexPolyhedronCollisionCheck(NarrowPhaseDataBatch &batch, size_t batchIndex);

        /** @brief Checks a range of convex polyhedron pairs for collisions. For each pair, it tests the axis of the
         * last frame first. If that gives no result, it tests the normals of all faces of both polyhedra and the cross
         * products of their edges.
         * If a face has the smallest penetration depth, two faces are clipped against each other with the
         * Sutherland-Hodgman algorithm. If two edges have it, their closest points give a single contact point.
         * @param batch The pairs to check, with their world transforms. Contact points are written into the same batch.
         * @param batchStartIndex The index of the first pair to check.
         * @param batchItemsCount The number of pairs to check.
         * @returns True if at least one pair collides, false otherwise. */
        bool PerformConvexPolyhedronVsConvexPolyhedronCollisionCheck(NarrowPhaseDataBatch &batch, size_t batchStartIndex, size_t batchItemsCount);

        /** @brief Computes the contact points between a capsule and a polyhedron whose smallest penetration depth is on
         * the normal of a face. The capsule's inner segment is clipped against the side planes of that face, and the
         * remaining ends are projected onto the face. This gives up to two contact points.
         * @param referenceFaceIndex The index of the face whose normal has the smallest penetration depth.
         * @param capsuleRadius The radius of the capsule.
         * @param polyhedron The convex polyhedron.
         * @param penetrationDepth The penetration depth along the separating axis.
         * @param polyhedronToCapsuleTransform The transform from the polyhedron's local space to the capsule's local
         * space.
         * @param normalWorld The contact normal in world space, which points from shape one to shape two.
         * @param separatingAxisCapsuleSpace The separating axis in the capsule's local space.
         * @param capsuleSegAPolyhedronSpace The start of the capsule's inner segment in the polyhedron's local space.
         * @param capsuleSegBPolyhedronSpace The end of the capsule's inner segment in the polyhedron's local space.
         * @param batch The batch that the contact points are written into.
         * @param batchIndex The index of the pair in the batch.
         * @param isShapeOneCapsule True if the capsule is shape one of the pair, false if it is shape two.
         * @returns True if at least one contact point was added to the batch, false otherwise. */
        bool ComputeCapsulePolyhedronFaceContactPoints(size_t referenceFaceIndex,
                                                       f32 capsuleRadius,
                                                       const ConvexPolyhedronShape &polyhedron,
                                                       f32 penetrationDepth,
                                                       const TransformComponent &polyhedronToCapsuleTransform,
                                                       glm::vec3 &normalWorld,
                                                       const glm::vec3 &separatingAxisCapsuleSpace,
                                                       const glm::vec3 &capsuleSegAPolyhedronSpace,
                                                       const glm::vec3 &capsuleSegBPolyhedronSpace,
                                                       NarrowPhaseDataBatch &batch,
                                                       size_t batchIndex,
                                                       bool isShapeOneCapsule) const;

    private:
        constexpr static f32 SEPARATING_AXIS_RELATIVE_TOLERANCE = f32(1.002);
        constexpr static f32 SEPARATING_AXIS_ABSOLUTE_TOLERANCE = f32(0.0005);

        bool _clipWithPreviousAxisIfStillColliding;

        /** @brief Checks if the cross product of two edges, one from each polyhedron, can be a separating axis. This is
         * the case if the two edges form a face of the Minkowski difference, which the Gauss map test finds out without
         * computing the penetration depth.
         * @param polyhedronOne The first convex polyhedron.
         * @param edgeOne A half-edge of polyhedronOne.
         * @param polyhedronTwo The second convex polyhedron.
         * @param edgeTwo A half-edge of polyhedronTwo.
         * @param polyhedronOneToTwo The transform from the local space of polyhedronOne to that of polyhedronTwo.
         * @returns True if the cross product must be tested as a separating axis, false otherwise. */
        bool testEdgesBuildMinkowskiFace(const ConvexPolyhedronShape &polyhedronOne,
                                         const HalfEdgeMesh::Edge &edgeOne,
                                         const ConvexPolyhedronShape &polyhedronTwo,
                                         const HalfEdgeMesh::Edge &edgeTwo,
                                         const TransformComponent &polyhedronOneToTwo) const;

        /** @brief Checks if the arcs AB and CD on the Gauss map, which is a unit sphere of face normals, cross each
         * other. If they do, the cross product of the two edges can be a separating axis.
         * @param a The normal of the first face at the edge of polyhedronOne. All vectors must be in the same space.
         * @param b The normal of the second face at the edge of polyhedronOne.
         * @param c The negated normal of the first face at the edge of polyhedronTwo.
         * @param d The negated normal of the second face at the edge of polyhedronTwo.
         * @param bCrossA The cross product b × a. The direction of the edge of polyhedronOne may be passed instead.
         * @param dCrossC The cross product d × c. The direction of the edge of polyhedronTwo may be passed instead.
         * @returns True if the two arcs cross each other, false otherwise. */
        bool testGaussMapArcsIntersect(
            const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c, const glm::vec3 &d, const glm::vec3 &bCrossA, const glm::vec3 &dCrossC) const;

        /** @brief Computes the penetration depth of two polyhedra along the cross product of two of their edges.
         * @param edgeOneA A point on the first edge, in the local space of polyhedronTwo.
         * @param edgeTwoA A point on the second edge, in the local space of polyhedronTwo.
         * @param polyhedronOneCentroid The centroid of polyhedronOne, in the local space of polyhedronTwo.
         * @param polyhedronTwoCentroid The centroid of polyhedronTwo, in its own local space.
         * @param edgeOneDirection The direction of the first edge.
         * @param edgeTwoDirection The direction of the second edge.
         * @param isShapeOneTriangle True if polyhedronOne is a triangle. The direction of the axis is then decided with
         * polyhedronTwo, because the centroid of a triangle lies in its plane.
         * @param outSeparatingAxis Receives the axis, normalized and pointing from polyhedronOne to polyhedronTwo.
         * @returns The penetration depth. A negative value means that the axis separates the shapes. For parallel
         * edges, which have no such axis, it is `std::numeric_limits<f32>::max()`. */
        f32 computeDistanceBetweenEdges(const glm::vec3 &edgeOneA,
                                        const glm::vec3 &edgeTwoA,
                                        const glm::vec3 &polyhedronOneCentroid,
                                        const glm::vec3 &polyhedronTwoCentroid,
                                        const glm::vec3 &edgeOneDirection,
                                        const glm::vec3 &edgeTwoDirection,
                                        bool isShapeOneTriangle,
                                        glm::vec3 &outSeparatingAxis) const;

        /** @brief Computes the penetration depth of two polyhedra along the normal of one face of polyhedronOne.
         * @param polyhedronOne The polyhedron that the face belongs to.
         * @param polyhedronTwo The other polyhedron.
         * @param polyhedronOneToTwoTransform The transform from the local space of polyhedronOne to that of
         * polyhedronTwo.
         * @param faceIndex The index of the face of polyhedronOne.
         * @returns The penetration depth. Zero or a negative value means that the normal separates the shapes. */
        f32 testSingleFaceDirectionPolyhedronVsPolyhedron(const ConvexPolyhedronShape &polyhedronOne,
                                                          const ConvexPolyhedronShape &polyhedronTwo,
                                                          const TransformComponent &polyhedronOneToTwoTransform,
                                                          size_t faceIndex) const;

        /** @brief Computes the penetration depth of two polyhedra against the direction of an axis. This is how far
         * polyhedronTwo would have to move against the axis to leave polyhedronOne on the other side.
         * @param polyhedronOne The first convex polyhedron.
         * @param polyhedronTwo The second convex polyhedron.
         * @param polyhedronOneToTwo The transform from the local space of polyhedronOne to that of polyhedronTwo.
         * @param polyhedronTwoToOne The transform from the local space of polyhedronTwo to that of polyhedronOne.
         * @param axis The normalized axis in the local space of polyhedronTwo, pointing from polyhedronOne to
         * polyhedronTwo.
         * @returns The penetration depth. Zero or a negative value means that the axis separates the shapes. */
        f32 computeOppositePenetrationDepth(const ConvexPolyhedronShape &polyhedronOne,
                                            const ConvexPolyhedronShape &polyhedronTwo,
                                            const TransformComponent &polyhedronOneToTwo,
                                            const TransformComponent &polyhedronTwoToOne,
                                            const glm::vec3 &axis) const;

        /** @brief Tests the normals of all faces of polyhedronOne as separating axes. It stops at the first one that
         * separates the shapes.
         * @param polyhedronOne The polyhedron whose faces are tested.
         * @param polyhedronTwo The other polyhedron.
         * @param polyhedronOneToTwoTransform The transform from the local space of polyhedronOne to that of
         * polyhedronTwo.
         * @param minFaceIndex Receives the index of the face with the smallest penetration depth, or of the first face
         * that separates the shapes.
         * @returns The penetration depth of that face. Zero or a negative value means that it separates the shapes. */
        f32 testFacesDirectionPolyhedronVsPolyhedron(const ConvexPolyhedronShape &polyhedronOne,
                                                     const ConvexPolyhedronShape &polyhedronTwo,
                                                     const TransformComponent &polyhedronOneToTwoTransform,
                                                     size_t &minFaceIndex) const;

        /** @brief Computes the penetration depth of a sphere and a polyhedron along the normal of one face.
         * @param faceIndex The index of the face.
         * @param polyhedron The convex polyhedron.
         * @param sphere The sphere.
         * @param sphereCenter The center of the sphere, in the polyhedron's local space.
         * @returns The penetration depth. Zero or a negative value means that the normal separates the shapes. */
        f32 computePolyhedronFaceVsSpherePenetrationDepth(size_t faceIndex,
                                                          const ConvexPolyhedronShape &polyhedron,
                                                          const SphereShape &sphere,
                                                          const glm::vec3 &sphereCenter) const;

        /** @brief Computes the penetration depth of a capsule and a polyhedron along the normal of one face. It is
         * measured at the point of the capsule that lies farthest against the normal.
         * @param polyhedronFaceIndex The index of the face.
         * @param polyhedron The convex polyhedron.
         * @param capsule The capsule.
         * @param polyhedronToCapsuleTransform The transform from the polyhedron's local space to the capsule's local
         * space.
         * @param outFaceNormalCapsuleSpace Receives the normal of the face in the capsule's local space.
         * @returns The penetration depth. Zero or a negative value means that the normal separates the shapes. */
        f32 computePolyhedronFaceVsCapsulePenetrationDepth(size_t polyhedronFaceIndex,
                                                           const ConvexPolyhedronShape &polyhedron,
                                                           const CapsuleShape &capsule,
                                                           const TransformComponent &polyhedronToCapsuleTransform,
                                                           glm::vec3 &outFaceNormalCapsuleSpace) const;

        /** @brief Computes the penetration depth of a capsule and a polyhedron along the cross product of the capsule's
         * inner segment and one edge of the polyhedron.
         * @param polyhedron The convex polyhedron.
         * @param capsule The capsule.
         * @param capsuleSegmentAxis The direction of the capsule's inner segment, in the capsule's local space.
         * @param edgeVertexOne The first vertex of the edge, in the polyhedron's local space.
         * @param edgeDirectionCapsuleSpace The direction of the edge, in the capsule's local space.
         * @param polyhedronToCapsuleTransform The transform from the polyhedron's local space to the capsule's local
         * space.
         * @param outAxis Receives the axis, normalized and pointing away from the centroid of the polyhedron.
         * @returns The penetration depth. Zero or a negative value means that the axis separates the shapes. If the
         * edge is parallel to the capsule's inner segment, there is no such axis, and the result is
         * `std::numeric_limits<f32>::max()`. */
        f32 computeEdgeVsCapsuleInnerSegmentPenetrationDepth(const ConvexPolyhedronShape &polyhedron,
                                                             const CapsuleShape &capsule,
                                                             const glm::vec3 &capsuleSegmentAxis,
                                                             const glm::vec3 &edgeVertexOne,
                                                             const glm::vec3 &edgeDirectionCapsuleSpace,
                                                             const TransformComponent &polyhedronToCapsuleTransform,
                                                             glm::vec3 &outAxis) const;

        /** @brief Computes the contact points of two convex polyhedra whose smallest penetration depth is on the normal
         * of a face.
         * The face with that normal is the reference face. The incident face is the face of the other polyhedron whose
         * normal is most opposed to it. The incident face is clipped against the side planes of the reference face with
         * the Sutherland-Hodgman algorithm. The remaining vertices that lie below the reference face become contact
         * points.
         * @param isMinPenetrationFaceNormalPolyhedronOne True if the reference face belongs to polyhedronOne, false if
         * it belongs to polyhedronTwo.
         * @param polyhedronOne The first convex polyhedron.
         * @param polyhedronTwo The second convex polyhedron.
         * @param polyhedronOneToTwo The transform from the local space of polyhedronOne to that of polyhedronTwo.
         * @param polyhedronTwoToOne The transform from the local space of polyhedronTwo to that of polyhedronOne.
         * @param minFaceIndex The index of the reference face.
         * @param batch The batch that the contact points are written into.
         * @param batchIndex The index of the pair in the batch.
         * @returns True if at least one contact point was added to the batch, false otherwise. */
        bool computePolyhedronVsPolyhedronFaceContactPoints(bool isMinPenetrationFaceNormalPolyhedronOne,
                                                            const ConvexPolyhedronShape *polyhedronOne,
                                                            const ConvexPolyhedronShape *polyhedronTwo,
                                                            const TransformComponent &polyhedronOneToTwo,
                                                            const TransformComponent &polyhedronTwoToOne,
                                                            size_t minFaceIndex,
                                                            NarrowPhaseDataBatch &batch,
                                                            size_t batchIndex) const;
    };

} // namespace Vulkyrie
