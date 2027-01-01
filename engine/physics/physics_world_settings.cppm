export module vulkyrie.physics.physics_world_settings;

import std;
import glm;
import vulkyrie.core.types;

export namespace Vulkyrie {

    struct PhysicsWorldSettings {
    public:
        PhysicsWorldSettings(const std::string &name)
            : Name(name) {
            Gravity = glm::vec3(0, -9.81f, 0);
            PersistentContactDistanceThresholdSquared = 0.03f * 0.03f;
            FrictionCoefficient = 0.3f;
            RestitutionVelocityThreshold = 0.5f;
            RestitutionCoefficient = 0.5f;
            EnableSleeping = true;
            VelocitySolverIterations = 6;
            PositionSolverIterations = 3;
            TimeToSleep = 1.0f;
            DefaultSleepLinearVelocity = f32(0.02);
            DefaultSleepAngularVelocity = f32(3.0) * (std::numbers::pi_v<f32> / f32(180.0));
            CosAngleSimilarContactManifold = f32(0.95);
        }

        std::string Name;
        glm::vec3 Gravity;
        f32 PersistentContactDistanceThresholdSquared;
        f32 FrictionCoefficient;
        f32 RestitutionVelocityThreshold;
        f32 RestitutionCoefficient;

        /** @brief How many iterations the solver uses for the velocity constraints in each step. */
        u16 VelocitySolverIterations;

        /** @brief How many iterations the solver uses for the position constraints in each step. */
        u16 PositionSolverIterations;

        /** @brief How long an island must be at rest before its bodies fall asleep, in seconds. */
        f32 TimeToSleep;

        /** @brief A body can only fall asleep while its linear velocity isn't greater than this value, in m/s. */
        f32 DefaultSleepLinearVelocity;

        /** @brief A body can only fall asleep while its angular velocity isn't greater than this value, in rad/s. */
        f32 DefaultSleepAngularVelocity;

        /** @brief Two contact manifolds are treated as the same one if the cosine of the angle between their contact
         * normals is at least this value. */
        f32 CosAngleSimilarContactManifold;

        /** @brief Whether bodies at rest can fall asleep. Sleeping bodies aren't simulated until something wakes them up. */
        bool EnableSleeping;
    };

} // namespace Vulkyrie
