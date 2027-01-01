module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import std;
import glm;
import vulkyrie.core.constants;
import vulkyrie.core.logger;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_world_settings;
import vulkyrie.physics.types.body_type;
import vulkyrie.physics.types.collision_callback;
import vulkyrie.physics.types.contact_pair;
import vulkyrie.physics.types.joint_types;
import vulkyrie.physics.types.overlap_callback;

namespace Vulkyrie {

    PhysicsWorld::PhysicsWorld(const PhysicsWorldSettings &settings)
        : _settings(settings)
        , _entityManager()
        , _bodyStore()
        , _rigidBodyStore()
        , _colliderStore()
        , _transformStore()
        , _jointStore()
        , _triangleHalfEdgeMesh(CreateTriangleHalfEdgeMesh())
        , _collisionSystem(_bodyStore, _rigidBodyStore, _colliderStore, _transformStore, _settings, _triangleHalfEdgeMesh)
        , _constraintSolverSystem(
              _rigidBodyStore, _transformStore, _jointStore, _basJointStore, _fixedJointStore, _hingeJointStore, _sliderJointStore, _enableWarmStartup)
        , _dynamicsSystem(_colliderStore, _rigidBodyStore, _transformStore, _gravityEnabled, _settings.Gravity)
        , _contactSolverSystem(_bodyStore, _rigidBodyStore, _colliderStore, _islands, _settings.RestitutionVelocityThreshold)
        , _eventListener(nullptr)
        , _sleepLinearVelocitySquared(_settings.DefaultSleepLinearVelocity * _settings.DefaultSleepLinearVelocity)
        , _sleepAngularVelocitySquared(_settings.DefaultSleepAngularVelocity * _settings.DefaultSleepAngularVelocity)
        , _gravityEnabled(true)
        , _enableWarmStartup(true) {
        // _dynamicsSystem and the solver systems store references to _gravityEnabled and _enableWarmStartup, although
        // these flags are initialized after them. This is safe, because the systems only read the flags during
        // Update().
    }

    PhysicsWorld::~PhysicsWorld() {
        // Destroy all joints that are left. DestroyJoint() removes the joint from the store and moves another joint to
        // its place, so always destroy the first one until the store is empty.
        while (_jointStore.GetTotalComponentCount() > 0) {
            DestroyJoint(GetJoint(_jointStore.GetEntityAtIndex(0)));
        }

        // Destroy all rigid bodies that are left. DestroyRigidBody() erases the body from _rigidBodies, so start at the
        // end, which keeps the lower indices valid.
        size_t index = _rigidBodies.size();

        while (index != 0) {
            index--;
            DestroyRigidBody(*_rigidBodies[index]);
        }

        // All stores must be empty now.
        VASSERT(_jointStore.GetTotalComponentCount() == 0, "Joint Component Store must be empty.");
        VASSERT(_rigidBodies.size() == 0, "_rigidBodies size should be 0.");
        VASSERT(_bodyStore.GetTotalComponentCount() == 0, "Body Component Store must be empty.");
        VASSERT(_transformStore.GetTotalComponentCount() == 0, "Transform Component Store must be empty.");
        VASSERT(_colliderStore.GetTotalComponentCount() == 0, "Collider Component Store must be empty.");
    }

