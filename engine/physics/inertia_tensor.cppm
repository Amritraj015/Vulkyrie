module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:internal.inertia_tensor;

import glm;
import vulkyrie.core.types;

namespace Vulkyrie {

    /** @brief Computes the inverse inertia tensor in world space: R * diag(inverseInertiaTensorLocal) * R^T.
     * The result is symmetric, so only six of its elements are computed.
     * @param orientation The orientation of the body as a rotation matrix (R).
     * @param inverseInertiaTensorLocal The diagonal of the inverse inertia tensor in local space. The other elements
     * are zero for all shapes.
     * @param outInverseInertiaTensorWorld Receives the inverse inertia tensor in world space. */
    VE_INLINE void
    ComputeWorldSpaceInertiaTensorInverse(const glm::mat3 &orientation, const glm::vec3 &inverseInertiaTensorLocal, glm::mat3 &outInverseInertiaTensorWorld) {
        // Multiply each column of R by its value of the diagonal: M = R * diag(inverseInertiaTensorLocal).
        const glm::vec3 m0 = orientation[0] * inverseInertiaTensorLocal.x;
        const glm::vec3 m1 = orientation[1] * inverseInertiaTensorLocal.y;
        const glm::vec3 m2 = orientation[2] * inverseInertiaTensorLocal.z;

        // Multiply M by R^T. Each element is result[i][j] = sum over k of m_k[i] * orientation[k][j].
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
