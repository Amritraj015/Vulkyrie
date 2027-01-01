module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.components.ball_and_socket_joint_component_store;

import std;
import glm;
import :internal.components.component_store;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;

namespace Vulkyrie {

    /** @brief The data for adding a ball-and-socket joint to the store, which is its optional cone limit. See
     * `BallAndSocketJointComponentStore::AddComponent`. The store copies it, so it can be a temporary object. */
    struct BallAndSocketJointComponent final {
        /** @brief Half-angle (in radians) of the cone that constrains the relative rotation between bodies. Only used when ConeLimitEnabled is true. */
        f32 ConeLimitHalfAngle;

        /** @brief Whether the cone angular limit is active for this joint. */
        bool ConeLimitEnabled;

        /** @brief Constructs a BallAndSocketJointComponent with the specified cone limit parameters.
         * @param coneLimitEnabled Whether the cone angular limit should be active.
         * @param coneLimitHalfAngle Half-angle of the cone limit in radians. */
        BallAndSocketJointComponent(bool coneLimitEnabled, f32 coneLimitHalfAngle)
            : ConeLimitHalfAngle(coneLimitHalfAngle)
            , ConeLimitEnabled(coneLimitEnabled) {
        }
    };

    /** @brief Holds the data that the solver needs for ball-and-socket joints, which hold two bodies together at a
     * point and let them rotate freely.
     *
     * For each joint, these are the anchor points, the inertia tensors of the bodies, the impulse, inverse mass matrix
     * and bias of the translation constraint, and the data of the optional cone limit, which limits the angle between
     * the bodies.
     *
     * Each property has an array of its own, and the data of one joint has the same index in all of them (structure of
     * arrays). The components of the enabled joints come first, in the indices [0, _activeCount). Those of the disabled
     * ones follow in [_activeCount, size). */
    class BallAndSocketJointComponentStore : public ComponentStore {
    public:
        /** @brief Constructs an instance of BallAndSocketJointComponentStore and reserves initial storage for all parallel arrays. */
        BallAndSocketJointComponentStore();

        VE_DELETE_MOVE_AND_COPY(BallAndSocketJointComponentStore);

        /** @brief Destructor for BallAndSocketJointComponentStore. */
        ~BallAndSocketJointComponentStore() override = default;

        /** @brief Adds the data of a ball-and-socket joint.
         * @param jointEntity The entity of the joint. It must not have a component in this store yet.
         * @param component The data to copy into the store.
         * @param active True to add the joint to the enabled part of the store, false to add it to the disabled part.
         */
        void AddComponent(Entity jointEntity, const BallAndSocketJointComponent &component, bool active);

        /** @brief Returns the anchor point on body one expressed in that body's local space for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A const reference to the local-space anchor point on body one. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalSpaceAnchorPointOnBodyOne(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _localSpaceAnchorPointsOnBodyOne[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the anchor point on body one expressed in that body's local space for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A const reference to the local-space anchor point on body one. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalSpaceAnchorPointOnBodyOneAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _localSpaceAnchorPointsOnBodyOne.size(), "componentIndex out of bounds of _localSpaceAnchorPointsOnBodyOne.");
            return _localSpaceAnchorPointsOnBodyOne[componentIndex];
        }

        /** @brief Sets the anchor point on body one in that body's local space for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param localAnchorPointBodyOne The new local-space anchor point on body one. */
        VE_INLINE void SetLocalSpaceAnchorPointOnBodyOne(Entity jointEntity, const glm::vec3 &localAnchorPointBodyOne) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _localSpaceAnchorPointsOnBodyOne[_entityToComponentIndex.find(jointEntity)->second] = localAnchorPointBodyOne;
        }