    void PhysicsWorld::Update(Timestep timestep) {
        VE_MEMORY_SCOPE(MemoryTag::Physics);

        // Run broad-phase and narrow-phase collision detection to find the potential contact pairs.
        _collisionSystem.ComputeCollisions();

        // Group the awake bodies connected by contacts or joints into islands.
        createIslands();

        // Turn the potential contacts detected above into the actual narrow-phase contacts.
        _collisionSystem.CreateContacts();

        // Report the contacts and triggers to the user through the event listener.
        _collisionSystem.ReportContactsAndTriggers(_eventListener);

        // Recompute the world-space inverse inertia tensors from each body's current orientation.
        updateBodiesInverseWorldInertiaTensors();

        // Enable or disable each joint depending on whether its bodies are awake.
        enableDisableJoints();

        // Integrate the velocities from the external forces and torques (e.g. gravity).
        _dynamicsSystem.IntegrateVelocities(timestep);

        // Solve the velocity constraints of the contacts and the joints.
        solveContactsAndConstraints(timestep);

        // Integrate the positions and orientations of the bodies from their solved velocities.
        _dynamicsSystem.IntegratePositions(timestep, _contactSolverSystem.IsSplitImpulseActive());

        // Solve the position error correction of the constraints.
        solvePositionCorrection();

        // Commit the newly computed positions and velocities as the bodies' current state.
        _dynamicsSystem.UpdateStates();

        // Update the broad-phase AABBs of the colliders to reflect the new body positions.
        _collisionSystem.UpdateColliders();

        // Put bodies that have been at rest long enough to sleep.
        if (_settings.EnableSleeping) {
            updateSleepingBodies(timestep);
        }

        // Clear the external forces and torques accumulated during this step.
        _dynamicsSystem.ResetForcesAndTorques();

        // Reset the per-frame island and contact-pair ordering data.
        _islands.Clear();

        _processContactPairsOrderIslands.clear();
    }

    void PhysicsWorld::TestOverlap(Body &bodyOne, Body &bodyTwo) {
        _collisionSystem.TestOverlap(bodyOne.GetEntity(), bodyTwo.GetEntity());
    }

    void PhysicsWorld::TestOverlap(Body &body, OverlapCallback &callback) {
        _collisionSystem.TestOverlap(body.GetEntity(), callback);
    }

    void PhysicsWorld::TestCollision(Body &bodyOne, Body &bodyTwo, CollisionCallback &callback) {
        _collisionSystem.TestCollision(bodyOne.GetEntity(), bodyTwo.GetEntity(), callback);
    }

    void PhysicsWorld::TestCollision(Body &body, CollisionCallback &callback) {
        _collisionSystem.TestCollision(body.GetEntity(), callback);
    }

    RigidBody &PhysicsWorld::CreateRigidBody(const TransformComponent &transform) {
        // Create a new entity to represent the body and register its transform component.
        Entity entity = _entityManager.CreateEntity();

        _transformStore.AddComponent(entity, transform, true);

        // Allocate the runtime rigid body object bound to that entity.
        auto *rigidBody = new RigidBody(entity, *this);

        VASSERT(nullptr != rigidBody, "Could not create RigidBody.");

        _rigidBodyMap.Set(entity, *rigidBody);

        _bodyStore.AddComponent(entity, true);

        // Register the rigid body component. New bodies default to dynamic; the store initializes the
        // mass and inverse mass to one, so no explicit inverse-mass computation is required here.
        RigidBodyComponent rigidBodyComponent(BodyType::Dynamic, transform.Position);
        _rigidBodyStore.AddComponent(entity, rigidBodyComponent, true);

        // Track the body in the world's list of rigid bodies and return it to the caller.
        _rigidBodies.push_back(rigidBody);

        return *rigidBody;
    }

    void PhysicsWorld::SetSleepingEnabled(bool enabled) {
        VTRACE("PhysicsWorld: {} - Updating SleepingEnabled from {} to {}.", GetWorldName(), _settings.EnableSleeping, enabled);

        _settings.EnableSleeping = enabled;

        // Without the sleeping technique, nothing would wake up a body that is asleep now, so wake up all of them.
        if (!_settings.EnableSleeping) {
            for (auto *rigidBody : _rigidBodies) {
                rigidBody->SetIsSleeping(false);
            }
        }
    }

    void PhysicsWorld::DestroyRigidBody(RigidBody &body) {
        // Remove all the colliders of the body from the collision system first.
        body.RemoveAllColliders();

        const Entity entity = body.GetEntity();

        // Destroy every joint of this body. jointEntities refers to the list in the store, and DestroyJoint() removes
        // the joint from that list. Always destroy the first joint until the list is empty.
        const std::vector<Entity> &jointEntities = _rigidBodyStore.GetJoints(entity);

        while (jointEntities.size() > 0) {
            DestroyJoint(GetJoint(jointEntities[0]));
        }

        // Destroy the corresponding entity and all of its components.
        _bodyStore.RemoveComponent(entity);
        _rigidBodyStore.RemoveComponent(entity);
        _transformStore.RemoveComponent(entity);
        _rigidBodyMap.Remove(entity);
        _entityManager.DestroyEntity(entity);

        // Remove the body from the world's list of rigid bodies and free the runtime object.
        std::erase(_rigidBodies, &body);

        delete &body;
    }

