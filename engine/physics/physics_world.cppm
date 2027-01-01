module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:physics_world;

import std;
import glm;
import :collision.collider;
import :internal.components.ball_and_socket_joint_component_store;
import :internal.components.body_component_store;
import :internal.components.collider_component_store;
import :internal.components.entity_object_map;
import :internal.components.fixed_joint_component_store;
import :internal.components.hinge_joint_component_store;
import :internal.components.joint_component_store;
import :internal.components.rigid_body_component_store;
import :internal.components.slider_joint_component_store;
import :internal.components.transform_component_store;
import :internal.systems.collision_system;
import :internal.systems.constraint_solver_system;
import :internal.systems.contact_solver_system;
import :internal.systems.dynamics_system;
import vulkyrie.core.logger;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.ecs.entity_manager;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.physics_world_settings;
import vulkyrie.physics.types.collision_callback;
import vulkyrie.physics.types.event_listener;
import vulkyrie.physics.types.half_edge_mesh;
import vulkyrie.physics.types.islands;
import vulkyrie.physics.types.overlap_callback;

export namespace Vulkyrie {

    class BallAndSocketJoint;
    class Body;
    class FixedJoint;
    class HingeJoint;
    class Joint;
    class RigidBody;
    class SliderJoint;
    struct JointData;

    enum class ContactsPositionCorrectionTechnique : i32 {
        BaumgarteContacts,
        SplitImpulses,
    };

    class PhysicsWorld {
        // Bodies, colliders and joints keep their state in the stores below.
        friend class BallAndSocketJoint;
        friend class Body;
        friend class Collider;
        friend class FixedJoint;
        friend class HingeJoint;
        friend class Joint;
        friend class RigidBody;
        friend class SliderJoint;

    public:
        explicit PhysicsWorld(const PhysicsWorldSettings &settings);

        VE_DELETE_MOVE_AND_COPY(PhysicsWorld);

        ~PhysicsWorld();

        VE_INLINE void SetWarmStartupFlag(bool enableWarmStartup) {
            _enableWarmStartup = enableWarmStartup;
        }

        [[nodiscard]] VE_INLINE const PhysicsWorldSettings &GetSettings() const {
            return _settings;
        }

        [[nodiscard]] VE_INLINE EntityManager &GetEntityManager() {
            return _entityManager;
        }

        [[nodiscard]] VE_INLINE const std::string &GetWorldName() const {
            return _settings.Name;
        }

        [[nodiscard]] VE_INLINE u16 GetVelocitySolverIterations() const {
            return _settings.VelocitySolverIterations;
        }

        VE_INLINE void SetVelocitySolverIterations(u16 iterations) {
            VTRACE("PhysicsWorld: {} - Updating VelocitySolverIterations from {} to {}.", GetWorldName(), _settings.VelocitySolverIterations, iterations);

            _settings.VelocitySolverIterations = iterations;
        }

        [[nodiscard]] VE_INLINE u16 GetPositionSolverIterations() const {
            return _settings.PositionSolverIterations;
        }

        VE_INLINE void SetPositionSolverIterations(u16 iterations) {
            VTRACE("PhysicsWorld: {} - Updating PositionSolverIterations from {} to {}.", GetWorldName(), _settings.PositionSolverIterations, iterations);

            _settings.PositionSolverIterations = iterations;
        }

        VE_INLINE void SetContactsPositionCorrectionTechnique(ContactsPositionCorrectionTechnique technique) {
            switch (technique) {
                case ContactsPositionCorrectionTechnique::BaumgarteContacts:
                    _contactSolverSystem.SetSplitImpulseActiveFlag(false);
                    break;
                case ContactsPositionCorrectionTechnique::SplitImpulses:
                    _contactSolverSystem.SetSplitImpulseActiveFlag(true);
                    break;
            }
        }

        [[nodiscard]] VE_INLINE bool IsGravityEnabled() const {
            return _gravityEnabled;
        }

        VE_INLINE void SetGravityEnabled(bool enabled) {
            VTRACE("PhysicsWorld: {} - Updating GravityEnabled from {} to {}.", GetWorldName(), _gravityEnabled, enabled);

            _gravityEnabled = enabled;
        }

        [[nodiscard]] VE_INLINE const glm::vec3 &GetGravity() const {
            return _settings.Gravity;
        }

        VE_INLINE void SetGravity(glm::vec3 gravity) {
            VTRACE("PhysicsWorld: {} - Updating Gravity from {} to {}.", GetWorldName(), glm::to_string(_settings.Gravity), glm::to_string(gravity));

            _settings.Gravity = gravity;
        }

        [[nodiscard]] VE_INLINE bool IsSleepingEnabled() const {
            return _settings.EnableSleeping;
        }

        void SetSleepingEnabled(bool enabled);

