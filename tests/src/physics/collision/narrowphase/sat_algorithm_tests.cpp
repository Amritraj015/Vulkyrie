module;

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms;

import glm;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;
import vulkyrie.physics.collision.shapes.box_shape;
import vulkyrie.physics.collision.shapes.capsule_shape;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.collision.shapes.sphere_shape;
import vulkyrie.physics.collision.shapes.triangle_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.world;
import vulkyrie.physics.types.last_frame_collision_data;

using namespace Vulkyrie;
using Catch::Approx;

// Note: reportContacts must be false for non-triangle shape pairs in debug builds.
// ComputeSmoothTriangleMeshContact asserts that at least one shape is a triangle,
// so contact point generation is only valid in tests that include triangle shapes.

namespace {

    TransformComponent MakeTransform(glm::vec3 position, glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) {
        TransformComponent t;
        t.Position = position;
        t.Rotation = rotation;
        return t;
    }

    /** @brief The result of one check of a `BoxPair`. */
    struct BoxPairResult final {
        bool IsColliding;

        /** @brief The largest penetration depth of all contact points, or 0 if there are none. */
        f32 Depth;

        /** @brief The normal of the first contact point, or zero if there is none. It points from box one to box two. */
        glm::vec3 Normal;
    };

    /** @brief Two boxes that are checked once per step. As in `CollisionSystem`, each step gets the result of the last
     * one, so that the algorithm can reuse its axis. Box one stays at the origin. */
    class BoxPair final {
    public:
        BoxPair(glm::vec3 halfExtentsOne, glm::quat rotationOne, glm::vec3 halfExtentsTwo, glm::quat rotationTwo)
            : mBoxOne(halfExtentsOne, mContext.GetBoxShapeHalfEdgeMesh())
            , mBoxTwo(halfExtentsTwo, mContext.GetBoxShapeHalfEdgeMesh())
            , mRotationOne(rotationOne)
            , mRotationTwo(rotationTwo) {
        }

        BoxPairResult Step(glm::vec3 positionTwo) {
            NarrowPhaseDataBatch batch;
            batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), mBoxOne, mBoxTwo,
                                     MakeTransform(glm::vec3(0.0f), mRotationOne),
                                     MakeTransform(positionTwo, mRotationTwo),
                                     true, LastFrame);

            ConvexPolyhedronVsConvexPolyhedronAlgorithm algorithm;
            const bool isColliding = algorithm.PerformCollisionCheck(batch, 0, 1, true);

            LastFrame.WasColliding = isColliding;
            LastFrame.IsValid = true;

            BoxPairResult result{ isColliding, 0.0f, glm::vec3(0.0f) };

            for (size_t i = 0; i < batch.Data[0].ContactPointCount; ++i) {
                result.Depth = glm::max(result.Depth, batch.Data[0].ContactPoints[i].PenetrationDepth);
                result.Normal = batch.Data[0].ContactPoints[0].WorldSpaceContactNormal;
            }

            return result;
        }

        LastFrameCollisionData LastFrame;

    private:
        PhysicsContext mContext;
        BoxShape mBoxOne;
        BoxShape mBoxTwo;
        glm::quat mRotationOne;
        glm::quat mRotationTwo;
    };

    void RequireContact(const BoxPairResult &result, f32 normalY, f32 depth) {
        REQUIRE(result.IsColliding);
        REQUIRE(result.Normal.x == Approx(0.0f).margin(1e-4));
        REQUIRE(result.Normal.y == Approx(normalY).margin(1e-4));
        REQUIRE(result.Normal.z == Approx(0.0f).margin(1e-4));
        REQUIRE(result.Depth == Approx(depth).margin(1e-4));
    }

    void RequireNoContact(const BoxPairResult &result) {
        REQUIRE_FALSE(result.IsColliding);
        REQUIRE(result.Depth == 0.0f);
    }

    constexpr glm::quat NO_ROTATION(1.0f, 0.0f, 0.0f, 0.0f);

} // namespace

// ============================================================================
// SAT - Sphere vs Convex Polyhedron (direct SAT, bypassing GJK)
// ============================================================================