    Joint &PhysicsWorld::CreateJoint(const JointData &jointInfo) {
        // Create an entity for the joint. The joint is only enabled if both of its bodies are enabled, which means that
        // they are active and awake.
        const Entity entity = _entityManager.CreateEntity();
        const bool jointEnabled =
            _rigidBodyStore.EntityEnabled(jointInfo.BodyOne->GetEntity()) && _rigidBodyStore.EntityEnabled(jointInfo.BodyTwo->GetEntity());
        Joint *newJoint = nullptr;

        // Allocate the type-specific joint component and its runtime joint object.
        switch (jointInfo.Type) {
            case JointType::BallAndSocket: {
                BallAndSocketJointComponent ballAndSocketJointComponent(false, std::numbers::pi_v<f32>);
                _basJointStore.AddComponent(entity, ballAndSocketJointComponent, jointEnabled);

                const auto &data = static_cast<const BallAndSocketJointData &>(jointInfo);
                newJoint = new BallAndSocketJoint(entity, *this, data);

                break;
            }

            case JointType::Slider: {
                const auto &data = static_cast<const SliderJointData &>(jointInfo);

                SliderJointComponent sliderJointComponent(
                    data.LimitEnabled, data.MotorEnabled, data.MinTranslationLimit, data.MaxTranslationLimit, data.MotorSpeed, data.MaxMotorForce);
                _sliderJointStore.AddComponent(entity, sliderJointComponent, jointEnabled);

                newJoint = new SliderJoint(entity, *this, data);

                break;
            }

            case JointType::Hinge: {
                const auto &data = static_cast<const HingeJointData &>(jointInfo);

                HingeJointComponent hingeJointComponent(
                    data.LimitEnabled, data.MotorEnabled, data.MinAngleLimit, data.MaxAngleLimit, data.MotorSpeed, data.MaxMotorTorque);
                _hingeJointStore.AddComponent(entity, hingeJointComponent, jointEnabled);

                newJoint = new HingeJoint(entity, *this, data);

                break;
            }

            case JointType::Fixed: {
                _fixedJointStore.AddComponent(entity, jointEnabled);

                const auto &data = static_cast<const FixedJointData &>(jointInfo);
                newJoint = new FixedJoint(entity, *this, data);

                break;
            }
        }

        // Register the generic joint component that links the joint entity to its two bodies.
        JointComponent jointComponent(
            jointInfo.BodyOne->GetEntity(), jointInfo.BodyTwo->GetEntity(), jointInfo.Type, jointInfo.PositionCorrectionTechnique, jointInfo.CollisionEnabled);

        _jointStore.AddComponent(entity, jointComponent, jointEnabled);
        _jointMap.Set(entity, *newJoint);

        // If collision between the two constrained bodies is disabled, register them as a non-collidable
        // pair so the collision system skips generating contacts between them.
        if (!jointInfo.CollisionEnabled) {
            _collisionSystem.AddNonCollidablePair(jointInfo.BodyOne->GetEntity(), jointInfo.BodyTwo->GetEntity());
        }

        VTRACE("Physics World: {}, New joint type {} created with ID: {}",
               _settings.Name,
               static_cast<i32>(newJoint->GetJointType()),
               newJoint->GetEntity().GetID());

        // Add the joint to the joint list of each of the two bodies it constrains.
        addJointToBodies(jointInfo.BodyOne->GetEntity(), jointInfo.BodyTwo->GetEntity(), entity);

        return *newJoint;
    }

