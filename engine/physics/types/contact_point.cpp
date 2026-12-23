module;

#include "vulkyrie_macros.hpp"

module vulkyrie.physics.types.contact_point;

import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.physics.types.contact_point_data;

namespace Vulkyrie {

    ContactPoint::ContactPoint(const ContactPointData &contactPointData)
        : _worldSpaceContactNormal(contactPointData.WorldSpaceContactNormal)
        , _localSpaceContactPointOnBodyOne(contactPointData.LocalSpaceContactPointOnBodyOne)
        , _localSpaceContactPointOnBodyTwo(contactPointData.LocalSpaceContactPointOnBodyTwo)
        , _penetrationDepth(contactPointData.PenetrationDepth)
        , _penetrationImpulse(0.0f)
        , _isRestingContact(false) {
        VASSERT(_penetrationDepth > f32(0.0), "Penetration depth should be greater than zero for a valid contact point.");
        VASSERT(glm::abs(glm::length2(_worldSpaceContactNormal) - 1.0f) < 1.0e-4f, "Contact normal should be a normalized vector with length of 1.");
    }

} // namespace Vulkyrie
