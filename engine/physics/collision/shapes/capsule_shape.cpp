module;

#include "vulkyrie_macros.hpp"

module vulkyrie.physics.collision.shapes.capsule_shape;

import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.convex_shape;
import vulkyrie.physics.physics_constants;

namespace Vulkyrie {

    CapsuleShape::CapsuleShape(f32 radius, f32 height)
        : ConvexShape(CollisionShapeType::Capsule, CollisionShapeName::Capsule, radius)
        , _halfHeight(height * 0.5f) {
        VASSERT(radius > 0.0f, "Radius must be positive for capsule shape.");
        VASSERT(height > 0.0f, "Height must be positive for capsule shape.");
    }

    glm::vec3 CapsuleShape::GetLocalInertiaTensor(f32 mass) const {
        // The tensor is the sum of the tensors of the cylinder and of the two hemispheres. The capsule is aligned with
        // the y-axis, r = _margin is its radius, and h = 2 * _halfHeight is the height of the cylinder.
        //
        // The mass is split by volume:
        //  mass_cylinder   = mass * (3*h) / (4*r + 3*h)
        //  mass_hemisphere = mass * (2*r) / (4*r + 3*h), for each of the two
        //
        // The tensor of a solid cylinder around its center:
        //  I_xx = I_zz = (1/12) * m * (3*r^2 + h^2)
        //  I_yy = (1/2) * m * r^2
        //
        // The tensor of a solid sphere around its center:
        //  I = (2/5) * m * r^2
        //
        // The hemispheres aren't at the center of the capsule, so the parallel axis theorem adds their distance to it
        // (sum2).
        const f32 height = _halfHeight + _halfHeight;
        const f32 radiusSquared = _margin * _margin;
        const f32 heightSquared = height * height;
        const f32 radiusSquaredDoubled = radiusSquared + radiusSquared;
        const f32 factorOne = f32(2.0f) * _margin / (f32(4.0f) * _margin + f32(3.0f) * height); // mass ratio for spheres
        const f32 factorTwo = f32(3.0f) * height / (f32(4.0f) * _margin + f32(3.0f) * height);  // mass ratio for cylinder
        const f32 sum1 = f32(0.4f) * radiusSquaredDoubled;                                      // (2/5) * r^2 for both spheres

        const f32 sum2 = f32(0.75) * height * _margin + f32(0.5) * heightSquared;     // parallel axis terms for spheres
        const f32 sum3 = f32(0.25) * radiusSquared + f32(1.0 / 12.0) * heightSquared; // cylinder inertia
        const f32 IxxAndzz = factorOne * mass * (sum1 + sum2) + factorTwo * mass * sum3;
        const f32 Iyy = factorOne * mass * sum1 + factorTwo * mass * f32(0.25) * radiusSquaredDoubled;

        return glm::vec3(IxxAndzz, Iyy, IxxAndzz);
    }

    bool CapsuleShape::ContainsPoint(const glm::vec3 &localPoint) const {
        // The capsule consists of a cylinder along the y-axis, with the height 2 * _halfHeight and the radius _margin,
        // and of a hemisphere at each end. A point is inside the capsule if one of these is true:
        // - It is closer to the y-axis than the radius, and its y is between the two ends of the cylinder.
        // - It is closer to the center of one of the hemispheres (y = +_halfHeight or y = -_halfHeight) than the
        //   radius.
        const f32 diffYCenterSphere1 = localPoint.y - _halfHeight; // distance to top cap center
        const f32 diffYCenterSphere2 = localPoint.y + _halfHeight; // distance to bottom cap center
        const f32 xSquare = localPoint.x * localPoint.x;
        const f32 zSquare = localPoint.z * localPoint.z;
        const f32 squareRadius = _margin * _margin;

        // Cylinder check: point is within radius in xz-plane and between the caps in y
        // Hemisphere checks: point is within radius of either cap center
        return ((xSquare + zSquare) < squareRadius && localPoint.y < _halfHeight && localPoint.y > -_halfHeight) ||
               (xSquare + zSquare + diffYCenterSphere1 * diffYCenterSphere1) < squareRadius ||
               (xSquare + zSquare + diffYCenterSphere2 * diffYCenterSphere2) < squareRadius;
    }

} // namespace Vulkyrie
