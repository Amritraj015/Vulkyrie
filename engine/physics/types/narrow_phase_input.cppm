module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.types.narrow_phase_input;

import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.types.last_frame_collision_data;
import vulkyrie.physics.types.narrow_phase_algorithm;

export namespace Vulkyrie {

    /** @brief The collider pairs that the narrow phase has to test, sorted into one batch for each algorithm.
     *
     * The collision system adds each pair with AddNarrowPhaseTest(). The narrow phase then processes one batch after
     * the other, so that it runs the same algorithm for many pairs in a row.
     */
    class NarrowPhaseInput {
    public:
        /** @brief Creates an input without any pairs. */
        explicit NarrowPhaseInput();

        /**
         * @brief Returns the batch for sphere-vs-sphere narrow-phase tests.
         * @returns A reference to the sphere-vs-sphere NarrowPhaseDataBatch.
         */
        [[nodiscard]] VE_INLINE NarrowPhaseDataBatch &GetSphereVsSphereBatch() {
            return _sphereVsSphereBatch;
        }

        /**
         * @brief Returns the batch for sphere-vs-capsule narrow-phase tests.
         * @returns A reference to the sphere-vs-capsule NarrowPhaseDataBatch.
         */
        [[nodiscard]] VE_INLINE NarrowPhaseDataBatch &GetSphereVsCapsuleBatch() {
            return _sphereVsCapsuleBatch;
        }

        /**
         * @brief Returns the batch for capsule-vs-capsule narrow-phase tests.
         * @returns A reference to the capsule-vs-capsule NarrowPhaseDataBatch.
         */
        [[nodiscard]] VE_INLINE NarrowPhaseDataBatch &GetCapsuleVsCapsuleBatch() {
            return _capsuleVsCapsuleBatch;
        }

        /**
         * @brief Returns the batch for sphere-vs-convex-polyhedron narrow-phase tests.
         * @returns A reference to the sphere-vs-convex-polyhedron NarrowPhaseDataBatch.
         */
        [[nodiscard]] VE_INLINE NarrowPhaseDataBatch &GetSphereVsConvexPolyhedronBatch() {
            return _sphereVsConvexPolyhedronBatch;
        }

        /**
         * @brief Returns the batch for capsule-vs-convex-polyhedron narrow-phase tests.
         * @returns A reference to the capsule-vs-convex-polyhedron NarrowPhaseDataBatch.
         */
        [[nodiscard]] VE_INLINE NarrowPhaseDataBatch &GetCapsuleVsConvexPolyhedronBatch() {
            return _capsuleVsConvexPolyhedronBatch;
        }

        /**
         * @brief Returns the batch for convex-polyhedron-vs-convex-polyhedron narrow-phase tests.
         * @returns A reference to the convex-polyhedron-vs-convex-polyhedron NarrowPhaseDataBatch.
         */
        [[nodiscard]] VE_INLINE NarrowPhaseDataBatch &GetConvexPolyhedronVsConvexPolyhedronBatch() {
            return _convexPolyhedronVsConvexPolyhedronBatch;
        }

