module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.components.rigid_body_component_store;

import std;
import glm;
import :internal.components.component_store;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.body_type;

namespace Vulkyrie {

    /** @brief The data for adding a rigid body to the store, see `RigidBodyComponentStore::AddComponent`. The store
     * copies it, so it can be a temporary object. */
    struct RigidBodyComponent final {
    public:
        /** @brief Initial body type (static / kinematic / dynamic). */
        BodyType Type;

        /** @brief The world-space position of the body when it is created. */
        glm::vec3 WorldPosition;

        /** @brief Creates the data of a rigid body.
         * @param type The type of the body.
         * @param worldPosition The world-space position of the body. */
        RigidBodyComponent(BodyType type, const glm::vec3 &worldPosition)
            : Type(type)
            , WorldPosition(worldPosition) {
        }
    };

    /** @brief Holds the data of all rigid bodies, such as their masses, velocities and forces.
     *
     * Each property has an array of its own, and the data of one body has the same index in all of them (structure of
     * arrays). A loop over all bodies therefore reads only the properties that it needs, which is cache friendly.
     *
     * The components of the enabled bodies come first, in the indices [0, _activeCount). The components of the disabled
     * ones, such as sleeping bodies, follow in [_activeCount, size). The simulation only goes through the first part.
     */
    class RigidBodyComponentStore final : public ComponentStore {
    public:
        /** @brief Constructs an instance of RigidBodyComponentStore. */
        RigidBodyComponentStore();

        VE_DELETE_MOVE_AND_COPY(RigidBodyComponentStore);

        /** @brief Destructor for RigidBodyComponentStore. */
        ~RigidBodyComponentStore() override = default;

        /** @brief Adds the data of a rigid body.
         * @param entity The entity of the body. It must not have a RigidBodyComponent yet.
         * @param component The data to copy into the store.
         * @param active True to add the body to the enabled part of the store, false to add it to the disabled part. */
        void AddComponent(Entity entity, const RigidBodyComponent &component, bool active);

        /** @brief Checks whether a body may be put to sleep when it has been at rest long enough.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns True if the body is allowed to sleep, false otherwise. */
        [[nodiscard]] VE_INLINE bool CanSleep(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return static_cast<bool>(_canSleepFlags[_entityToComponentIndex.find(bodyEntity)->second]);
        }

        /** @brief Checks whether the body at an index may be put to sleep when it has been at rest long enough.
         * @param componentIndex The index of the body's component in this store.
         * @returns True if the body is allowed to sleep, false otherwise. */
        [[nodiscard]] VE_INLINE bool CanSleepAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _canSleepFlags.size(), "componentIndex out of bounds for _canSleepFlags");

