export module vulkyrie.physics.types.narrow_phase_algorithm;

import vulkyrie.core.types;

export namespace Vulkyrie {

    enum class NarrowPhaseAlgorithm : i32 {
        NoCollisionCheck,
        SphereVsSphere,
        SphereVsCapsule,
        CapsuleVsCapsule,
        SphereVsConvexPolyhedron,
        CapsuleVsConvexPolyhedron,
        ConvexPolyhedronVsConvexPolyhedron
    };

} // namespace Vulkyrie