    void PhysicsWorld::DestroyJoint(const Joint &joint) {
        RigidBody *bodyOne = joint.GetBodyOne();
        RigidBody *bodyTwo = joint.GetBodyTwo();

        const Entity bodyOneEntity = bodyOne->GetEntity();
        const Entity bodyTwoEntity = bodyTwo->GetEntity();
        const Entity jointEntity = joint.GetEntity();

        // If the two bodies can't collide with each other because of this joint, allow it again.
        if (!joint.CollisionEnabled()) {

            _collisionSystem.RemoveNonCollidablePair(bodyOneEntity, bodyTwoEntity);
        }

        // Wake up the two bodies of the joint
        bodyOne->SetIsSleeping(false);
        bodyTwo->SetIsSleeping(false);

        // Remove the joint from the joint lists of both bodies.
        _rigidBodyStore.RemoveJointFromBody(bodyOneEntity, joint.GetEntity());
        _rigidBodyStore.RemoveJointFromBody(bodyTwoEntity, joint.GetEntity());

        // Destroy the corresponding entity and its components
        _jointStore.RemoveComponent(jointEntity);

        if (_basJointStore.HasComponent(jointEntity)) {
            _basJointStore.RemoveComponent(jointEntity);
        }

        if (_fixedJointStore.HasComponent(jointEntity)) {
            _fixedJointStore.RemoveComponent(jointEntity);
        }

        if (_hingeJointStore.HasComponent(jointEntity)) {
            _hingeJointStore.RemoveComponent(jointEntity);
        }

        if (_sliderJointStore.HasComponent(jointEntity)) {
            _sliderJointStore.RemoveComponent(jointEntity);
        }

        _jointMap.Remove(jointEntity);
        _entityManager.DestroyEntity(jointEntity);

        // Call the destructor of the joint
        delete &joint;
    }

    void PhysicsWorld::SetActiveStatusForBody(Entity entity, bool active) {
        const bool isCurrentlyActive = !_bodyStore.EntityDisabled(entity);

        // Nothing to do if the body is already in this state.
        if (active == isCurrentlyActive) {
            return;
        }

        // Change the state in all stores that have a component of the body.
        _bodyStore.SetActiveStatus(entity, active);
        _transformStore.SetActiveStatus(entity, active);
        _rigidBodyStore.SetActiveStatus(entity, active);

        // Change the state of the colliders of the body as well.
        const std::vector<Entity> &colliderEntities = _bodyStore.GetColliders(entity);

        for (const Entity colliderEntity : colliderEntities) {
            _colliderStore.SetActiveStatus(colliderEntity, active);
        }
    }

    void PhysicsWorld::setJointStatus(Entity jointEntity, bool enabled) {
        // Nothing to do if the joint is already in this state.
        const bool isCurrentlyEnabled = !_jointStore.EntityDisabled(jointEntity);

        if (enabled == isCurrentlyEnabled) {
            return;
        }

        // Change the state in the store for all joints and in the store for this type of joint.
        _jointStore.SetActiveStatus(jointEntity, enabled);

        if (_basJointStore.HasComponent(jointEntity)) {
            _basJointStore.SetActiveStatus(jointEntity, enabled);
        }

        if (_fixedJointStore.HasComponent(jointEntity)) {
            _fixedJointStore.SetActiveStatus(jointEntity, enabled);
        }

        if (_hingeJointStore.HasComponent(jointEntity)) {
            _hingeJointStore.SetActiveStatus(jointEntity, enabled);
        }

        if (_sliderJointStore.HasComponent(jointEntity)) {
            _sliderJointStore.SetActiveStatus(jointEntity, enabled);
        }
    }

    void PhysicsWorld::enableDisableJoints() {
        const size_t totalComponents = _jointStore.GetTotalComponentCount();

        // Copy the entities of all joints first. setJointStatus() moves components to another index, so a loop over the
        // store itself could skip some of them.
        std::vector<Entity> jointsEntities;
        jointsEntities.reserve(totalComponents);

        for (size_t i = 0; i < totalComponents; i++) {
            jointsEntities.push_back(_jointStore.GetEntityAtIndex(i));
        }

        // A joint is enabled if at least one of its two bodies is enabled. Bodies that are asleep or inactive are
        // disabled.
        for (size_t i = 0; i < totalComponents; i++) {
            const size_t jointEntityIndex = _jointStore.GetEntityIndex(jointsEntities[i]);
            const Entity bodyOne = _jointStore.GetBodyOneEntityAtIndex(jointEntityIndex);
            const Entity bodyTwo = _jointStore.GetBodyTwoEntityAtIndex(jointEntityIndex);

            setJointStatus(jointsEntities[i], _bodyStore.EntityEnabled(bodyOne) || _bodyStore.EntityEnabled(bodyTwo));
        }
    }