        /** @brief Adds a pair to the batch of its algorithm.
         * @param pairID The ID of the overlapping pair.
         * @param colliderOne The entity of the first collider.
         * @param colliderTwo The entity of the second collider.
         * @param shapeOne The collision shape of the first collider.
         * @param shapeTwo The collision shape of the second collider.
         * @param shapeOneTransform The transform from the local space of the first shape to world space.
         * @param shapeTwoTransform The transform from the local space of the second shape to world space.
         * @param narrowPhaseAlgorithm The algorithm that tests the pair. It can't be NoCollisionCheck.
         * @param reportContacts Whether the algorithm creates contact points, or only checks whether the shapes
         * collide.
         * @param lastFrameInfo The result of the previous frame, which some algorithms use as their starting point.
         * They also write the new result to it.
         */
        VE_INLINE void AddNarrowPhaseTest(u64 pairID,
                                          Entity colliderOne,
                                          Entity colliderTwo,
                                          CollisionShape &shapeOne,
                                          CollisionShape &shapeTwo,
                                          const TransformComponent &shapeOneTransform,
                                          const TransformComponent &shapeTwoTransform,
                                          NarrowPhaseAlgorithm narrowPhaseAlgorithm,
                                          bool reportContacts,
                                          LastFrameCollisionData &lastFrameInfo) {
            switch (narrowPhaseAlgorithm) {
                case NarrowPhaseAlgorithm::SphereVsSphere:
                    _sphereVsSphereBatch.AddNarrowPhaseData(
                        pairID, colliderOne, colliderTwo, shapeOne, shapeTwo, shapeOneTransform, shapeTwoTransform, reportContacts, lastFrameInfo);
                    break;
                case NarrowPhaseAlgorithm::SphereVsCapsule:
                    _sphereVsCapsuleBatch.AddNarrowPhaseData(
                        pairID, colliderOne, colliderTwo, shapeOne, shapeTwo, shapeOneTransform, shapeTwoTransform, reportContacts, lastFrameInfo);
                    break;
                case NarrowPhaseAlgorithm::CapsuleVsCapsule:
                    _capsuleVsCapsuleBatch.AddNarrowPhaseData(
                        pairID, colliderOne, colliderTwo, shapeOne, shapeTwo, shapeOneTransform, shapeTwoTransform, reportContacts, lastFrameInfo);
                    break;
                case NarrowPhaseAlgorithm::SphereVsConvexPolyhedron:
                    _sphereVsConvexPolyhedronBatch.AddNarrowPhaseData(
                        pairID, colliderOne, colliderTwo, shapeOne, shapeTwo, shapeOneTransform, shapeTwoTransform, reportContacts, lastFrameInfo);
                    break;
                case NarrowPhaseAlgorithm::CapsuleVsConvexPolyhedron:
                    _capsuleVsConvexPolyhedronBatch.AddNarrowPhaseData(
                        pairID, colliderOne, colliderTwo, shapeOne, shapeTwo, shapeOneTransform, shapeTwoTransform, reportContacts, lastFrameInfo);
                    break;
                case NarrowPhaseAlgorithm::ConvexPolyhedronVsConvexPolyhedron:
                    _convexPolyhedronVsConvexPolyhedronBatch.AddNarrowPhaseData(
                        pairID, colliderOne, colliderTwo, shapeOne, shapeTwo, shapeOneTransform, shapeTwoTransform, reportContacts, lastFrameInfo);
                    break;
                default:
                    VASSERT(false, "Unsupported narrow-phase algorithm.");
            }
        }

        VE_INLINE void Dispose() {
            _sphereVsSphereBatch.Dispose();
            _sphereVsCapsuleBatch.Dispose();
            _capsuleVsCapsuleBatch.Dispose();
            _sphereVsConvexPolyhedronBatch.Dispose();
            _capsuleVsConvexPolyhedronBatch.Dispose();
            _convexPolyhedronVsConvexPolyhedronBatch.Dispose();
        }

    private:
        /** @brief Batch of narrow-phase tests between sphere and sphere shapes. */
        NarrowPhaseDataBatch _sphereVsSphereBatch;

        /** @brief Batch of narrow-phase tests between sphere and capsule shapes. */
        NarrowPhaseDataBatch _sphereVsCapsuleBatch;

        /** @brief Batch of narrow-phase tests between capsule and capsule shapes. */
        NarrowPhaseDataBatch _capsuleVsCapsuleBatch;

        /** @brief Batch of narrow-phase tests between sphere and convex polyhedron shapes. */
        NarrowPhaseDataBatch _sphereVsConvexPolyhedronBatch;

        /** @brief Batch of narrow-phase tests between capsule and convex polyhedron shapes. */
        NarrowPhaseDataBatch _capsuleVsConvexPolyhedronBatch;

        /** @brief Batch of narrow-phase tests between two convex polyhedron shapes. */
        NarrowPhaseDataBatch _convexPolyhedronVsConvexPolyhedronBatch;
    };

} // namespace Vulkyrie
