module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.types.contact_point;

import glm;
import vulkyrie.physics.types.contact_point_data;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief A point where two bodies touch, with its normal, its position on both bodies and its penetration depth.
     * It also keeps the impulse that the solver applied in the previous step. */
    class ContactPoint final {
    public:
        /** @brief Creates a contact point with no penetration impulse. It isn't a resting contact.
         * @param contactPointData The result of the narrow phase. */
        explicit ContactPoint(const ContactPointData &contactPointData);

        // Copying and moving a contact point is allowed, but assigning to one isn't.
        ContactPoint(const ContactPoint &contactPoint) = default;
        ContactPoint(ContactPoint &&) = default;

        ContactPoint &operator=(const ContactPoint &) = delete;

        ContactPoint &operator=(ContactPoint &&) = delete;

        /** @brief Default destructor for ContactPoint. */
        ~ContactPoint() = default;

        /** @brief Returns the contact normal. It points from the first body to the second one.
         * @returns The normalized contact normal in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetWorldSpaceContactNormal() const {
            return _worldSpaceContactNormal;
        }

        /** @brief Returns the position of the contact on the first body.
         * @returns The position in the local space of the first body. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalSpaceContactPointOnBodyOne() const {
            return _localSpaceContactPointOnBodyOne;
        }

        /** @brief Returns the position of the contact on the second body.
         * @returns The position in the local space of the second body. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalSpaceContactPointOnBodyTwo() const {
            return _localSpaceContactPointOnBodyTwo;
        }

        /** @brief Returns how deep the two shapes overlap at this contact point, measured along the contact normal.
         * @returns The penetration depth. */
        [[nodiscard]] VE_INLINE f32 GetPenetrationDepth() const {
            return _penetrationDepth;
        }

        /** @brief Returns the accumulated impulse along the contact normal, which keeps the bodies from moving into
         * each other.
         * @returns The penetration impulse. */
        [[nodiscard]] VE_INLINE f32 GetPenetrationImpulse() const {
            return _penetrationImpulse;
        }

        /** @brief Sets the accumulated impulse along the contact normal. The solver starts the next step with it (warm
         * starting).
         * @param penetrationImpulse The penetration impulse. */
        VE_INLINE void SetPenetrationImpulse(f32 penetrationImpulse) {
            _penetrationImpulse = penetrationImpulse;
        }

        /** @brief Checks whether this is a resting contact, which means that it also existed in an earlier step. Only
         * the penetration impulse of a resting contact is used for warm starting.
         * @returns True if this is a resting contact, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsRestingContact() const {
            return _isRestingContact;
        }

        /** @brief Sets whether this is a resting contact, which means that it also existed in an earlier step.
         * @param isRestingContact True if this is a resting contact, false otherwise. */
        VE_INLINE void SetIsRestingContact(bool isRestingContact) {
            _isRestingContact = isRestingContact;
        }

    private:
        /** @brief The normalized contact normal in world space. It points from the first body to the second one. */
        glm::vec3 _worldSpaceContactNormal;

        /** @brief The position of the contact on the first body, in the local space of this body. */
        glm::vec3 _localSpaceContactPointOnBodyOne;

        /** @brief The position of the contact on the second body, in the local space of this body. */
        glm::vec3 _localSpaceContactPointOnBodyTwo;

        /** @brief How deep the two shapes overlap at this contact point. */
        f32 _penetrationDepth;

        /** @brief The accumulated impulse along the contact normal, which keeps the bodies from moving into each other.
         */
        f32 _penetrationImpulse;

        /** @brief Whether the contact also existed in an earlier step. */
        bool _isRestingContact;

        /** @brief A flag indicating whether this contact point is obsolete and should be removed from the contact manifold. */
        // bool _isObsolete;
    };

} // namespace Vulkyrie