    void PhysicsWorld::solveContactsAndConstraints(Timestep timestep) {
        // Initialize the contact solver system.
        _contactSolverSystem.Initialize(_collisionSystem.GetCurrentContactManifolds(), _collisionSystem.GetCurrentContactPoints());

        // Initialize the constraint solver system.
        _constraintSolverSystem.Initialize(timestep);

        for (u16 i = 0; i < _settings.VelocitySolverIterations; i++) {
            // Solve the velocity constraints.
            _constraintSolverSystem.SolveVelocityConstraints(timestep);

            // Solve for contacts.
            _contactSolverSystem.Solve(timestep);
        }

        // Store impulses.
        _contactSolverSystem.StoreImpulses();

        // Reset the contact solver system.
        _contactSolverSystem.Reset();
    }

    void PhysicsWorld::solvePositionCorrection() {
        // Solve position constraints.
        for (u16 i = 0; i < _settings.PositionSolverIterations; ++i) {
            _constraintSolverSystem.SolvePositionConstraints();
        }
    }

    void PhysicsWorld::createIslands() {
        VASSERT(_processContactPairsOrderIslands.size() == 0, "_processContactPairsOrderIslands size must be 0.");

        const size_t totalRigidBodies = _rigidBodyStore.GetTotalComponentCount();
        for (size_t i = 0; i < totalRigidBodies; ++i) {
            _rigidBodyStore.SetInIslandAtIndex(i, false);
        }

        const size_t nbJointsComponents = _jointStore.GetTotalComponentCount();
        for (size_t i = 0; i < nbJointsComponents; i++) {
            _jointStore.SetJointInIslandFlagsAtIndex(i, false);
        }

        _islands.ReserveMemory();

        std::vector<Entity> bodyEntitiesToVisit;
        bodyEntitiesToVisit.reserve(_islands.GetMaxBodiesInIslandInLastFrame());

        std::vector<Entity> staticBodiesAddedToIsland;
        staticBodiesAddedToIsland.reserve(16);

        size_t totalManifolds = 0;

        for (size_t b = 0; b < _rigidBodyStore.GetActiveComponentCount(); ++b) {
            if (_rigidBodyStore.IsInIslandAtIndex(b)) {
                continue;
            }

            if (BodyType::Static == _rigidBodyStore.GetBodyTypeAtIndex(b)) {
                continue;
            }

            bodyEntitiesToVisit.clear();

            _rigidBodyStore.SetInIslandAtIndex(b, true);
            bodyEntitiesToVisit.push_back(_rigidBodyStore.GetEntityAtIndex(b));

            const size_t islandIndex = _islands.AddIsland(totalManifolds);

            while (bodyEntitiesToVisit.size() > 0) {
                const Entity bodyToVisitEntity = bodyEntitiesToVisit.back();
                bodyEntitiesToVisit.pop_back();

                _islands.AddBodyToIsland(bodyToVisitEntity);

                RigidBody &rigidBodyToVisit = GetRigidBody(bodyToVisitEntity);

                rigidBodyToVisit.SetIsSleeping(false);

                const size_t bodyToVisitIndex = _rigidBodyStore.GetEntityIndex(bodyToVisitEntity);

                if (BodyType::Static == _rigidBodyStore.GetBodyTypeAtIndex(bodyToVisitIndex)) {
                    staticBodiesAddedToIsland.push_back(bodyToVisitEntity);

                    continue;
                }

                for (const u32 contactPairIndex : _rigidBodyStore.GetContactPairsAtIndex(bodyToVisitIndex)) {
                    ContactPair &pair = _collisionSystem.GetCurrentContactPairAtIndex(contactPairIndex);

                    if (pair.IsAlreadyInIsland) {
                        continue;
                    }

                    pair.IsAlreadyInIsland = true;

                    const bool isCollider1SimulationCollider = _colliderStore.IsSimulationCollider(pair.ColliderOneEntity);
                    const bool isCollider2SimulationCollider = _colliderStore.IsSimulationCollider(pair.ColliderTwoEntity);

                    if (!isCollider1SimulationCollider || !isCollider2SimulationCollider) {
                        continue;
                    }

                    const Entity otherBodyEntity = pair.BodyOneEntity == bodyToVisitEntity ? pair.BodyTwoEntity : pair.BodyOneEntity;

                    VASSERT(_colliderStore.IsSimulationCollider(pair.ColliderOneEntity), "Collider entity 1 must be a simulation collider.");
                    VASSERT(_colliderStore.IsSimulationCollider(pair.ColliderTwoEntity), "Collider entity 2 must be a simulation collider.");
                    VASSERT(!_colliderStore.IsTrigger(pair.ColliderOneEntity), "Collider entity 1 must not be a trigger.");
                    VASSERT(!_colliderStore.IsTrigger(pair.ColliderTwoEntity), "Collider entity 2 must not be a trigger.");

                    const size_t otherBodyIndex = _rigidBodyStore.GetEntityIndex(otherBodyEntity);

                    if (_bodyStore.HasSimulationColliders(otherBodyEntity)) {
                        _processContactPairsOrderIslands.push_back(contactPairIndex);

                        VASSERT(pair.PotentialContactManifoldsCount > 0, "Total potential manifold count must be greater than 0.");

                        totalManifolds += pair.PotentialContactManifoldsCount;

                        _islands.TotalContactManifolds[islandIndex] += pair.PotentialContactManifoldsCount;

                        if (_rigidBodyStore.IsInIslandAtIndex(otherBodyIndex)) {
                            continue;
                        }

                        bodyEntitiesToVisit.push_back(otherBodyEntity);

                        _rigidBodyStore.SetInIslandAtIndex(otherBodyIndex, true);
                    }
                }

                // For each joint in which the current body is involved
                const std::vector<Entity> &joints = _rigidBodyStore.GetJoints(rigidBodyToVisit.GetEntity());

                for (size_t i = 0; i < joints.size(); i++) {

                    const size_t jointComponentIndex = _jointStore.GetEntityIndex(joints[i]);

                    // Check if the current joint has already been added into an island
                    if (_jointStore.IsEntityInIslandAtIndex(jointComponentIndex)) {
                        continue;
                    }

                    // Add the joint into the island
                    _jointStore.SetJointInIslandFlagsAtIndex(jointComponentIndex, true);

                    const Entity body1Entity = _jointStore.GetBodyOneEntityAtIndex(jointComponentIndex);
                    const Entity body2Entity = _jointStore.GetBodyTwoEntityAtIndex(jointComponentIndex);
                    const Entity otherBodyEntity = body1Entity == bodyToVisitEntity ? body2Entity : body1Entity;

                    const size_t otherBodyIndex = _rigidBodyStore.GetEntityIndex(otherBodyEntity);

                    // Check if the other body has already been added to the island
                    if (_rigidBodyStore.IsInIslandAtIndex(otherBodyIndex)) {
                        continue;
                    }

                    // Insert the other body into the stack of bodies to visit
                    bodyEntitiesToVisit.push_back(otherBodyEntity);

                    _rigidBodyStore.SetInIslandAtIndex(otherBodyIndex, true);
                }
            }

            for (const Entity entity : staticBodiesAddedToIsland) {
                VASSERT(BodyType::Static == _rigidBodyStore.GetBodyType(entity), "Body type must be static.");

                _rigidBodyStore.SetInIsland(entity, false);
            }

            staticBodiesAddedToIsland.clear();
        }

        const std::vector<ContactPair> *contactPairs = _collisionSystem.GetCurrentContactPairs();

        if (nullptr != contactPairs) {
            for (const ContactPair &pair : *contactPairs) {
                _rigidBodyStore.RemoveAllContactPairs(pair.BodyOneEntity);
                _rigidBodyStore.RemoveAllContactPairs(pair.BodyTwoEntity);
            }
        }
    }

