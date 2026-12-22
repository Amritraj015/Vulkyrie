module vulkyrie.physics.world;

namespace Vulkyrie {

    NarrowPhaseInput::NarrowPhaseInput()
        : _sphereVsSphereBatch()
        , _sphereVsCapsuleBatch()
        , _capsuleVsCapsuleBatch()
        , _sphereVsConvexPolyhedronBatch()
        , _capsuleVsConvexPolyhedronBatch()
        , _convexPolyhedronVsConvexPolyhedronBatch() {
    }

} // namespace Vulkyrie
