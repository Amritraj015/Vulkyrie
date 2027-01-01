export module vulkyrie.physics.types.joint_types;

import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The type of a joint. */
    enum class JointType : i32 { Fixed, Hinge, BallAndSocket, Slider };

    /** @brief How the solver brings two bodies back together when their joint has drifted apart. */
    enum class JointsPositionCorrectionTechnique : i32 { BaumgarteJoints, NonLinearGaussSeidel };

} // namespace Vulkyrie