    void PhysicsWorld::updateSleepingBodies(Timestep timeStep) {
        // An island can only fall asleep as a whole. Find the body of each island that has been at rest for the
        // shortest time.
        for (size_t i = 0; i < _islands.GetTotalIslands(); ++i) {
            f32 minSleepTime = VE_K_DECIMAL_MAX;

            // Static bodies don't count, because they never sleep.
            for (size_t b = 0; b < _islands.TotalBodiesInIsland[i]; ++b) {
                const Entity bodyEntity = _islands.BodyEntities[_islands.StartingBodyIndexForIsland[i] + b];
                const size_t bodyIndex = _rigidBodyStore.GetEntityIndex(bodyEntity);

                if (_rigidBodyStore.GetBodyTypeAtIndex(bodyIndex) == BodyType::Static) continue;

                const f32 linearVelocitySquared = glm::length2(_rigidBodyStore.GetLinearVelocityAtIndex(bodyIndex));
                const f32 angularVelocitySquared = glm::length2(_rigidBodyStore.GetAngularVelocityAtIndex(bodyIndex));
                const bool isAllowedToSleep = _rigidBodyStore.CanSleepAtIndex(bodyIndex);

                // The body moves too fast or isn't allowed to sleep. Reset its sleep time, which also keeps the whole
                // island awake.
                if (linearVelocitySquared > _sleepLinearVelocitySquared || angularVelocitySquared > _sleepAngularVelocitySquared || !isAllowedToSleep) {
                    _rigidBodyStore.SetSleepTimeAtIndex(bodyIndex, f32(0.0));
                    minSleepTime = f32(0.0);
                } else {
                    // The body is at rest, so add the duration of this step to its sleep time.
                    const f32 newSleepTime = _rigidBodyStore.GetSleepTimeAtIndex(bodyIndex) + timeStep.GetSeconds();
                    _rigidBodyStore.SetSleepTimeAtIndex(bodyIndex, newSleepTime);

                    if (newSleepTime < minSleepTime) {
                        minSleepTime = newSleepTime;
                    }
                }
            }

            // Put the whole island to sleep if all of its bodies have been at rest for long enough.
            if (minSleepTime >= _settings.TimeToSleep) {
                for (size_t b = 0; b < _islands.TotalBodiesInIsland[i]; ++b) {
                    const Entity bodyEntity = _islands.BodyEntities[_islands.StartingBodyIndexForIsland[i] + b];
                    RigidBody &body = GetRigidBody(bodyEntity);
                    body.SetIsSleeping(true);
                }
            }
        }
    }

