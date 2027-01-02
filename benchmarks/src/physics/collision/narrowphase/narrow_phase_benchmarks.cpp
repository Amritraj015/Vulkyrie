#include "vulkyrie_macros.hpp"

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

import std;
import glm;
import benchmarks.support.benchmark_support;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.narrowphase.capsule_vs_capsule_algorithm;
import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;
import vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms;
import vulkyrie.physics.collision.narrowphase.sphere_vs_sphere_algorithm;
import vulkyrie.physics.collision.shapes.box_shape;
import vulkyrie.physics.collision.shapes.capsule_shape;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.collision.shapes.sphere_shape;
import vulkyrie.physics.world;
import vulkyrie.physics.types.last_frame_collision_data;
import vulkyrie.physics.types.narrow_phase_data;

using namespace Vulkyrie;

namespace {

    constexpr usize PAIRS = 1000;

    /** @brief `PAIRS` copies of one overlapping shape pair, spread apart along x. Contact reporting is off, as in the
     * narrow-phase tests. */
    class PairBatch final {
    public:
        PairBatch(CollisionShape &shapeOne,
                  CollisionShape &shapeTwo,
                  const glm::vec3 &offset,
                  const glm::quat &rotationOne = glm::quat(1.f, 0.f, 0.f, 0.f),
                  const glm::quat &rotationTwo = glm::quat(1.f, 0.f, 0.f, 0.f))
            : mLastFrame(PAIRS) {
            Batch.Data.reserve(PAIRS);

            for (usize i = 0; i < PAIRS; ++i) {
                const glm::vec3 base(static_cast<f32>(i) * 10.f, 0.f, 0.f);
                Batch.AddNarrowPhaseData(i,
                                         Entity(2 * i, 0),
                                         Entity((2 * i) + 1, 0),
                                         shapeOne,
                                         shapeTwo,
                                         { rotationOne, base },
                                         { rotationTwo, base + offset },
                                         false,
                                         mLastFrame[i]);
            }
        }

        VE_DELETE_MOVE_AND_COPY(PairBatch);
        ~PairBatch() = default;

        /** @brief Returns the batch to a fresh frame's state: the algorithms assert that no pair arrives already
         * marked colliding. Inside the timed region, so every row pays the same small cost.
         * @returns The batch, ready for one collision check.
         */
        [[nodiscard]] NarrowPhaseDataBatch &Fresh() {
            for (NarrowPhaseData &data : Batch.Data) {
                data.IsColliding = false;
            }

            return Batch;
        }

        /** @brief Stores that all pairs collided in the last step, so that the next check reuses their axes. Call it
         * after a check that found collisions. */
        void MarkAsCollidedLastFrame() {
            for (LastFrameCollisionData &lastFrame : mLastFrame) {
                lastFrame.WasColliding = true;
                lastFrame.IsValid = true;
            }
        }

        NarrowPhaseDataBatch Batch;

    private:
        /** @brief Sized once: every batch entry holds a reference into it. */
        std::vector<LastFrameCollisionData> mLastFrame;
    };

} // namespace

// Each row first checks that the pairs really collide, so the timed calls run the hit path rather than an early out.
TEST_CASE("Narrow phase", "[physics]") {
    PhysicsContext context;

    SphereShape sphere(0.5f);
    PairBatch spheres(sphere, sphere, glm::vec3(0.9f, 0.f, 0.f));
    SphereVsSphereAlgorithm sphereVsSphere;
    REQUIRE(sphereVsSphere.PerformCollisionCheck(spheres.Fresh(), 0, PAIRS));

    BENCHMARK("Sphere vs sphere - 1000 pairs") {
        return sphereVsSphere.PerformCollisionCheck(spheres.Fresh(), 0, PAIRS);
    };

    BoxShape box(glm::vec3(0.5f), context.GetBoxShapeHalfEdgeMesh());
    PairBatch spheresOnBoxes(sphere, box, glm::vec3(0.f, -0.9f, 0.f));
    SphereVsConvexPolyhedronAlgorithm sphereVsBox;
    REQUIRE(sphereVsBox.PerformCollisionCheck(spheresOnBoxes.Fresh(), 0, PAIRS, false));

    BENCHMARK("Sphere vs box - 1000 pairs") {
        return sphereVsBox.PerformCollisionCheck(spheresOnBoxes.Fresh(), 0, PAIRS, false);
    };

    CapsuleShape capsule(0.5f, 2.0f);
    PairBatch capsules(capsule, capsule, glm::vec3(0.8f, 0.f, 0.f));
    CapsuleVsCapsuleAlgorithm capsuleVsCapsule;
    REQUIRE(capsuleVsCapsule.PerformCollisionCheck(capsules.Fresh(), 0, PAIRS));

    BENCHMARK("Capsule vs capsule - 1000 pairs") {
        return capsuleVsCapsule.PerformCollisionCheck(capsules.Fresh(), 0, PAIRS);
    };

    BoxShape slab(glm::vec3(2.f, 0.5f, 2.f), context.GetBoxShapeHalfEdgeMesh());
    PairBatch boxesOnSlabs(slab, box, glm::vec3(0.f, 0.9f, 0.f));
    ConvexPolyhedronVsConvexPolyhedronAlgorithm boxVsBox;
    REQUIRE(boxVsBox.PerformCollisionCheck(boxesOnSlabs.Fresh(), 0, PAIRS, false));

    BENCHMARK("Box vs box, all axes - 1000 pairs") {
        return boxVsBox.PerformCollisionCheck(boxesOnSlabs.Fresh(), 0, PAIRS, false);
    };

    boxesOnSlabs.MarkAsCollidedLastFrame();

    BENCHMARK("Box vs box, face axis of the last step - 1000 pairs") {
        return boxVsBox.PerformCollisionCheck(boxesOnSlabs.Fresh(), 0, PAIRS, true);
    };

    // The long sides cross at a right angle. Each box is turned by 45 degrees around its long side, so two edges touch.
    const f32 halfAngle = glm::radians(22.5f);
    BoxShape beamOne(glm::vec3(0.5f, 0.5f, 2.f), context.GetBoxShapeHalfEdgeMesh());
    BoxShape beamTwo(glm::vec3(2.f, 0.5f, 0.5f), context.GetBoxShapeHalfEdgeMesh());
    PairBatch crossedBeams(beamOne,
                           beamTwo,
                           glm::vec3(0.f, 1.3f, 0.f),
                           glm::quat(glm::cos(halfAngle), 0.f, 0.f, glm::sin(halfAngle)),
                           glm::quat(glm::cos(halfAngle), glm::sin(halfAngle), 0.f, 0.f));
    REQUIRE(boxVsBox.PerformCollisionCheck(crossedBeams.Fresh(), 0, PAIRS, false));
    crossedBeams.MarkAsCollidedLastFrame();

    BENCHMARK("Box vs box, edge axis of the last step - 1000 pairs") {
        return boxVsBox.PerformCollisionCheck(crossedBeams.Fresh(), 0, PAIRS, true);
    };
}
