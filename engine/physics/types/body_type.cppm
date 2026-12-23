export module vulkyrie.physics.types.body_type;

import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief Body type classification used by rigid bodies. Mirrors the runtime Body semantics. */
    enum class BodyType : i32 { Static, Kinematic, Dynamic };

} // namespace Vulkyrie
