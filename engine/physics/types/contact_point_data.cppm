export module vulkyrie.physics.types.contact_point_data;

import glm;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The result of a narrow phase algorithm for one contact point between two shapes. */
    struct ContactPointData final {
        /** @brief The normalized contact normal in world space. It points from the first body to the second one. */
        glm::vec3 WorldSpaceContactNormal;

        /** @brief The position of the contact on the first body, in the local space of this body. */
        glm::vec3 LocalSpaceContactPointOnBodyOne;

        /** @brief The position of the contact on the second body, in the local space of this body. */
        glm::vec3 LocalSpaceContactPointOnBodyTwo;

        /** @brief How deep the two shapes overlap at this contact point. */
        f32 PenetrationDepth;
    };

} // namespace Vulkyrie
