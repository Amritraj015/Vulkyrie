export module vulkyrie.physics.types.body_type;

import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The type of a body, which decides how it moves. */
    enum class BodyType : i32 { Static, Kinematic, Dynamic };

} // namespace Vulkyrie
