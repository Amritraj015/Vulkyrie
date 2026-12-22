module vulkyrie.physics.systems.constraint_solver_system;

import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.physics.components.ball_and_socket_joint_component_store;
import vulkyrie.physics.components.fixed_joint_component_store;
import vulkyrie.physics.components.hinge_joint_component_store;
import vulkyrie.physics.components.joint_component_store;
import vulkyrie.physics.components.rigid_body_component_store;
import vulkyrie.physics.components.slider_joint_component_store;
import vulkyrie.physics.components.transform_component_store;

namespace Vulkyrie {

    ConstraintSolverSystem::ConstraintSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                                   TransformComponentStore &transformStore,
                                                   JointComponentStore &jointStore,
                                                   BallAndSocketJointComponentStore &ballAndSocketJointStore,
                                                   FixedJointComponentStore &fixedJointStore,
                                                   HingeJointComponentStore &hingeJointStore,
                                                   SliderJointComponentStore &sliderJointStore,
                                                   bool &enableWarmStartup)
        : _ballAndSocketJointSolverSystem(rigidBodyStore, transformStore, jointStore, ballAndSocketJointStore, enableWarmStartup)
        , _fixedJointSolverSystem(rigidBodyStore, transformStore, jointStore, fixedJointStore, enableWarmStartup)
        , _hingeJointSolverSystem(rigidBodyStore, transformStore, jointStore, hingeJointStore, enableWarmStartup)
        , _sliderJointSolverSystem(rigidBodyStore, transformStore, jointStore, sliderJointStore, enableWarmStartup)
        , _enableWarmStartup(enableWarmStartup) {
    }

    void ConstraintSolverSystem::Initialize(Timestep timestep) {
        const f32 biasFactor = BETA / timestep.GetSeconds();
        _ballAndSocketJointSolverSystem.InitializeBeforeSolving(biasFactor);
        _fixedJointSolverSystem.InitializeBeforeSolving(biasFactor);
        _hingeJointSolverSystem.InitializeBeforeSolving(biasFactor);
        _sliderJointSolverSystem.InitializeBeforeSolving(biasFactor);

        if (_enableWarmStartup) {
            _ballAndSocketJointSolverSystem.WarmStart();
            _fixedJointSolverSystem.WarmStart();
            _hingeJointSolverSystem.WarmStart();
            _sliderJointSolverSystem.WarmStart();
        }
    }

    void ConstraintSolverSystem::SolveVelocityConstraints(Timestep timestep) {
        _ballAndSocketJointSolverSystem.SolveVelocityConstraint();
        _fixedJointSolverSystem.SolveVelocityConstraint();
        _hingeJointSolverSystem.SolveVelocityConstraint(timestep);
        _sliderJointSolverSystem.SolveVelocityConstraint(timestep);
    }

    void ConstraintSolverSystem::SolvePositionConstraints() {
        _ballAndSocketJointSolverSystem.SolvePositionConstraint();
        _fixedJointSolverSystem.SolvePositionConstraint();
        _hingeJointSolverSystem.SolvePositionConstraint();
        _sliderJointSolverSystem.SolvePositionConstraint();
    }

} // namespace Vulkyrie
