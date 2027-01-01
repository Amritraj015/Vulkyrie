module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.types.collision_dispatch;

import vulkyrie.core.types;
import vulkyrie.physics.collision.narrowphase.capsule_vs_capsule_algorithm;
import vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms;
import vulkyrie.physics.collision.narrowphase.sphere_vs_capsule_algorithm;
import vulkyrie.physics.collision.narrowphase.sphere_vs_sphere_algorithm;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.types.narrow_phase_algorithm;

export namespace Vulkyrie {

    /** @brief Selects the narrow phase algorithm for a pair of collision shapes, based on their types. It also owns one
     * object of each algorithm.
     *
     * The selection is a lookup in a matrix with one row and one column for each CollisionShapeType. The constructor
     * fills it.
     */
    class CollisionDispatch {
    public:
        /** @brief Constructs the CollisionDispatch, initializing the collision matrix with the appropriate algorithms. */
        CollisionDispatch();

        VE_DELETE_MOVE_AND_COPY(CollisionDispatch);

        /** @brief Default destructor for CollisionDispatch. */
        ~CollisionDispatch() = default;

        /** @brief Returns the narrow phase algorithm for a pair of shape types.
         * @param shapeOne The type of the first shape.
         * @param shapeTwo The type of the second shape.
         * @returns The algorithm to use for this pair.
         */
        NarrowPhaseAlgorithm SelectNarrowPhaseAlgorithm(CollisionShapeType shapeOne, CollisionShapeType shapeTwo) const;

        [[nodiscard]] VE_INLINE CapsuleVsCapsuleAlgorithm &GetCapsuleVsCapsuleAlgorithm() {
            return _capsuleVsCapsuleAlgorithm;
        }

        [[nodiscard]] VE_INLINE CapsuleVsConvexPolyhedronAlgorithm &GetCapsuleVsConvexPolyhedronAlgorithm() {
            return _capsuleVsConvexPolyhedronAlgorithm;
        }

        [[nodiscard]] VE_INLINE ConvexPolyhedronVsConvexPolyhedronAlgorithm &GetConvexPolyhedronVsConvexPolyhedronAlgorithm() {
            return _convexPolyhedronVsConvexPolyhedronAlgorithm;
        }

        [[nodiscard]] VE_INLINE SphereVsCapsuleAlgorithm &GetSphereVsCapsuleAlgorithm() {
            return _sphereVsCapsuleAlgorithm;
        }

        [[nodiscard]] VE_INLINE SphereVsConvexPolyhedronAlgorithm &GetSphereVsConvexPolyhedronAlgorithm() {
            return _sphereVsConvexPolyhedronAlgorithm;
        }

        [[nodiscard]] VE_INLINE SphereVsSphereAlgorithm &GetSphereVsSphereAlgorithm() {
            return _sphereVsSphereAlgorithm;
        }

    private:
        /** @brief The algorithm for each pair of shape types, indexed with two CollisionShapeType values. */
        NarrowPhaseAlgorithm _collisionMatrix[SUPPORTED_COLLISION_SHAPE_TYPE_COUNT][SUPPORTED_COLLISION_SHAPE_TYPE_COUNT];

        /** @brief Instance of the capsule-vs-capsule narrow-phase algorithm, used for collision checks between pairs of capsule shapes. */
        CapsuleVsCapsuleAlgorithm _capsuleVsCapsuleAlgorithm;

        /** @brief Instance of the capsule-vs-convex-polyhedron narrow-phase algorithm, used for collision checks between pairs of capsule and convex polyhedron
         * shapes. */
        CapsuleVsConvexPolyhedronAlgorithm _capsuleVsConvexPolyhedronAlgorithm;

        /** @brief Instance of the convex-polyhedron-vs-convex-polyhedron narrow-phase algorithm, used for collision checks between pairs of convex polyhedron
         * shapes. */
        ConvexPolyhedronVsConvexPolyhedronAlgorithm _convexPolyhedronVsConvexPolyhedronAlgorithm;

        /** @brief Instance of the sphere-vs-capsule narrow-phase algorithm, used for collision checks between pairs of sphere and capsule shapes. */
        SphereVsCapsuleAlgorithm _sphereVsCapsuleAlgorithm;

        /** @brief Instance of the sphere-vs-convex-polyhedron narrow-phase algorithm, used for collision checks between pairs of sphere and convex polyhedron
         * shapes. */
        SphereVsConvexPolyhedronAlgorithm _sphereVsConvexPolyhedronAlgorithm;

        /** @brief Instance of the sphere-vs-sphere narrow-phase algorithm, used for collision checks between pairs of sphere shapes. */
        SphereVsSphereAlgorithm _sphereVsSphereAlgorithm;

        /** @brief Determines the algorithm for a pair of shape types. The constructor uses it to fill the matrix.
         * @param shapeOne The type of the first shape, as the integer value of its CollisionShapeType.
         * @param shapeTwo The type of the second shape, as the integer value of its CollisionShapeType.
         * @returns The algorithm to use for this pair. */
        static NarrowPhaseAlgorithm selectAlgorithm(i32 shapeOne, i32 shapeTwo);
    };

} // namespace Vulkyrie