        /** @brief Sets the anchor point on body one in that body's local space for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param localAnchorPointBodyOne The new local-space anchor point on body one. */
        VE_INLINE void SetLocalSpaceAnchorPointOnBodyOneAtIndex(size_t componentIndex, const glm::vec3 &localAnchorPointBodyOne) {
            VASSERT(componentIndex < _localSpaceAnchorPointsOnBodyOne.size(), "componentIndex out of bounds of _localSpaceAnchorPointsOnBodyOne.");
            _localSpaceAnchorPointsOnBodyOne[componentIndex] = localAnchorPointBodyOne;
        }

        /** @brief Returns the anchor point on body two expressed in that body's local space for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A const reference to the local-space anchor point on body two. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalSpaceAnchorPointOnBodyTwo(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _localSpaceAnchorPointsOnBodyTwo[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the anchor point on body two expressed in that body's local space for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A const reference to the local-space anchor point on body two. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetLocalSpaceAnchorPointOnBodyTwoAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _localSpaceAnchorPointsOnBodyTwo.size(), "componentIndex out of bounds of _localSpaceAnchorPointsOnBodyTwo.");
            return _localSpaceAnchorPointsOnBodyTwo[componentIndex];
        }

        /** @brief Sets the anchor point on body two in that body's local space for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param localAnchorPointBodyTwo The new local-space anchor point on body two. */
        VE_INLINE void SetLocalSpaceAnchorPointOnBodyTwo(Entity jointEntity, const glm::vec3 &localAnchorPointBodyTwo) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _localSpaceAnchorPointsOnBodyTwo[_entityToComponentIndex.find(jointEntity)->second] = localAnchorPointBodyTwo;
        }

        /** @brief Sets the anchor point on body two in that body's local space for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param localAnchorPointBodyTwo The new local-space anchor point on body two. */
        VE_INLINE void SetLocalSpaceAnchorPointOnBodyTwoAtIndex(size_t componentIndex, const glm::vec3 &localAnchorPointBodyTwo) {
            VASSERT(componentIndex < _localSpaceAnchorPointsOnBodyTwo.size(), "componentIndex out of bounds of _localSpaceAnchorPointsOnBodyTwo.");
            _localSpaceAnchorPointsOnBodyTwo[componentIndex] = localAnchorPointBodyTwo;
        }

        /** @brief Returns the world-space vector from body one's center of mass to the joint anchor (r1) for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A const reference to the world-space r1 lever arm. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetR1World(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _r1WorldSpace[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the world-space vector from body one's center of mass to the joint anchor (r1) for the joint
         * at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A const reference to the world-space r1 lever arm. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetR1WorldAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _r1WorldSpace.size(), "componentIndex out of bounds of _r1WorldSpace.");
            return _r1WorldSpace[componentIndex];
        }

        /** @brief Sets the world-space lever arm from body one's center of mass to the joint anchor (r1) for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param r1World The new world-space r1 lever arm. */
        VE_INLINE void SetR1World(Entity jointEntity, const glm::vec3 &r1World) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _r1WorldSpace[_entityToComponentIndex.find(jointEntity)->second] = r1World;
        }

        /** @brief Sets the world-space lever arm from body one's center of mass to the joint anchor (r1) for the joint
         * at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param r1World The new world-space r1 lever arm. */
        VE_INLINE void SetR1WorldAtIndex(size_t componentIndex, const glm::vec3 &r1World) {
            VASSERT(componentIndex < _r1WorldSpace.size(), "componentIndex out of bounds of _r1WorldSpace.");
            _r1WorldSpace[componentIndex] = r1World;
        }

        /** @brief Returns the world-space vector from body two's center of mass to the joint anchor (r2) for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A const reference to the world-space r2 lever arm. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetR2World(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _r2WorldSpace[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the world-space vector from body two's center of mass to the joint anchor (r2) for the joint
         * at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A const reference to the world-space r2 lever arm. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetR2WorldAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _r2WorldSpace.size(), "componentIndex out of bounds of _r2WorldSpace.");
            return _r2WorldSpace[componentIndex];
        }

        /** @brief Sets the world-space lever arm from body two's center of mass to the joint anchor (r2) for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param r2World The new world-space r2 lever arm. */
        VE_INLINE void SetR2World(Entity jointEntity, const glm::vec3 &r2World) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _r2WorldSpace[_entityToComponentIndex.find(jointEntity)->second] = r2World;
        }

        /** @brief Sets the world-space lever arm from body two's center of mass to the joint anchor (r2) for the joint
         * at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param r2World The new world-space r2 lever arm. */
        VE_INLINE void SetR2WorldAtIndex(size_t componentIndex, const glm::vec3 &r2World) {
            VASSERT(componentIndex < _r2WorldSpace.size(), "componentIndex out of bounds of _r2WorldSpace.");
            _r2WorldSpace[componentIndex] = r2World;
        }

        /** @brief Returns the world-space inertia tensor of body one for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A const reference to the world-space inertia tensor of body one. */
        [[nodiscard]] VE_INLINE const glm::mat3 &GetInertiaTensorOfBodyOneInWorldSpace(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _bodyOneInertiaTensorsInWorldSpace[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the world-space inertia tensor of body one for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A const reference to the world-space inertia tensor of body one. */
        [[nodiscard]] VE_INLINE const glm::mat3 &GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _bodyOneInertiaTensorsInWorldSpace.size(), "componentIndex out of bounds of _bodyOneInertiaTensorsInWorldSpace.");
            return _bodyOneInertiaTensorsInWorldSpace[componentIndex];
        }

        /** @brief Sets the world-space inertia tensor of body one for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param i1 The new world-space inertia tensor of body one. */
        VE_INLINE void SetInertiaTensorOfBodyOneInWorldSpace(Entity jointEntity, const glm::mat3 &i1) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _bodyOneInertiaTensorsInWorldSpace[_entityToComponentIndex.find(jointEntity)->second] = i1;
        }

        /** @brief Sets the world-space inertia tensor of body one for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param i1 The new world-space inertia tensor of body one. */
        VE_INLINE void SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(size_t componentIndex, const glm::mat3 &i1) {
            VASSERT(componentIndex < _bodyOneInertiaTensorsInWorldSpace.size(), "componentIndex out of bounds of _bodyOneInertiaTensorsInWorldSpace.");
            _bodyOneInertiaTensorsInWorldSpace[componentIndex] = i1;
        }

        /** @brief Returns the world-space inertia tensor of body two for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A const reference to the world-space inertia tensor of body two. */
        [[nodiscard]] VE_INLINE const glm::mat3 &GetInertiaTensorOfBodyTwoInWorldSpace(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _bodyTwoInertiaTensorsInWorldSpace[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the world-space inertia tensor of body two for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A const reference to the world-space inertia tensor of body two. */
        [[nodiscard]] VE_INLINE const glm::mat3 &GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _bodyTwoInertiaTensorsInWorldSpace.size(), "componentIndex out of bounds of _bodyTwoInertiaTensorsInWorldSpace.");
            return _bodyTwoInertiaTensorsInWorldSpace[componentIndex];
        }

        /** @brief Sets the world-space inertia tensor of body two for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param i1 The new world-space inertia tensor of body two. */
        VE_INLINE void SetInertiaTensorOfBodyTwoInWorldSpace(Entity jointEntity, const glm::mat3 &i1) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _bodyTwoInertiaTensorsInWorldSpace[_entityToComponentIndex.find(jointEntity)->second] = i1;
        }

        /** @brief Sets the world-space inertia tensor of body two for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param i1 The new world-space inertia tensor of body two. */
        VE_INLINE void SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(size_t componentIndex, const glm::mat3 &i1) {
            VASSERT(componentIndex < _bodyTwoInertiaTensorsInWorldSpace.size(), "componentIndex out of bounds of _bodyTwoInertiaTensorsInWorldSpace.");
            _bodyTwoInertiaTensorsInWorldSpace[componentIndex] = i1;
        }

        /** @brief Returns a mutable reference to the position-correction bias vector for a joint. The bias vector
         * encodes the Baumgarte stabilization term applied to the translational constraint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A mutable reference to the bias vector. */
        [[nodiscard]] VE_INLINE glm::vec3 &GetBiasVector(Entity jointEntity) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _biasVectors[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns a mutable reference to the position-correction bias vector for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A mutable reference to the bias vector. */
        [[nodiscard]] VE_INLINE glm::vec3 &GetBiasVectorAtIndex(size_t componentIndex) {
            VASSERT(componentIndex < _biasVectors.size(), "componentIndex out of bounds of _biasVectors.");
            return _biasVectors[componentIndex];
        }

        /** @brief Sets the position-correction bias vector for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param biasVector The new bias vector encoding the Baumgarte stabilization term. */
        VE_INLINE void SetBiasVector(Entity jointEntity, const glm::vec3 &biasVector) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _biasVectors[_entityToComponentIndex.find(jointEntity)->second] = biasVector;
        }

        /** @brief Sets the position-correction bias vector for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param biasVector The new bias vector encoding the Baumgarte stabilization term. */
        VE_INLINE void SetBiasVectorAtIndex(size_t componentIndex, const glm::vec3 &biasVector) {
            VASSERT(componentIndex < _biasVectors.size(), "componentIndex out of bounds of _biasVectors.");
            _biasVectors[componentIndex] = biasVector;
        }

        /** @brief Returns a mutable reference to the effective inverse mass matrix (K) for the translational constraint
         * of a joint. K = J * M^-1 * J^T, where J is the constraint Jacobian.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A mutable reference to the 3x3 inverse mass matrix. */
        [[nodiscard]] VE_INLINE glm::mat3 &GetInverseMassMatrix(Entity jointEntity) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _inverseMassMatrices[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns a mutable reference to the effective inverse mass matrix (K) for the translational constraint
         * for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A mutable reference to the 3x3 inverse mass matrix. */
        [[nodiscard]] VE_INLINE glm::mat3 &GetInverseMassMatrixAtIndex(size_t componentIndex) {
            VASSERT(componentIndex < _inverseMassMatrices.size(), "componentIndex out of bounds of _inverseMassMatrices.");
            return _inverseMassMatrices[componentIndex];
        }

        /** @brief Sets the effective inverse mass matrix (K) for the translational constraint of a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param inverseMassMatrix The new 3x3 inverse mass matrix. */
        VE_INLINE void SetInverseMassMatrix(Entity jointEntity, const glm::mat3 &inverseMassMatrix) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _inverseMassMatrices[_entityToComponentIndex.find(jointEntity)->second] = inverseMassMatrix;
        }

        /** @brief Sets the effective inverse mass matrix (K) for the translational constraint for the joint at an
         * index.
         * @param componentIndex The index of the joint's component in this store.
         * @param inverseMassMatrix The new 3x3 inverse mass matrix. */
        VE_INLINE void SetInverseMassMatrixAtIndex(size_t componentIndex, const glm::mat3 &inverseMassMatrix) {
            VASSERT(componentIndex < _inverseMassMatrices.size(), "componentIndex out of bounds of _inverseMassMatrices.");
            _inverseMassMatrices[componentIndex] = inverseMassMatrix;
        }

        /** @brief Returns a mutable reference to the accumulated translational constraint impulse for a joint. This is
         * the total impulse applied to satisfy the ball-and-socket position constraint in the current frame.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A mutable reference to the 3D impulse vector. */
        [[nodiscard]] VE_INLINE glm::vec3 &GetImpulse(Entity jointEntity) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _impulses[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns a mutable reference to the accumulated translational constraint impulse for the joint at an
         * index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A mutable reference to the 3D impulse vector. */
        [[nodiscard]] VE_INLINE glm::vec3 &GetImpulseAtIndex(size_t componentIndex) {
            VASSERT(componentIndex < _impulses.size(), "componentIndex out of bounds of _impulses.");
            return _impulses[componentIndex];
        }

        /** @brief Sets the accumulated translational constraint impulse for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param impulse The new accumulated 3D impulse vector. */
        VE_INLINE void SetImpulse(Entity jointEntity, const glm::vec3 &impulse) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _impulses[_entityToComponentIndex.find(jointEntity)->second] = impulse;
        }

        /** @brief Sets the accumulated translational constraint impulse for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param impulse The new accumulated 3D impulse vector. */
        VE_INLINE void SetImpulseAtIndex(size_t componentIndex, const glm::vec3 &impulse) {
            VASSERT(componentIndex < _impulses.size(), "componentIndex out of bounds of _impulses.");
            _impulses[componentIndex] = impulse;
        }

        /** @brief Returns whether the cone angular limit is enabled for a joint.
         * @param jointEntity The entity to query. Must have a component.
         * @returns True if the cone limit is active, false otherwise. */
        [[nodiscard]] VE_INLINE bool ConeLimitEnabled(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return static_cast<bool>(_coneLimitEnabledFlags[_entityToComponentIndex.find(jointEntity)->second]);
        }

        /** @brief Returns whether the cone angular limit is enabled for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns True if the cone limit is active, false otherwise. */
        [[nodiscard]] VE_INLINE bool ConeLimitEnabledAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _coneLimitEnabledFlags.size(), "componentIndex out of bounds of _coneLimitEnabledFlags.");
            return static_cast<bool>(_coneLimitEnabledFlags[componentIndex]);
        }

        /** @brief Sets the cone angular limit enabled flag for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param isLimitEnabled True to activate the cone limit, false to disable it. */
        VE_INLINE void SetConeLimitEnabledFlag(Entity jointEntity, bool isLimitEnabled) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _coneLimitEnabledFlags[_entityToComponentIndex.find(jointEntity)->second] = static_cast<u8>(isLimitEnabled);
        }

        /** @brief Sets the cone angular limit enabled flag for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param isLimitEnabled True to activate the cone limit, false to disable it. */
        VE_INLINE void SetConeLimitEnabledFlagAtIndex(size_t componentIndex, bool isLimitEnabled) {
            VASSERT(componentIndex < _coneLimitEnabledFlags.size(), "componentIndex out of bounds of _coneLimitEnabledFlags.");
            _coneLimitEnabledFlags[componentIndex] = static_cast<u8>(isLimitEnabled);
        }

        /** @brief Returns the accumulated scalar impulse applied to enforce the cone limit for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns The scalar impulse value for the cone limit constraint. */
        [[nodiscard]] VE_INLINE f32 GetConeLimitImpulse(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _coneLimitImpulses[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the accumulated scalar impulse applied to enforce the cone limit for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns The scalar impulse value for the cone limit constraint. */
        [[nodiscard]] VE_INLINE f32 GetConeLimitImpulseAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _coneLimitImpulses.size(), "componentIndex out of bounds of _coneLimitImpulses.");
            return _coneLimitImpulses[componentIndex];
        }

        /** @brief Sets the accumulated cone limit impulse for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param impulse The new scalar impulse value for the cone limit constraint. */
        VE_INLINE void SetConeLimitImpulse(Entity jointEntity, f32 impulse) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _coneLimitImpulses[_entityToComponentIndex.find(jointEntity)->second] = impulse;
        }

        /** @brief Sets the accumulated cone limit impulse for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param impulse The new scalar impulse value for the cone limit constraint. */
        VE_INLINE void SetConeLimitImpulseAtIndex(size_t componentIndex, f32 impulse) {
            VASSERT(componentIndex < _coneLimitImpulses.size(), "componentIndex out of bounds of _coneLimitImpulses.");
            _coneLimitImpulses[componentIndex] = impulse;
        }

        /** @brief Returns the half-angle of the cone limit (in radians) for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns The cone limit half-angle in radians. */
        [[nodiscard]] VE_INLINE f32 GetConeLimitHalfAngle(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _coneLimitHalfAngles[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the half-angle of the cone limit (in radians) for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns The cone limit half-angle in radians. */
        [[nodiscard]] VE_INLINE f32 GetConeLimitHalfAngleAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _coneLimitHalfAngles.size(), "componentIndex out of bounds of _coneLimitHalfAngles.");
            return _coneLimitHalfAngles[componentIndex];
        }

        /** @brief Sets the half-angle of the cone limit for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param halfAngle The new cone limit half-angle in radians. */
        VE_INLINE void SetConeLimitHalfAngle(Entity jointEntity, f32 halfAngle) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _coneLimitHalfAngles[_entityToComponentIndex.find(jointEntity)->second] = halfAngle;
        }

        /** @brief Sets the half-angle of the cone limit for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param halfAngle The new cone limit half-angle in radians. */
        VE_INLINE void SetConeLimitHalfAngleAtIndex(size_t componentIndex, f32 halfAngle) {
            VASSERT(componentIndex < _coneLimitHalfAngles.size(), "componentIndex out of bounds of _coneLimitHalfAngles.");
            _coneLimitHalfAngles[componentIndex] = halfAngle;
        }

        /** @brief Returns the effective inverse mass (scalar K) for the cone limit constraint of a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns The scalar inverse mass value for the cone limit constraint. */
        [[nodiscard]] VE_INLINE f32 GetInverseMassMatrixConeLimit(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _inverseMassMatrixConeLimits[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the effective inverse mass (scalar K) for the cone limit constraint for the joint at an
         * index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns The scalar inverse mass value for the cone limit constraint. */
        [[nodiscard]] VE_INLINE f32 GetInverseMassMatrixConeLimitAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _inverseMassMatrixConeLimits.size(), "componentIndex out of bounds of _inverseMassMatrixConeLimits.");
            return _inverseMassMatrixConeLimits[componentIndex];
        }

        /** @brief Sets the effective inverse mass (scalar K) for the cone limit constraint of a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param inverseMassMatrix The new scalar inverse mass value for the cone limit constraint. */
        VE_INLINE void SetInverseMassMatrixConeLimit(Entity jointEntity, f32 inverseMassMatrix) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _inverseMassMatrixConeLimits[_entityToComponentIndex.find(jointEntity)->second] = inverseMassMatrix;
        }

        /** @brief Sets the effective inverse mass (scalar K) for the cone limit constraint for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param inverseMassMatrix The new scalar inverse mass value for the cone limit constraint. */
        VE_INLINE void SetInverseMassMatrixConeLimitAtIndex(size_t componentIndex, f32 inverseMassMatrix) {
            VASSERT(componentIndex < _inverseMassMatrixConeLimits.size(), "componentIndex out of bounds of _inverseMassMatrixConeLimits.");
            _inverseMassMatrixConeLimits[componentIndex] = inverseMassMatrix;
        }

        /** @brief Returns the cross product of the cone limit axes (axis1 x axis2) in world space for a joint. This
         * vector forms the angular Jacobian axis for the cone limit constraint and is recomputed each simulation step.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns A const reference to the world-space cross product (axis1 x axis2) used in the cone limit Jacobian.
         */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetConeLimitAxesCrossProduct(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _coneLimitAxesCrossProducts[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the cross product of the cone limit axes (axis1 x axis2) in world space for the joint at an
         * index. This vector forms the angular Jacobian axis for the cone limit constraint and is recomputed each
         * simulation step.
         * @param componentIndex The index of the joint's component in this store.
         * @returns A const reference to the world-space cross product (axis1 x axis2) used in the cone limit Jacobian.
         */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetConeLimitAxesCrossProductAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _coneLimitAxesCrossProducts.size(), "componentIndex out of bounds of _coneLimitAxesCrossProducts.");
            return _coneLimitAxesCrossProducts[componentIndex];
        }

        /** @brief Sets the cross product of the cone limit axes (axis1 x axis2) in world space for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param crossProduct The new world-space cross product (axis1 x axis2) for the cone limit Jacobian. */
        VE_INLINE void SetConeLimitAxesCrossProduct(Entity jointEntity, const glm::vec3 &crossProduct) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _coneLimitAxesCrossProducts[_entityToComponentIndex.find(jointEntity)->second] = crossProduct;
        }

        /** @brief Sets the cross product of the cone limit axes (axis1 x axis2) in world space for the joint at an
         * index.
         * @param componentIndex The index of the joint's component in this store.
         * @param crossProduct The new world-space cross product (axis1 x axis2) for the cone limit Jacobian. */
        VE_INLINE void SetConeLimitAxesCrossProductAtIndex(size_t componentIndex, const glm::vec3 &crossProduct) {
            VASSERT(componentIndex < _coneLimitAxesCrossProducts.size(), "componentIndex out of bounds of _coneLimitAxesCrossProducts.");
            _coneLimitAxesCrossProducts[componentIndex] = crossProduct;
        }

        /** @brief Returns the Baumgarte position-correction bias scalar for the cone limit constraint of a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @returns The scalar bias value for the cone limit constraint. */
        [[nodiscard]] VE_INLINE f32 GetConeLimitBias(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return _coneLimitBiases[_entityToComponentIndex.find(jointEntity)->second];
        }

        /** @brief Returns the Baumgarte position-correction bias scalar for the cone limit constraint for the joint at
         * an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns The scalar bias value for the cone limit constraint. */
        [[nodiscard]] VE_INLINE f32 GetConeLimitBiasAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _coneLimitBiases.size(), "componentIndex out of bounds of _coneLimitBiases.");
            return _coneLimitBiases[componentIndex];
        }

        /** @brief Sets the Baumgarte position-correction bias scalar for the cone limit constraint of a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param bias The new scalar bias value for the cone limit constraint. */
        VE_INLINE void SetConeLimitBias(Entity jointEntity, f32 bias) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _coneLimitBiases[_entityToComponentIndex.find(jointEntity)->second] = bias;
        }

        /** @brief Sets the Baumgarte position-correction bias scalar for the cone limit constraint for the joint at an
         * index.
         * @param componentIndex The index of the joint's component in this store.
         * @param bias The new scalar bias value for the cone limit constraint. */
        VE_INLINE void SetConeLimitBiasAtIndex(size_t componentIndex, f32 bias) {
            VASSERT(componentIndex < _coneLimitBiases.size(), "componentIndex out of bounds of _coneLimitBiases.");
            _coneLimitBiases[componentIndex] = bias;
        }

        /** @brief Returns whether the cone limit is currently violated for a joint.
         * @param jointEntity The entity to query. Must have a component.
         * @returns True if the cone limit is violated, false otherwise. */
        [[nodiscard]] VE_INLINE bool ConeLimitViolated(Entity jointEntity) const {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            return static_cast<bool>(_coneLimitViolatedFlags[_entityToComponentIndex.find(jointEntity)->second]);
        }

        /** @brief Returns whether the cone limit is currently violated for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @returns True if the cone limit is violated, false otherwise. */
        [[nodiscard]] VE_INLINE bool ConeLimitViolatedAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _coneLimitViolatedFlags.size(), "componentIndex out of bounds of _coneLimitViolatedFlags.");
            return static_cast<bool>(_coneLimitViolatedFlags[componentIndex]);
        }

        /** @brief Sets the cone limit violated flag for a joint.
         * @param jointEntity The entity of the joint. It must have a component in this store.
         * @param isViolated True if the cone limit is currently being violated and enforced, false otherwise. */
        VE_INLINE void SetConeLimitViolatedFlag(Entity jointEntity, bool isViolated) {
            VASSERT(HasComponent(jointEntity), "No joints registered for entity.");
            _coneLimitViolatedFlags[_entityToComponentIndex.find(jointEntity)->second] = static_cast<u8>(isViolated);
        }

        /** @brief Sets the cone limit violated flag for the joint at an index.
         * @param componentIndex The index of the joint's component in this store.
         * @param isViolated True if the cone limit is currently being violated and enforced, false otherwise. */
        VE_INLINE void SetConeLimitViolatedFlagAtIndex(size_t componentIndex, bool isViolated) {
            VASSERT(componentIndex < _coneLimitViolatedFlags.size(), "componentIndex out of bounds of _coneLimitViolatedFlags.");
            _coneLimitViolatedFlags[componentIndex] = static_cast<u8>(isViolated);
        }

    protected:
        /** @brief Swaps all parallel data arrays at the two given indices and updates the entity-to-index map accordingly.
         * @param indexA Index of the first component to swap.
         * @param indexB Index of the second component to swap. */
        void swapComponents(size_t indexA, size_t indexB) override;

        /** @brief Removes the last element from every parallel data array. Called after the target component has been swapped to the back. */
        void removeLastComponentAndEntity() override;

    private:
        /** @brief Anchor points for each joint expressed in body one's local space. Used each frame to recompute the world-space lever arm r1. */
        std::vector<glm::vec3> _localSpaceAnchorPointsOnBodyOne;

        /** @brief Anchor points for each joint expressed in body two's local space. Used each frame to recompute the world-space lever arm r2. */
        std::vector<glm::vec3> _localSpaceAnchorPointsOnBodyTwo;

        /** @brief World-space vectors from body one's center of mass to the joint anchor (r1), recomputed each
         * simulation step. */
        std::vector<glm::vec3> _r1WorldSpace;

        /** @brief World-space vectors from body two's center of mass to the joint anchor (r2), recomputed each
         * simulation step. */
        std::vector<glm::vec3> _r2WorldSpace;

        /** @brief World-space inertia tensors of body one, cached each simulation step for use in the constraint solver. */
        std::vector<glm::mat3> _bodyOneInertiaTensorsInWorldSpace;

        /** @brief World-space inertia tensors of body two, cached each simulation step for use in the constraint solver. */
        std::vector<glm::mat3> _bodyTwoInertiaTensorsInWorldSpace;

        /** @brief Baumgarte position-correction bias vectors for the translational constraint, computed each simulation step. */
        std::vector<glm::vec3> _biasVectors;

        /** @brief Effective inverse mass matrices (K = J * M^-1 * J^T) for the translational constraint, computed each simulation step. */
        std::vector<glm::mat3> _inverseMassMatrices;

        /** @brief Accumulated translational constraint impulses, warm-started across solver iterations within a step. */
        std::vector<glm::vec3> _impulses;

        /** @brief Flags (stored as u8 for dense packing) indicating whether the cone angular limit is active for each joint. */
        std::vector<u8> _coneLimitEnabledFlags;

        /** @brief Accumulated scalar impulses applied to enforce the cone angular limit, one per joint. */
        std::vector<f32> _coneLimitImpulses;

        /** @brief Half-angles (in radians) defining the cone limit for each joint. */
        std::vector<f32> _coneLimitHalfAngles;

        /** @brief Effective scalar inverse masses (K) for the cone limit constraint, computed each simulation step. */
        std::vector<f32> _inverseMassMatrixConeLimits;

        /** @brief Baumgarte position-correction bias scalars for the cone limit constraint, computed each simulation step. */
        std::vector<f32> _coneLimitBiases;

        /** @brief Flags (stored as u8 for dense packing) indicating whether the cone limit was violated and is actively being enforced. */
        std::vector<u8> _coneLimitViolatedFlags;

        /** @brief Cross products of the cone limit axes (axis1 x axis2) in world space, cached each step for use in the cone limit Jacobian. */
        std::vector<glm::vec3> _coneLimitAxesCrossProducts;
    };

} // namespace Vulkyrie