        [[nodiscard]] VE_INLINE f32 GetSleepLinearVelocity() const {
            return _settings.DefaultSleepLinearVelocity;
        }

        VE_INLINE void SetSleepLinearVelocity(f32 velocity) {
            if (velocity >= 0.0f) {
                VTRACE("PhysicsWorld: {} - Updating SleepLinearVelocity from {} to {}.", GetWorldName(), _settings.DefaultSleepLinearVelocity, velocity);

                _settings.DefaultSleepLinearVelocity = velocity;
                _sleepLinearVelocitySquared = velocity * velocity;
            }
        }

        [[nodiscard]] VE_INLINE f32 GetSleepAngularVelocity() const {
            return _settings.DefaultSleepAngularVelocity;
        }

        VE_INLINE void SetSleepAngularVelocity(f32 velocity) {
            if (velocity >= 0.0f) {
                VTRACE("PhysicsWorld: {} - Updating SleepAngularVelocity from {} to {}.", GetWorldName(), _settings.DefaultSleepAngularVelocity, velocity);

                _settings.DefaultSleepAngularVelocity = velocity;
                _sleepAngularVelocitySquared = velocity * velocity;
            }
        }

        [[nodiscard]] VE_INLINE f32 GetTimeToSleep() const {
            return _settings.TimeToSleep;
        }

        VE_INLINE void SetTimeToSleep(f32 timeToSleep) {
            if (timeToSleep >= 0.0f) {
                VTRACE("PhysicsWorld: {} - Updating TimeToSleep from {} to {}.", GetWorldName(), _settings.TimeToSleep, timeToSleep);

                _settings.TimeToSleep = timeToSleep;
            }
        }

        [[nodiscard]] VE_INLINE EventListener *GetEventListener() const {
            return _eventListener;
        }

        VE_INLINE void SetEventListener(EventListener *eventListener) {
            _eventListener = eventListener;
        }

        // [[nodiscard]] VE_INLINE bool IsDebugRenderingEnabled() const {
        //     return _enableDebugRendering;
        // }

        [[nodiscard]] VE_INLINE AABB GetWorldAABB(const Collider &collider) const {
            if (collider.GetBroadPhaseID() == AABB_TREE_NULL_NODE) {
                return AABB();
            }

            return _collisionSystem.GetWorldAABB(collider.GetEntity());
        }

        /** @brief Returns how many pairs of colliders touched in the last step.
         * @returns The number of contact pairs. */
        [[nodiscard]] VE_INLINE usize GetContactPairCount() const {
            return _collisionSystem.GetCurrentContactPairs()->size();
        }

        void TestOverlap(Body &bodyOne, Body &bodyTwo);

        void TestOverlap(Body &body, OverlapCallback &callback);

        VE_INLINE void TestOverlap(OverlapCallback &callback) {
            _collisionSystem.TestOverlap(callback);
        }

        void TestCollision(Body &bodyOne, Body &bodyTwo, CollisionCallback &callback);

        void TestCollision(Body &body, CollisionCallback &callback);

        VE_INLINE void TestCollision(CollisionCallback &callback) {
            _collisionSystem.TestCollision(callback);
        }

        [[nodiscard]] VE_INLINE RigidBody &GetRigidBody(size_t index) {
            VASSERT(index < _rigidBodies.size(), "Rigid Body index out of bounds");

            return *_rigidBodies[index];
        }

        [[nodiscard]] VE_INLINE const RigidBody &GetRigidBody(size_t index) const {
            VASSERT(index < _rigidBodies.size(), "Rigid Body index out of bounds");

            return *_rigidBodies[index];
        }

        /** @brief Returns the rigid body that belongs to an entity.
         * @param entity The entity of a rigid body in this world.
         * @returns A reference to the rigid body. */
        [[nodiscard]] VE_INLINE RigidBody &GetRigidBody(Entity entity) {
            return _rigidBodyMap.Get(entity);
        }

        /** @brief Returns the rigid body that belongs to an entity.
         * @param entity The entity of a rigid body in this world.
         * @returns A const reference to the rigid body. */
        [[nodiscard]] VE_INLINE const RigidBody &GetRigidBody(Entity entity) const {
            return _rigidBodyMap.Get(entity);
        }

        /** @brief Returns the collider that belongs to an entity.
         * @param entity The entity of a collider in this world.
         * @returns A reference to the collider. */
        [[nodiscard]] VE_INLINE Collider &GetCollider(Entity entity) {
            return _colliderMap.Get(entity);
        }

        /** @brief Returns the collider that belongs to an entity.
         * @param entity The entity of a collider in this world.
         * @returns A const reference to the collider. */
        [[nodiscard]] VE_INLINE const Collider &GetCollider(Entity entity) const {
            return _colliderMap.Get(entity);
        }