    void PhysicsWorld::addJointToBodies(Entity bodyOne, Entity bodyTwo, Entity joint) {
        // Add the joint to the joint lists of both bodies. createIslands() uses these lists to find the bodies that are
        // connected.
        _rigidBodyStore.AddJointToBody(bodyOne, joint);

        VTRACE("PhysicsWorld: {} - Adding Joint {} to Body {}.", GetWorldName(), joint.GetID(), bodyOne.GetID());

        _rigidBodyStore.AddJointToBody(bodyTwo, joint);

        VTRACE("PhysicsWorld: {} - Adding Joint {} to Body {}.", GetWorldName(), joint.GetID(), bodyTwo.GetID());
    }

    void PhysicsWorld::updateBodiesInverseWorldInertiaTensors() {
        // Compute the inverse inertia tensor in world space for every active body. It depends on the orientation, so it
        // has to be computed again in every step.
        for (size_t i = 0; i < _rigidBodyStore.GetActiveComponentCount(); i++) {
            const Entity bodyEntity = _rigidBodyStore.GetEntityAtIndex(i);
            const glm::mat3 orientation = glm::mat3_cast(_transformStore.GetTransform(bodyEntity).Rotation);
            const glm::vec3 &localInertiaTensor = _rigidBodyStore.GetInverseLocalInertiaTensorAtIndex(i);
            glm::mat3 &worldInertiaTensor = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(i);

            // I_world^-1 = R * I_local^-1 * R^T
            ComputeWorldSpaceInertiaTensorInverse(orientation, localInertiaTensor, worldInertiaTensor);
        }
    }

} // namespace Vulkyrie
