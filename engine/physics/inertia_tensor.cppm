module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:internal.inertia_tensor;

import glm;
import vulkyrie.core.types;

namespace Vulkyrie {

    /** @brief Computes the world-space inverse inertia tensor from a body's orientation and its local-space inverse
     * inertia tensor diagonal. The local inertia tensor for common shapes is diagonal, so it is stored as a vec3.
     * The result is computed as R * diag(inverseInertiaTensorLocal) * Rᵀ, which is a symmetric matrix, so only
     * six unique elements are evaluated.
     * @param orientation The rotation matrix representing the body's current world-space orientation.
     * @param inverseInertiaTensorLocal The diagonal of the inverse inertia tensor in local space.
     * @param outInverseInertiaTensorWorld The resulting world-space inverse inertia tensor. */
    VE_INLINE void
    ComputeWorldSpaceInertiaTensorInverse(const glm::mat3 &orientation, const glm::vec3 &inverseInertiaTensorLocal, glm::mat3 &outInverseInertiaTensorWorld) {
        // M = R * diag(inv): scale each column of R by the corresponding inverse inertia value.
        const glm::vec3 m0 = orientation[0] * inverseInertiaTensorLocal.x;
        const glm::vec3 m1 = orientation[1] * inverseInertiaTensorLocal.y;
        const glm::vec3 m2 = orientation[2] * inverseInertiaTensorLocal.z;

        // Result = M * R^T = R * diag(inv) * R^T. The result is symmetric, so compute
        // only 6 unique elements: result_{i,j} = sum_k m_k[i] * orientation[k][j].
        outInverseInertiaTensorWorld[0][0] = m0[0] * orientation[0][0] + m1[0] * orientation[1][0] + m2[0] * orientation[2][0];
        outInverseInertiaTensorWorld[1][1] = m0[1] * orientation[0][1] + m1[1] * orientation[1][1] + m2[1] * orientation[2][1];
        outInverseInertiaTensorWorld[2][2] = m0[2] * orientation[0][2] + m1[2] * orientation[1][2] + m2[2] * orientation[2][2];

        const f32 e01 = m0[0] * orientation[0][1] + m1[0] * orientation[1][1] + m2[0] * orientation[2][1];
        const f32 e02 = m0[0] * orientation[0][2] + m1[0] * orientation[1][2] + m2[0] * orientation[2][2];
        const f32 e12 = m0[1] * orientation[0][2] + m1[1] * orientation[1][2] + m2[1] * orientation[2][2];

        outInverseInertiaTensorWorld[1][0] = e01;
        outInverseInertiaTensorWorld[0][1] = e01;
        outInverseInertiaTensorWorld[2][0] = e02;
        outInverseInertiaTensorWorld[0][2] = e02;
        outInverseInertiaTensorWorld[2][1] = e12;
        outInverseInertiaTensorWorld[1][2] = e12;
    }

} // namespace Vulkyrie