TEST_CASE("SATAlgorithm - sphere separated from box above top face", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(1.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    // The bottom of the sphere is at y=2 and the top of the box is at y=1, so they are 1 apart.
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), sphere, box,
                             MakeTransform({0.0f, 3.0f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    const bool colliding = sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 1);

    REQUIRE_FALSE(colliding);
    REQUIRE_FALSE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - sphere interpenetrating box through top face", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(1.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    // The center of the sphere is 0.5 above the top of the box and its radius is 1, so the penetration depth is 0.5.
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), sphere, box,
                             MakeTransform({0.0f, 1.5f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    const bool colliding = sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 1);

    REQUIRE(colliding);
    REQUIRE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - sphere deeply inside box", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(0.3f);
    BoxShape box(glm::vec3(2.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), sphere, box,
                             MakeTransform({0.0f, 0.5f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE(sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 1));
    REQUIRE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - sphere separated on negative Y axis", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(1.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), sphere, box,
                             MakeTransform({0.0f, -3.0f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE_FALSE(sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 1));
}

TEST_CASE("SATAlgorithm - sphere separated diagonally from box corner", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(0.5f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), sphere, box,
                             MakeTransform({2.0f, 2.0f, 2.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE_FALSE(sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 1));
}

TEST_CASE("SATAlgorithm - sphere vs box with reversed shape order (polyhedron as shapeOne)", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(1.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    // The box is the first shape and the sphere the second one. The algorithm accepts both orders.
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), box, sphere,
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             MakeTransform({0.0f, 1.5f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE(sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 1));
    REQUIRE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - sphere vs rotated box (45 deg Y), separated", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(1.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    glm::quat rot45y = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), sphere, box,
                             MakeTransform({0.0f, 3.0f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}, rot45y),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE_FALSE(sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 1));
}

TEST_CASE("SATAlgorithm - sphere vs rotated box (45 deg Y), colliding", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(1.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    glm::quat rot45y = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), sphere, box,
                             MakeTransform({0.0f, 1.5f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}, rot45y),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE(sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 1));
}

TEST_CASE("SATAlgorithm - sphere vs box, batch with multiple pairs", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    SphereShape sphere(1.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lf0, lf1, lf2;

    NarrowPhaseDataBatch batch;
    // Pair 0: separated.
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), sphere, box,
                             MakeTransform({0.0f, 3.0f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lf0);
    // Pair 1: colliding.
    batch.AddNarrowPhaseData(1, Entity(2, 0), Entity(3, 0), sphere, box,
                             MakeTransform({0.0f, 1.5f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lf1);
    // Pair 2: separated on X.
    batch.AddNarrowPhaseData(2, Entity(4, 0), Entity(5, 0), sphere, box,
                             MakeTransform({3.0f, 0.0f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lf2);

    SATAlgorithm sat(false);
    const bool anyCollision = sat.PerformSphereVsConvexPolyhedronCollisionCheck(batch, 0, 3);

    REQUIRE(anyCollision);
    REQUIRE_FALSE(batch.Data[0].IsColliding);
    REQUIRE(batch.Data[1].IsColliding);
    REQUIRE_FALSE(batch.Data[2].IsColliding);
}

// ============================================================================
// SAT - Capsule vs Convex Polyhedron (direct SAT, bypassing GJK)
// ============================================================================

TEST_CASE("SATAlgorithm - upright capsule separated from box above top face", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    CapsuleShape capsule(0.5f, 2.0f); // radius 0.5, half-height 1
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    // The segment of the capsule goes from (0,2,0) to (0,4,0). Its lower end is 1 above the top of the box and the
    // radius is 0.5, so they are 0.5 apart.
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), capsule, box,
                             MakeTransform({0.0f, 3.0f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE_FALSE(sat.PerformCapsuleVsConvexPolyhedronCollisionCheck(batch, 0));
    REQUIRE_FALSE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - upright capsule interpenetrating box through top face", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    CapsuleShape capsule(0.5f, 2.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    // The segment of the capsule goes from (0,1,0) to (0,3,0). Its lower end is exactly on the top of the box, so the
    // penetration depth is the radius (0.5).
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), capsule, box,
                             MakeTransform({0.0f, 2.0f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE(sat.PerformCapsuleVsConvexPolyhedronCollisionCheck(batch, 0));
    REQUIRE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - upright capsule deeply inside box", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    CapsuleShape capsule(0.3f, 0.5f);
    BoxShape box(glm::vec3(2.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), capsule, box,
                             MakeTransform({0.0f, 0.5f, 0.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE(sat.PerformCapsuleVsConvexPolyhedronCollisionCheck(batch, 0));
    REQUIRE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - horizontal capsule interpenetrating box top face (edge-edge axis)", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    CapsuleShape capsule(0.5f, 2.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    // The capsule is rotated by 90 degrees around Z, so its segment is parallel to the X axis. Its center is at
    // (0,1.3,0) and its bottom is at y=0.8, below the top of the box at y=1.
    glm::quat rot90z = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), capsule, box,
                             MakeTransform({0.0f, 1.3f, 0.0f}, rot90z),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE(sat.PerformCapsuleVsConvexPolyhedronCollisionCheck(batch, 0));
    REQUIRE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - horizontal capsule separated from box", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    CapsuleShape capsule(0.5f, 2.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    glm::quat rot90z = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), capsule, box,
                             MakeTransform({0.0f, 3.0f, 0.0f}, rot90z),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE_FALSE(sat.PerformCapsuleVsConvexPolyhedronCollisionCheck(batch, 0));
}

TEST_CASE("SATAlgorithm - capsule vs box with reversed shape order (polyhedron as shapeOne)", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    CapsuleShape capsule(0.5f, 2.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), box, capsule,
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             MakeTransform({0.0f, 2.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE(sat.PerformCapsuleVsConvexPolyhedronCollisionCheck(batch, 0));
    REQUIRE(batch.Data[0].IsColliding);
}

TEST_CASE("SATAlgorithm - capsule separated on all three axes from box", "[physics][narrowphase][sat]") {
    PhysicsContext ctx;
    CapsuleShape capsule(0.5f, 2.0f);
    BoxShape box(glm::vec3(1.0f), ctx.GetBoxShapeHalfEdgeMesh());
    LastFrameCollisionData lastFrame;

    NarrowPhaseDataBatch batch;
    batch.AddNarrowPhaseData(0, Entity(0, 0), Entity(1, 0), capsule, box,
                             MakeTransform({5.0f, 5.0f, 5.0f}),
                             MakeTransform({0.0f, 0.0f, 0.0f}),
                             false, lastFrame);

    SATAlgorithm sat(false);
    REQUIRE_FALSE(sat.PerformCapsuleVsConvexPolyhedronCollisionCheck(batch, 0));
}

// ============================================================================
// SAT - IsMinkowskiFaceCapsuleVsEdge
// ============================================================================

TEST_CASE("SATAlgorithm - IsMinkowskiFaceCapsuleVsEdge returns true when arcs intersect", "[physics][narrowphase][sat]") {
    SATAlgorithm sat(false);

    // The capsule points along Y. One face normal has a positive Y component and the other one a negative one. They are
    // on different sides of the equator of the capsule's Gauss map, so the arcs cross.
    glm::vec3 capsuleSegment(0.0f, 1.0f, 0.0f);
    glm::vec3 faceNormal1(1.0f, 0.5f, 0.0f);  // dot with segment > 0
    glm::vec3 faceNormal2(1.0f, -0.5f, 0.0f); // dot with segment < 0

    REQUIRE(sat.IsMinkowskiFaceCapsuleVsEdge(capsuleSegment, faceNormal1, faceNormal2));
}

TEST_CASE("SATAlgorithm - IsMinkowskiFaceCapsuleVsEdge returns false when both normals on same hemisphere", "[physics][narrowphase][sat]") {
    SATAlgorithm sat(false);

    // Both normals have a positive Y component. They are on the same side of the equator, so the arcs don't cross.
    glm::vec3 capsuleSegment(0.0f, 1.0f, 0.0f);
    glm::vec3 faceNormal1(1.0f, 0.5f, 0.0f);
    glm::vec3 faceNormal2(1.0f, 0.3f, 0.0f);

    REQUIRE_FALSE(sat.IsMinkowskiFaceCapsuleVsEdge(capsuleSegment, faceNormal1, faceNormal2));
}

TEST_CASE("SATAlgorithm - IsMinkowskiFaceCapsuleVsEdge returns false when one normal is orthogonal to segment", "[physics][narrowphase][sat]") {
    SATAlgorithm sat(false);

    // One normal is orthogonal to the segment, so the product of the two dot products is 0. The function only returns
    // true if the product is less than 0.
    glm::vec3 capsuleSegment(0.0f, 1.0f, 0.0f);
    glm::vec3 faceNormal1(1.0f, 0.0f, 0.0f); // dot = 0
    glm::vec3 faceNormal2(1.0f, -0.5f, 0.0f);

    REQUIRE_FALSE(sat.IsMinkowskiFaceCapsuleVsEdge(capsuleSegment, faceNormal1, faceNormal2));
}

TEST_CASE("SATAlgorithm - IsMinkowskiFaceCapsuleVsEdge with segment along X axis", "[physics][narrowphase][sat]") {
    SATAlgorithm sat(false);

    // Segment along X. Normals straddle the X=0 plane.
    glm::vec3 capsuleSegment(1.0f, 0.0f, 0.0f);
    glm::vec3 faceNormal1(0.6f, 0.8f, 0.0f);  // dot > 0
    glm::vec3 faceNormal2(-0.6f, 0.8f, 0.0f); // dot < 0

    REQUIRE(sat.IsMinkowskiFaceCapsuleVsEdge(capsuleSegment, faceNormal1, faceNormal2));
}

// ============================================================================
// SAT - Convex Polyhedron vs Convex Polyhedron, reusing the axis of the last step
// ============================================================================

TEST_CASE("SATAlgorithm - box that passes through a slab gets its contact from the nearer side", "[physics][narrowphase][sat]") {
    // The first contact is on a face of box one, which is the slab. Its top is at y=0.5.
    BoxPair pair({ 5.0f, 0.5f, 5.0f }, NO_ROTATION, glm::vec3(0.5f), NO_ROTATION);

    RequireContact(pair.Step({ 0.0f, 0.9f, 0.0f }), 1.0f, 0.1f);
    REQUIRE(pair.LastFrame.SATIsAxisFacePolyhedronOne);

    SECTION("still overlapping the far side") {
        RequireContact(pair.Step({ 0.0f, -0.9f, 0.0f }), -1.0f, 0.1f);
    }

    SECTION("just past the far side") {
        RequireNoContact(pair.Step({ 0.0f, -1.05f, 0.0f }));
    }
}

TEST_CASE("SATAlgorithm - tilted box that passes through a slab gets its contact from the nearer side", "[physics][narrowphase][sat]") {
    // The box is turned by 30 degrees around z, so the first contact is on a face of box two, which is the slab.
    const f32 angle = glm::radians(30.0f);
    const f32 halfHeight = 0.5f * (glm::cos(angle) + glm::sin(angle));
    const glm::quat tilt(glm::cos(angle * 0.5f), 0.0f, 0.0f, glm::sin(angle * 0.5f));
    BoxPair pair(glm::vec3(0.5f), tilt, { 5.0f, 0.5f, 5.0f }, NO_ROTATION);

    RequireContact(pair.Step({ 0.0f, -(halfHeight + 0.4f), 0.0f }), -1.0f, 0.1f);
    REQUIRE(pair.LastFrame.SATIsAxisFacePolyhedronTwo);

    SECTION("still overlapping the far side") {
        RequireContact(pair.Step({ 0.0f, halfHeight + 0.4f, 0.0f }), 1.0f, 0.1f);
    }

    SECTION("just past the far side") {
        RequireNoContact(pair.Step({ 0.0f, halfHeight + 0.55f, 0.0f }));
    }
}

TEST_CASE("SATAlgorithm - crossed box edges that pass through each other get their contact from the nearer side", "[physics][narrowphase][sat]") {
    // Each box is turned by 45 degrees around its long side, so that an edge points up and another one down. The long
    // sides cross each other at a right angle, so the first contact is between two edges.
    const f32 halfAngle = glm::radians(22.5f);
    const f32 halfHeight = 0.5f * glm::sqrt(2.0f);
    BoxPair pair({ 0.5f, 0.5f, 2.0f },
                 glm::quat(glm::cos(halfAngle), 0.0f, 0.0f, glm::sin(halfAngle)),
                 { 2.0f, 0.5f, 0.5f },
                 glm::quat(glm::cos(halfAngle), glm::sin(halfAngle), 0.0f, 0.0f));

    RequireContact(pair.Step({ 0.0f, (2.0f * halfHeight) - 0.1f, 0.0f }), 1.0f, 0.1f);
    REQUIRE_FALSE(pair.LastFrame.SATIsAxisFacePolyhedronOne);
    REQUIRE_FALSE(pair.LastFrame.SATIsAxisFacePolyhedronTwo);

    SECTION("still overlapping the far side") {
        RequireContact(pair.Step({ 0.0f, 0.1f - (2.0f * halfHeight), 0.0f }), -1.0f, 0.1f);
    }

    SECTION("just past the far side") {
        RequireNoContact(pair.Step({ 0.0f, -(2.0f * halfHeight) - 0.05f, 0.0f }));
    }
}

TEST_CASE("SATAlgorithm - box falling slowly through a slab always gets its contact from the nearer side", "[physics][narrowphase][sat]") {
    BoxPair pair({ 5.0f, 0.5f, 5.0f }, NO_ROTATION, glm::vec3(0.5f), NO_ROTATION);

    // The boxes touch while the distance between their centers is less than 1.
    for (f32 y = 1.13f; y > -1.2f; y -= 0.06f) {
        CAPTURE(y);
        const BoxPairResult result = pair.Step({ 0.0f, y, 0.0f });

        if (glm::abs(y) < 1.0f) {
            RequireContact(result, glm::sign(y), 1.0f - glm::abs(y));
        } else {
            RequireNoContact(result);
        }
    }
}

TEST_CASE("SATAlgorithm - box keeps the axis of the last step while it is on the same side", "[physics][narrowphase][sat]") {
    BoxPair pair(glm::vec3(0.5f), NO_ROTATION, glm::vec3(0.5f), NO_ROTATION);

    RequireContact(pair.Step({ 0.0f, 0.9f, 0.0f }), 1.0f, 0.1f);

    // The overlap along x is only 0.15 now, but the contact stays on the top face.
    RequireContact(pair.Step({ 0.85f, 0.8f, 0.0f }), 1.0f, 0.2f);
}