            return static_cast<bool>(_canSleepFlags[componentIndex]);
        }

        /** @brief Sets whether a body may be put to sleep when it has been at rest long enough.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param canSleep True to allow the body to sleep, false otherwise. */
        VE_INLINE void SetCanSleep(Entity bodyEntity, bool canSleep) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _canSleepFlags[_entityToComponentIndex.find(bodyEntity)->second] = static_cast<u8>(canSleep);
        }

        /** @brief Checks whether a body sleeps. A sleeping body isn't simulated until something wakes it up.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns True if the body sleeps, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsSleeping(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return static_cast<bool>(_isSleepingFlags[_entityToComponentIndex.find(bodyEntity)->second]);
        }

        /** @brief Marks a body as sleeping or awake. This only sets the flag. `RigidBody::SetIsSleeping` does
         * everything else that belongs to it.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param isSleeping True to mark the body as sleeping, false to mark it as awake. */
        VE_INLINE void SetIsSleeping(Entity bodyEntity, bool isSleeping) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _isSleepingFlags[_entityToComponentIndex.find(bodyEntity)->second] = static_cast<u8>(isSleeping);
        }

        /** @brief Returns the time that a body has been at rest. The body is put to sleep when it has been at rest long
         * enough.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The time, in seconds. */
        [[nodiscard]] VE_INLINE f32 GetSleepTime(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _sleepTimes[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the time that the body at an index has been at rest.
         * @param componentIndex The index of the body's component in this store.
         * @returns The time, in seconds. */
        [[nodiscard]] VE_INLINE f32 GetSleepTimeAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _sleepTimes.size(), "componentIndex out of bounds for _sleepTimes.");

            return _sleepTimes[componentIndex];
        }

        /** @brief Sets the time that a body has been at rest.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param sleepTime The new time, in seconds. */
        VE_INLINE void SetSleepTime(Entity bodyEntity, f32 sleepTime) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _sleepTimes[_entityToComponentIndex.find(bodyEntity)->second] = sleepTime;
        }

        /** @brief Sets the time that the body at an index has been at rest.
         * @param componentIndex The index of the body's component in this store.
         * @param sleepTime The new time, in seconds. */
        VE_INLINE void SetSleepTimeAtIndex(size_t componentIndex, f32 sleepTime) {
            VASSERT(componentIndex < _sleepTimes.size(), "componentIndex out of bounds for _sleepTimes.");

            _sleepTimes[componentIndex] = sleepTime;
        }

        /** @brief Returns the type of a body. A static body never moves, a kinematic body moves at the velocity that it
         * was given and ignores forces, and a dynamic body reacts to forces and constraints.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The body type. */
        [[nodiscard]] VE_INLINE BodyType GetBodyType(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _bodyTypes[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the type of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The body type. */
        [[nodiscard]] VE_INLINE BodyType GetBodyTypeAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _bodyTypes.size(), "componentIndex out of bounds of _bodyTypes.");

            return _bodyTypes[componentIndex];
        }

        /** @brief Sets the type of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param bodyType The new body type. */
        VE_INLINE void SetBodyType(Entity bodyEntity, BodyType bodyType) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _bodyTypes[_entityToComponentIndex.find(bodyEntity)->second] = bodyType;
        }

        /** @brief Returns the linear velocity of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The velocity, in meters per second, in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLinearVelocity(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _linearVelocities[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the linear velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The velocity, in meters per second, in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLinearVelocityAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _linearVelocities[componentIndex];
        }

        /** @brief Sets the linear velocity of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param linearVelocity The new velocity, in meters per second, in world space. */
        VE_INLINE void SetLinearVelocity(Entity bodyEntity, const glm::vec3 &linearVelocity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _linearVelocities[_entityToComponentIndex.find(bodyEntity)->second] = linearVelocity;
        }

        /** @brief Sets the linear velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param linearVelocity The new velocity, in meters per second, in world space. */
        VE_INLINE void SetLinearVelocityAtIndex(size_t componentIndex, const glm::vec3 &linearVelocity) {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            _linearVelocities[componentIndex] = linearVelocity;
        }

        /** @brief Returns the angular velocity of a body. It is a vector along the axis of rotation, and its length is
         * the speed.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The velocity, in radians per second, in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetAngularVelocity(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _angularVelocities[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the angular velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The velocity, in radians per second, in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetAngularVelocityAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _angularVelocities[componentIndex];
        }

        /** @brief Sets the angular velocity of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param angularVelocity The new velocity, in radians per second, in world space. */
        VE_INLINE void SetAngularVelocity(Entity bodyEntity, const glm::vec3 &angularVelocity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _angularVelocities[_entityToComponentIndex.find(bodyEntity)->second] = angularVelocity;
        }

        /** @brief Sets the angular velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param angularVelocity The new velocity, in radians per second, in world space. */
        VE_INLINE void SetAngularVelocityAtIndex(size_t componentIndex, const glm::vec3 &angularVelocity) {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            _angularVelocities[componentIndex] = angularVelocity;
        }

        /** @brief Returns the sum of the external forces on a body. The simulation applies it in the next step.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The force, in newtons, in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetExternalForce(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _externalForces[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the sum of the external forces on the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The force, in newtons, in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetExternalForceAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _externalForces[componentIndex];
        }

        /** @brief Sets the sum of the external forces on a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param externalForce The new force, in newtons, in world space. */
        VE_INLINE void SetExternalForce(Entity bodyEntity, const glm::vec3 &externalForce) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _externalForces[_entityToComponentIndex.find(bodyEntity)->second] = externalForce;
        }

        /** @brief Sets the sum of the external forces on the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param externalForce The new force, in newtons, in world space. */
        VE_INLINE void SetExternalForceAtIndex(size_t componentIndex, const glm::vec3 &externalForce) {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            _externalForces[componentIndex] = externalForce;
        }

        /** @brief Returns the sum of the external torques on a body. The simulation applies it in the next step.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The torque, in newton-meters, in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetExternalTorque(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _externalTorques[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the sum of the external torques on the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The torque, in newton-meters, in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetExternalTorqueAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _externalTorques[componentIndex];
        }

        /** @brief Sets the sum of the external torques on a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param externalTorque The new torque, in newton-meters, in world space. */
        VE_INLINE void SetExternalTorque(Entity bodyEntity, const glm::vec3 &externalTorque) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _externalTorques[_entityToComponentIndex.find(bodyEntity)->second] = externalTorque;
        }

        /** @brief Sets the sum of the external torques on the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param externalTorque The new torque, in newton-meters, in world space. */
        VE_INLINE void SetExternalTorqueAtIndex(size_t componentIndex, const glm::vec3 &externalTorque) {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            _externalTorques[componentIndex] = externalTorque;
        }

        /** @brief Returns the linear damping factor of a body. Damping slows the body down over time, as air resistance
         * does, and a higher factor slows it down faster.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The damping factor. */
        [[nodiscard]] VE_INLINE f32 GetLinearDamping(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _linearDampings[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the linear damping factor of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The damping factor. */
        [[nodiscard]] VE_INLINE f32 GetLinearDampingAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _linearDampings[componentIndex];
        }

        /** @brief Sets the linear damping factor of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param linearDamping The new damping factor. */
        VE_INLINE void SetLinearDamping(Entity bodyEntity, f32 linearDamping) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _linearDampings[_entityToComponentIndex.find(bodyEntity)->second] = linearDamping;
        }

        /** @brief Returns the angular damping factor of a body. Damping slows the rotation down over time, as air
         * resistance does, and a higher factor slows it down faster.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The damping factor. */
        [[nodiscard]] VE_INLINE f32 GetAngularDamping(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _angularDampings[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the angular damping factor of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The damping factor. */
        [[nodiscard]] VE_INLINE f32 GetAngularDampingAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _angularDampings[componentIndex];
        }

        /** @brief Sets the angular damping factor of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param angularDamping The new damping factor. */
        VE_INLINE void SetAngularDamping(Entity bodyEntity, f32 angularDamping) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _angularDampings[_entityToComponentIndex.find(bodyEntity)->second] = angularDamping;
        }

        /** @brief Returns the mass of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The mass, in kilograms. */
        [[nodiscard]] VE_INLINE f32 GetMass(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _masses[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the mass of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The mass, in kilograms. */
        [[nodiscard]] VE_INLINE f32 GetMassAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _masses[componentIndex];
        }

        /** @brief Sets the mass of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param mass The new mass, in kilograms. */
        VE_INLINE void SetMass(Entity bodyEntity, f32 mass) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _masses[_entityToComponentIndex.find(bodyEntity)->second] = mass;
        }

        /** @brief Returns the inverse mass (1 / mass) of a body. It is 0 for a body that forces can't move, such as a
         * static or kinematic one.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The inverse mass, in 1/kg. */
        [[nodiscard]] VE_INLINE f32 GetInverseMass(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _inverseMasses[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the inverse mass (1 / mass) of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The inverse mass, in 1/kg. */
        [[nodiscard]] VE_INLINE f32 GetInverseMassAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _inverseMasses[componentIndex];
        }

        /** @brief Sets the inverse mass (1 / mass) of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param inverseMass The new inverse mass, in 1/kg. */
        VE_INLINE void SetInverseMass(Entity bodyEntity, f32 inverseMass) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _inverseMasses[_entityToComponentIndex.find(bodyEntity)->second] = inverseMass;
        }

        /** @brief Returns the inertia tensor of a body in its local space. It says how strongly the body resists a
         * change of its rotation around each axis.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The tensor, as the diagonal of the matrix, in kg·m². */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalInertiaTensor(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _localInertiaTensors[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the inertia tensor of the body at an index in its local space.
         * @param componentIndex The index of the body's component in this store.
         * @returns The tensor, as the diagonal of the matrix, in kg·m². */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalInertiaTensorAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _localInertiaTensors.size(), "componentIndex out of bounds of _localInertiaTensors.");

            return _localInertiaTensors[componentIndex];
        }

        /** @brief Sets the inertia tensor of a body in its local space.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param inertiaTensorLocal The new tensor, as the diagonal of the matrix, in kg·m². */
        VE_INLINE void SetLocalInertiaTensor(Entity bodyEntity, const glm::vec3 &inertiaTensorLocal) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _localInertiaTensors[_entityToComponentIndex.find(bodyEntity)->second] = inertiaTensorLocal;
        }

        /** @brief Returns the inverse of the local inertia tensor of a body. A component is 0 if torques can't rotate
         * the body around that axis.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The inverse tensor, as the diagonal of the matrix, in 1/(kg·m²). */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetInverseLocalInertiaTensor(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _inverseLocalInertiaTensors[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the inverse of the local inertia tensor of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The inverse tensor, as the diagonal of the matrix, in 1/(kg·m²). */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetInverseLocalInertiaTensorAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _inverseLocalInertiaTensors.size(), "componentIndex out of bounds of _inverseLocalInertiaTensors.");

            return _inverseLocalInertiaTensors[componentIndex];
        }

        /** @brief Returns the inverse of the inertia tensor of a body in world space. Each simulation step computes it
         * again from the inverse local tensor and the orientation of the body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The inverse tensor, in 1/(kg·m²). */
        [[nodiscard]] VE_INLINE const glm::mat3 &GetInverseWorldInertiaTensor(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _inverseWorldInertiaTensors[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the inverse of the inertia tensor of the body at an index in world space.
         * @param componentIndex The index of the body's component in this store.
         * @returns The inverse tensor, in 1/(kg·m²). */
        [[nodiscard]] VE_INLINE glm::mat3 &GetInverseWorldInertiaTensorAtIndex(size_t componentIndex) {
            VASSERT(componentIndex < _entities.size(), "Component index out of bounds.");

            return _inverseWorldInertiaTensors[componentIndex];
        }

        /** @brief Sets the inverse of the inertia tensor of a body in world space.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param inertiaTensor The new inverse tensor, in 1/(kg·m²). */
        VE_INLINE void SetInverseWorldInertiaTensor(Entity bodyEntity, const glm::mat3 &inertiaTensor) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _inverseWorldInertiaTensors[_entityToComponentIndex.find(bodyEntity)->second] = inertiaTensor;
        }

        /** @brief Sets the inverse of the local inertia tensor of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param inertiaTensorLocalInverse The new inverse tensor, as the diagonal of the matrix, in 1/(kg·m²). */
        VE_INLINE void SetInverseLocalInertiaTensor(Entity bodyEntity, const glm::vec3 &inertiaTensorLocalInverse) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _inverseLocalInertiaTensors[_entityToComponentIndex.find(bodyEntity)->second] = inertiaTensorLocalInverse;
        }

        /** @brief Returns the constrained linear velocity of a body. It is the velocity during the current step. The
         * constraint solver changes it until contacts and joints are satisfied.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The velocity, in meters per second. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetConstrainedLinearVelocity(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _constrainedLinearVelocities[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the constrained linear velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The velocity, in meters per second. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetConstrainedLinearVelocityAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _constrainedLinearVelocities.size(), "Component index out of bounds.");

            return _constrainedLinearVelocities[componentIndex];
        }

        /** @brief Returns the constrained angular velocity of a body. It is the velocity during the current step. The
         * constraint solver changes it until contacts and joints are satisfied.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The velocity, in radians per second. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetConstrainedAngularVelocity(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _constrainedAngularVelocities[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the constrained angular velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The velocity, in radians per second. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetConstrainedAngularVelocityAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _constrainedAngularVelocities.size(), "Component index out of bounds.");

            return _constrainedAngularVelocities[componentIndex];
        }

        /** @brief Returns the split linear velocity of a body. The solver uses this separate velocity to push
         * overlapping bodies apart, so that the correction doesn't add speed to the body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The velocity, in meters per second. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetSplitLinearVelocity(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _splitLinearVelocities[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the split linear velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The velocity, in meters per second. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetSplitLinearVelocityAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _splitLinearVelocities.size(), "Component index out of bounds.");

            return _splitLinearVelocities[componentIndex];
        }

        /** @brief Returns the split angular velocity of a body. The solver uses this separate velocity to push
         * overlapping bodies apart, so that the correction doesn't add speed to the body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The velocity, in radians per second. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetSplitAngularVelocity(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _splitAngularVelocities[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the split angular velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns The velocity, in radians per second. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetSplitAngularVelocityAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _splitAngularVelocities.size(), "Component index out of bounds.");

            return _splitAngularVelocities[componentIndex];
        }

        /** @brief Returns the constrained position of a body. It is the position of the center of mass at the end of
         * the current step. The constraint solver corrects it if a joint has drifted apart.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns A reference to the position in world space, which the solver writes to. */
        [[nodiscard]] VE_INLINE glm::vec3 &GetConstrainedPosition(Entity bodyEntity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _constrainedPositions[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the constrained position of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns A reference to the position in world space, which the solver writes to. */
        [[nodiscard]] VE_INLINE glm::vec3 &GetConstrainedPositionAtIndex(size_t componentIndex) {
            VASSERT(componentIndex < _constrainedPositions.size(), "Component index out of bounds.");

            return _constrainedPositions[componentIndex];
        }

        /** @brief Returns the constrained orientation of a body. It is the orientation at the end of the current step.
         * The constraint solver corrects it if a joint has drifted apart.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns A reference to the orientation in world space, which the solver writes to. */
        [[nodiscard]] VE_INLINE glm::quat &GetConstrainedOrientation(Entity bodyEntity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _constrainedOrientations[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the constrained orientation of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns A reference to the orientation in world space, which the solver writes to. */
        [[nodiscard]] VE_INLINE glm::quat &GetConstrainedOrientationAtIndex(size_t componentIndex) {
            VASSERT(componentIndex < _constrainedOrientations.size(), "Component index out of bounds.");

            return _constrainedOrientations[componentIndex];
        }

        /** @brief Returns the center of mass of a body in its local space.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The center of mass. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalCenterOfMass(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _localCenterOfMasses[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the center of mass of the body at an index in its local space.
         * @param componentIndex The index of the body's component in this store.
         * @returns The center of mass. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalCenterOfMassAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _localCenterOfMasses.size(), "Component index out of bounds.");

            return _localCenterOfMasses[componentIndex];
        }

        /** @brief Returns the center of mass of a body in world space. Each simulation step updates it.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The center of mass. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetWorldCenterOfMass(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _worldCenterOfMasses[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the center of mass of the body at an index in world space.
         * @param componentIndex The index of the body's component in this store.
         * @returns The center of mass. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetWorldCenterOfMassAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _worldCenterOfMasses.size(), "Component index out of bounds.");

            return _worldCenterOfMasses[componentIndex];
        }

        /** @brief Checks whether the gravity of the physics world acts on a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns True if gravity is enabled for the body, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsGravityEnabled(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return static_cast<bool>(_gravityEnabledFlags[_entityToComponentIndex.find(bodyEntity)->second]);
        }

        /** @brief Checks whether the gravity of the physics world acts on the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns True if gravity is enabled for the body, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsGravityEnabledAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _gravityEnabledFlags.size(), "Component index out of bounds.");

            return static_cast<bool>(_gravityEnabledFlags[componentIndex]);
        }

        /** @brief Returns the factors that lock the movement of a body along each world axis. With 1 the body moves
         * freely along the axis, with 0 forces and impulses can't move it. This can keep a body on a rail or in a
         * plane.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The factors of the x, y and z axes. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLinearLockAxisFactor(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _linearLockAxisFactors[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the factors that lock the movement of the body at an index along each world axis.
         * @param componentIndex The index of the body's component in this store.
         * @returns The factors of the x, y and z axes. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLinearLockAxisFactorAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _linearLockAxisFactors.size(), "Component index out of bounds.");

            return _linearLockAxisFactors[componentIndex];
        }

        /** @brief Returns the factors that lock the rotation of a body around each world axis. With 1 the body rotates
         * freely around the axis, with 0 torques and impulses can't rotate it. This can limit a body to a single axis
         * of rotation.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns The factors of the x, y and z axes. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetAngularLockAxisFactor(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _angularLockAxisFactors[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Returns the factors that lock the rotation of the body at an index around each world axis.
         * @param componentIndex The index of the body's component in this store.
         * @returns The factors of the x, y and z axes. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetAngularLockAxisFactorAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _angularLockAxisFactors.size(), "Component index out of bounds.");

            return _angularLockAxisFactors[componentIndex];
        }

        /** @brief Sets the constrained linear velocity of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param constrainedLinearVelocity The new velocity, in meters per second. */
        VE_INLINE void SetConstrainedLinearVelocity(Entity bodyEntity, const glm::vec3 &constrainedLinearVelocity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _constrainedLinearVelocities[_entityToComponentIndex.find(bodyEntity)->second] = constrainedLinearVelocity;
        }

        /** @brief Sets the constrained linear velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param constrainedLinearVelocity The new velocity, in meters per second. */
        VE_INLINE void SetConstrainedLinearVelocityAtIndex(size_t componentIndex, const glm::vec3 &constrainedLinearVelocity) {
            VASSERT(componentIndex < _constrainedLinearVelocities.size(), "Component index out of bounds.");

            _constrainedLinearVelocities[componentIndex] = constrainedLinearVelocity;
        }

        /** @brief Sets the constrained angular velocity of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param constrainedAngularVelocity The new velocity, in radians per second. */
        VE_INLINE void SetConstrainedAngularVelocity(Entity bodyEntity, const glm::vec3 &constrainedAngularVelocity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _constrainedAngularVelocities[_entityToComponentIndex.find(bodyEntity)->second] = constrainedAngularVelocity;
        }

        /** @brief Sets the constrained angular velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param constrainedAngularVelocity The new velocity, in radians per second. */
        VE_INLINE void SetConstrainedAngularVelocityAtIndex(size_t componentIndex, const glm::vec3 &constrainedAngularVelocity) {
            VASSERT(componentIndex < _constrainedAngularVelocities.size(), "Component index out of bounds.");

            _constrainedAngularVelocities[componentIndex] = constrainedAngularVelocity;
        }

        /** @brief Sets the split linear velocity of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param splitLinearVelocity The new velocity, in meters per second. */
        VE_INLINE void SetSplitLinearVelocity(Entity bodyEntity, const glm::vec3 &splitLinearVelocity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _splitLinearVelocities[_entityToComponentIndex.find(bodyEntity)->second] = splitLinearVelocity;
        }

        /** @brief Sets the split linear velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param splitLinearVelocity The new velocity, in meters per second. */
        VE_INLINE void SetSplitLinearVelocityAtIndex(size_t componentIndex, const glm::vec3 &splitLinearVelocity) {
            VASSERT(componentIndex < _splitLinearVelocities.size(), "Component index out of bounds.");

            _splitLinearVelocities[componentIndex] = splitLinearVelocity;
        }

        /** @brief Sets the split angular velocity of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param splitAngularVelocity The new velocity, in radians per second. */
        VE_INLINE void SetSplitAngularVelocity(Entity bodyEntity, const glm::vec3 &splitAngularVelocity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _splitAngularVelocities[_entityToComponentIndex.find(bodyEntity)->second] = splitAngularVelocity;
        }

        /** @brief Sets the split angular velocity of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param splitAngularVelocity The new velocity, in radians per second. */
        VE_INLINE void SetSplitAngularVelocityAtIndex(size_t componentIndex, const glm::vec3 &splitAngularVelocity) {
            VASSERT(componentIndex < _splitAngularVelocities.size(), "Component index out of bounds.");

            _splitAngularVelocities[componentIndex] = splitAngularVelocity;
        }

        /** @brief Sets the constrained position of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param constrainedPosition The new position, in world space. */
        VE_INLINE void SetConstrainedPosition(Entity bodyEntity, const glm::vec3 &constrainedPosition) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _constrainedPositions[_entityToComponentIndex.find(bodyEntity)->second] = constrainedPosition;
        }

        /** @brief Sets the constrained position of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param constrainedPosition The new position, in world space. */
        VE_INLINE void SetConstrainedPositionAtIndex(size_t componentIndex, const glm::vec3 &constrainedPosition) {
            VASSERT(componentIndex < _constrainedPositions.size(), "Component index out of bounds.");

            _constrainedPositions[componentIndex] = constrainedPosition;
        }

        /** @brief Sets the constrained orientation of a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param constrainedOrientation The new orientation, in world space. */
        VE_INLINE void SetConstrainedOrientation(Entity bodyEntity, const glm::quat &constrainedOrientation) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _constrainedOrientations[_entityToComponentIndex.find(bodyEntity)->second] = constrainedOrientation;
        }

        /** @brief Sets the constrained orientation of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @param constrainedOrientation The new orientation, in world space. */
        VE_INLINE void SetConstrainedOrientationAtIndex(size_t componentIndex, const glm::quat &constrainedOrientation) {
            VASSERT(componentIndex < _constrainedOrientations.size(), "Component index out of bounds.");

            _constrainedOrientations[componentIndex] = constrainedOrientation;
        }

        /** @brief Sets the center of mass of a body in its local space.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param centerOfMassLocal The new center of mass. */
        VE_INLINE void SetLocalCenterOfMass(Entity bodyEntity, const glm::vec3 &centerOfMassLocal) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _localCenterOfMasses[_entityToComponentIndex.find(bodyEntity)->second] = centerOfMassLocal;
        }

        /** @brief Sets the center of mass of a body in world space.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param centerOfMassWorld The new center of mass. */
        VE_INLINE void SetWorldCenterOfMass(Entity bodyEntity, const glm::vec3 &centerOfMassWorld) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _worldCenterOfMasses[_entityToComponentIndex.find(bodyEntity)->second] = centerOfMassWorld;
        }

        /** @brief Sets the center of mass of the body at an index in world space.
         * @param componentIndex The index of the body's component in this store.
         * @param centerOfMassWorld The new center of mass. */
        VE_INLINE void SetWorldCenterOfMassAtIndex(size_t componentIndex, const glm::vec3 &centerOfMassWorld) {
            VASSERT(componentIndex < _worldCenterOfMasses.size(), "Component index out of bounds.");

            _worldCenterOfMasses[componentIndex] = centerOfMassWorld;
        }

        /** @brief Sets whether the gravity of the physics world acts on a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param isGravityEnabled True to enable gravity for the body, false to disable it. */
        VE_INLINE void SetGravityEnabled(Entity bodyEntity, bool isGravityEnabled) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _gravityEnabledFlags[_entityToComponentIndex.find(bodyEntity)->second] = static_cast<u8>(isGravityEnabled);
        }

        /** @brief Checks whether a body was already added to an island in this step. An island is a group of bodies
         * that are connected by contacts or joints. Each island is solved and put to sleep as a whole.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns True if the body is already in an island, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsInIsland(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return static_cast<bool>(_isInIslandFlags[_entityToComponentIndex.find(bodyEntity)->second]);
        }

        /** @brief Checks whether the body at an index was already added to an island in this step.
         * @param componentIndex The index of the body's component in this store.
         * @returns True if the body is already in an island, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsInIslandAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _isInIslandFlags.size(), "Component index out of bounds.");

            return static_cast<bool>(_isInIslandFlags[componentIndex]);
        }

        /** @brief Marks whether a body was added to an island in this step.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param isInIsland True if the body is in an island, false otherwise. */
        VE_INLINE void SetInIsland(Entity bodyEntity, bool isInIsland) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _isInIslandFlags[_entityToComponentIndex.find(bodyEntity)->second] = static_cast<u8>(isInIsland);
        }

        /** @brief Marks whether the body at an index was added to an island in this step.
         * @param componentIndex The index of the body's component in this store.
         * @param isInIsland True if the body is in an island, false otherwise. */
        VE_INLINE void SetInIslandAtIndex(size_t componentIndex, bool isInIsland) {
            VASSERT(componentIndex < _isInIslandFlags.size(), "Component index out of bounds.");

            _isInIslandFlags[componentIndex] = static_cast<u8>(isInIsland);
        }

        /** @brief Sets the factors that lock the movement of a body along each world axis.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param linearLockAxisFactor The new factors of the x, y and z axes. */
        VE_INLINE void SetLinearLockAxisFactor(Entity bodyEntity, const glm::vec3 &linearLockAxisFactor) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _linearLockAxisFactors[_entityToComponentIndex.find(bodyEntity)->second] = linearLockAxisFactor;
        }

        /** @brief Sets the factors that lock the rotation of a body around each world axis.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param rotationTranslationFactor The new factors of the x, y and z axes. */
        VE_INLINE void SetAngularLockAxisFactor(Entity bodyEntity, const glm::vec3 &rotationTranslationFactor) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _angularLockAxisFactors[_entityToComponentIndex.find(bodyEntity)->second] = rotationTranslationFactor;
        }

        /** @brief Returns the joints that are attached to a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @returns A const reference to the list of joint entities. */
        [[nodiscard]] VE_INLINE const std::vector<Entity> &GetJoints(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            return _joints[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Adds a joint to the list of joints that are attached to a body.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param jointEntity The entity of the joint. */
        VE_INLINE void AddJointToBody(Entity bodyEntity, Entity jointEntity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _joints[_entityToComponentIndex.find(bodyEntity)->second].push_back(jointEntity);
        }

        /** @brief Removes a joint from the list of joints that are attached to a body. The last joint of the list takes
         * its place, so the order of the list changes.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param jointEntity The entity of the joint. It must be in the list. */
        VE_INLINE void RemoveJointFromBody(Entity bodyEntity, Entity jointEntity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            std::vector<Entity> &joints = _joints[_entityToComponentIndex.find(bodyEntity)->second];
            auto it = std::find(joints.begin(), joints.end(), jointEntity);

            if (it != joints.end()) {
                *it = joints.back();
                joints.pop_back();
            } else {
                VASSERT(false, "Joint entity not found in body's joint list.");
            }
        }

        /** @brief Adds a contact pair to the list of contact pairs of a body. Each pair stands for a collider that
         * touches one of the body's colliders.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent.
         * @param contactPairIndex The index of the contact pair in the collision system's list of this step. */
        VE_INLINE void AddContactPair(Entity bodyEntity, u32 contactPairIndex) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _contactPairs[_entityToComponentIndex.find(bodyEntity)->second].push_back(contactPairIndex);
        }

        /** @brief Removes all contact pairs of a body. The pairs of the last step must be gone before the next
         * collision detection adds new ones.
         * @param bodyEntity The entity of the body. It must have a RigidBodyComponent. */
        VE_INLINE void RemoveAllContactPairs(Entity bodyEntity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a RigidBodyComponent.");

            _contactPairs[_entityToComponentIndex.find(bodyEntity)->second].clear();
        }

        /** @brief Returns the contact pairs of the body at an index.
         * @param componentIndex The index of the body's component in this store.
         * @returns A const reference to the list of contact pair indices. */
        [[nodiscard]] VE_INLINE const std::vector<u32> &GetContactPairsAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _contactPairs.size(), "componentIndex out of bounds for _contactPairs");

            return _contactPairs[componentIndex];
        }

    protected:
        /** @brief Swaps all parallel data arrays at the two given indices and updates the entity-to-index map accordingly.
         * @param indexA Index of the first component to swap.
         * @param indexB Index of the second component to swap. */
        void swapComponents(size_t indexA, size_t indexB) override;

        /** @brief Removes the last element from every parallel data array. Called after the target component has been swapped to the back. */
        void removeLastComponentAndEntity() override;

    private:
        /** @brief Parallel array of flags indicating whether each body can enter a sleeping state. */
        std::vector<u8> _canSleepFlags;

        /** @brief Parallel array of flags indicating whether each body is currently sleeping. */
        std::vector<u8> _isSleepingFlags;

        /** @brief Parallel array of sleep timers tracking how long each body has been at rest (seconds). */
        std::vector<f32> _sleepTimes;

        /** @brief Parallel array of body types (STATIC, KINEMATIC, or DYNAMIC). */
        std::vector<BodyType> _bodyTypes;

        /** @brief Parallel array of linear velocities in world space (m/s). */
        std::vector<glm::vec3> _linearVelocities;

        /** @brief Parallel array of angular velocities in world space (rad/s). */
        std::vector<glm::vec3> _angularVelocities;

        /** @brief Parallel array of accumulated external forces (N). */
        std::vector<glm::vec3> _externalForces;

        /** @brief Parallel array of accumulated external torques (N·m). */
        std::vector<glm::vec3> _externalTorques;

        /** @brief Parallel array of linear damping coefficients. */
        std::vector<f32> _linearDampings;

        /** @brief Parallel array of angular damping coefficients. */
        std::vector<f32> _angularDampings;

        /** @brief Parallel array of body masses (kg). */
        std::vector<f32> _masses;

        /** @brief Parallel array of inverse masses (1/kg), zero for immovable bodies. */
        std::vector<f32> _inverseMasses;

        /** @brief Parallel array of local-space inertia tensors stored as diagonal vectors (kg·m²). */
        std::vector<glm::vec3> _localInertiaTensors;

        /** @brief Parallel array of inverse local-space inertia tensors stored as diagonal vectors (1/(kg·m²)). */
        std::vector<glm::vec3> _inverseLocalInertiaTensors;

        /** @brief Parallel array of inverse world-space inertia tensors as 3x3 matrices (1/(kg·m²)). */
        std::vector<glm::mat3> _inverseWorldInertiaTensors;

        /** @brief Parallel array of constraint-solver-modified linear velocities (m/s). */
        std::vector<glm::vec3> _constrainedLinearVelocities;

        /** @brief Parallel array of constraint-solver-modified angular velocities (rad/s). */
        std::vector<glm::vec3> _constrainedAngularVelocities;

        /** @brief Parallel array of split linear velocities for positional correction (m/s). */
        std::vector<glm::vec3> _splitLinearVelocities;

        /** @brief Parallel array of split angular velocities for positional correction (rad/s). */
        std::vector<glm::vec3> _splitAngularVelocities;

        /** @brief Parallel array of constraint-solver-modified positions. */
        std::vector<glm::vec3> _constrainedPositions;

        /** @brief Parallel array of constraint-solver-modified orientation quaternions. */
        std::vector<glm::quat> _constrainedOrientations;

        /** @brief Parallel array of centers of mass in local (body) space. */
        std::vector<glm::vec3> _localCenterOfMasses;

        /** @brief Parallel array of centers of mass in world space. */
        std::vector<glm::vec3> _worldCenterOfMasses;

        /** @brief Parallel array of flags indicating whether gravity is enabled for each body. */
        std::vector<u8> _gravityEnabledFlags;

        /** @brief Parallel array of flags indicating whether each body has been assigned to a simulation island. */
        std::vector<u8> _isInIslandFlags;

        /** @brief Parallel array of joint entity lists, one per body. */
        std::vector<std::vector<Entity>> _joints;

        // TODO: See if we can store std::vector<size_t> instead.
        /** @brief Parallel array of contact pair index lists, one per body. */
        std::vector<std::vector<u32>> _contactPairs;

        /** @brief Parallel array of linear axis locking factors (1 = free, 0 = locked). */
        std::vector<glm::vec3> _linearLockAxisFactors;

        /** @brief Parallel array of angular axis locking factors (1 = free, 0 = locked). */
        std::vector<glm::vec3> _angularLockAxisFactors;
    };

} // namespace Vulkyrie