        /** @brief Returns the joint that belongs to an entity.
         * @param entity The entity of a joint in this world.
         * @returns A reference to the joint. */
        [[nodiscard]] VE_INLINE Joint &GetJoint(Entity entity) {
            return _jointMap.Get(entity);
        }

        /** @brief Returns the joint that belongs to an entity.
         * @param entity The entity of a joint in this world.
         * @returns A const reference to the joint. */
        [[nodiscard]] VE_INLINE const Joint &GetJoint(Entity entity) const {
            return _jointMap.Get(entity);
        }

        void Update(Timestep timestep);

        RigidBody &CreateRigidBody(const TransformComponent &transform);
        void DestroyRigidBody(RigidBody &body);

        Joint &CreateJoint(const JointData &jointInfo);
        void DestroyJoint(const Joint &joint);

    private:
        [[nodiscard]] VE_INLINE BodyComponentStore &GetBodyComponentStore() {
            return _bodyStore;
        }

        [[nodiscard]] VE_INLINE RigidBodyComponentStore &GetRigidBodyComponentStore() {
            return _rigidBodyStore;
        }

        [[nodiscard]] VE_INLINE ColliderComponentStore &GetColliderComponentStore() {
            return _colliderStore;
        }

        [[nodiscard]] VE_INLINE TransformComponentStore &GetTransformComponentStore() {
            return _transformStore;
        }

        [[nodiscard]] VE_INLINE BallAndSocketJointComponentStore &GetBallAndSocketJointComponentStore() {
            return _basJointStore;
        }

        [[nodiscard]] VE_INLINE FixedJointComponentStore &GetFixedJointComponentStore() {
            return _fixedJointStore;
        }

        [[nodiscard]] VE_INLINE HingeJointComponentStore &GetHingeJointComponentStore() {
            return _hingeJointStore;
        }

        [[nodiscard]] VE_INLINE SliderJointComponentStore &GetSliderJointComponentStore() {
            return _sliderJointStore;
        }

        [[nodiscard]] VE_INLINE JointComponentStore &GetJointComponentStore() {
            return _jointStore;
        }

        [[nodiscard]] VE_INLINE CollisionSystem &GetCollisionSystem() {
            return _collisionSystem;
        }

        [[nodiscard]] VE_INLINE ConstraintSolverSystem &GetConstraintSolverSystem() {
            return _constraintSolverSystem;
        }

        /** @brief Adds a collider to the map that GetCollider() uses. The body that creates the collider calls this.
         * @param entity The entity of the collider.
         * @param collider The collider. It must stay alive until UnregisterCollider() is called. */
        VE_INLINE void RegisterCollider(Entity entity, Collider &collider) {
            _colliderMap.Set(entity, collider);
        }

        /** @brief Removes a collider from the map that GetCollider() uses. The body that owns the collider calls this
         * before it destroys the entity.
         * @param entity The entity of the collider. */
        VE_INLINE void UnregisterCollider(Entity entity) {
            _colliderMap.Remove(entity);
        }

        void SetActiveStatusForBody(Entity entity, bool active);

        PhysicsWorldSettings _settings;
        EntityManager _entityManager;

        BodyComponentStore _bodyStore;
        RigidBodyComponentStore _rigidBodyStore;
        ColliderComponentStore _colliderStore;
        TransformComponentStore _transformStore;
        BallAndSocketJointComponentStore _basJointStore;
        FixedJointComponentStore _fixedJointStore;
        HingeJointComponentStore _hingeJointStore;
        SliderJointComponentStore _sliderJointStore;
        JointComponentStore _jointStore;

        EntityObjectMap<RigidBody> _rigidBodyMap;
        EntityObjectMap<Collider> _colliderMap;
        EntityObjectMap<Joint> _jointMap;

        /** @brief The edge mesh for the triangles of concave shapes. It is declared before the collision system, which
         * keeps a reference to it. */
        HalfEdgeMesh _triangleHalfEdgeMesh;

        CollisionSystem _collisionSystem;
        ConstraintSolverSystem _constraintSolverSystem;
        DynamicsSystem _dynamicsSystem;
        ContactSolverSystem _contactSolverSystem;

        Islands _islands;

        std::vector<RigidBody *> _rigidBodies;
        std::vector<size_t> _processContactPairsOrderIslands;

        EventListener *_eventListener;

        f32 _sleepLinearVelocitySquared;
        f32 _sleepAngularVelocitySquared;

        bool _gravityEnabled;
        bool _enableWarmStartup;
        // bool _enableDebugRendering;

        void setJointStatus(Entity jointEntity, bool enabled);
        void enableDisableJoints();

        void solveContactsAndConstraints(Timestep timestep);
        void solvePositionCorrection();
        void createIslands();
        void updateSleepingBodies(Timestep timeStep);
        void addJointToBodies(Entity bodyOne, Entity bodyTwo, Entity joint);
        void updateBodiesInverseWorldInertiaTensors();
    };

} // namespace Vulkyrie
