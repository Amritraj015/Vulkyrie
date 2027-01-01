#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

import std;
import glm;
import vulkyrie;
import tests.physics.support.mixed_scene;

using namespace Vulkyrie;
using Catch::Matchers::WithinAbs;

namespace {

    constexpr f32 STEP = 1.0f / 60.0f;

    TransformComponent at(f32 x, f32 y = 0.0f, f32 z = 0.0f) {
        return { glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(x, y, z) };
    }

    /** @brief Creates a body that nothing moves, with one collider that takes part in the simulation. */
    RigidBody &addFloatingBody(PhysicsWorld &world, CollisionShape &shape, f32 x) {
        RigidBody &body = world.CreateRigidBody(at(x));
        body.SetGravityEnabled(false);
        body.AddCollider(shape, at(0.0f)).SetSimulationCollider(true);

        return body;
    }

    /** @brief One reported contact pair. The order of the two sides isn't fixed, so they are compared through `Involves`. */
    struct ReportedPair final {
        CollisionCallback::ContactPair::EventType Event;
        Entity BodyOne;
        Entity BodyTwo;
        Entity ColliderOne;
        Entity ColliderTwo;

        [[nodiscard]] bool Involves(const RigidBody &first, const RigidBody &second) const {
            const auto matches = [this](const RigidBody &one, const RigidBody &two) {
                return BodyOne == one.GetEntity() && BodyTwo == two.GetEntity() && ColliderOne == one.GetCollider(0).GetEntity() &&
                       ColliderTwo == two.GetCollider(0).GetEntity();
            };

            return matches(first, second) || matches(second, first);
        }
    };

    std::vector<ReportedPair> readPairs(const CollisionCallback::Data &data) {
        std::vector<ReportedPair> pairs;

        for (usize i = 0; i < data.GetContactPairCount(); ++i) {
            const CollisionCallback::ContactPair pair = data.GetContactPair(i);
            pairs.push_back(
                { pair.GetEventType(), pair.GetBodyOneEntity(), pair.GetBodyTwoEntity(), pair.GetColliderOneEntity(), pair.GetColliderTwoEntity() });
        }

        return pairs;
    }

    /** @brief Two bodies on the X axis, joined by a hinge that turns around this axis. The motor of the hinge is on, and
     * it has no limits. The centers of both bodies are on the hinge axis, so the motor only rotates them. Both bodies
     * have an inertia of 1. */
    struct MotorizedHinge final {
        SphereShape Shape{ 0.5f };
        PhysicsWorld World{ PhysicsWorldSettings("test_world") };
        RigidBody &One = addFloatingBody(World, Shape, 0.0f);
        RigidBody &Two = addFloatingBody(World, Shape, 2.0f);
        HingeJoint &Hinge = static_cast<HingeJoint &>(World.CreateJoint(HingeJointData(&One, &Two, glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f))));

        MotorizedHinge(f32 motorSpeed, f32 maxMotorTorque) {
            Hinge.SetMotorSpeed(motorSpeed);
            Hinge.SetMaxMotorTorque(maxMotorTorque);
            Hinge.EnableOrDisableMotor(true);
        }

        void Step(u32 count) {
            for (u32 i = 0; i < count; ++i) {
                World.Update(Timestep(STEP));
            }
        }

        /** @brief Returns how fast body two turns around the hinge axis, as seen from body one. */
        [[nodiscard]] f32 GetSpeed() const {
            return Two.GetAngularVelocity().x - One.GetAngularVelocity().x;
        }
    };

    class RecordingCallback final : public CollisionCallback {
    public:
        std::vector<ReportedPair> Pairs;

        void OnCollision(const Data &data) override {
            Pairs = readPairs(data);
        }
    };

    class RecordingListener final : public EventListener {
    public:
        std::vector<ReportedPair> Pairs;

        void OnCollision(const CollisionCallback::Data &data) override {
            Pairs = readPairs(data);
        }

        void OnTrigger([[maybe_unused]] const OverlapCallback::Data &data) override {
        }
    };

} // namespace

// ===========================================================================================
// Finding objects by entity
// ===========================================================================================

TEST_CASE("PhysicsWorld - Finds rigid bodies by entity after others are destroyed", "[physics][world]") {
    PhysicsWorld world(PhysicsWorldSettings("test_world"));
    RigidBody &first = world.CreateRigidBody(at(0.0f));
    RigidBody &second = world.CreateRigidBody(at(1.0f));
    RigidBody &third = world.CreateRigidBody(at(2.0f));

    world.DestroyRigidBody(second);
    RigidBody &fourth = world.CreateRigidBody(at(3.0f));

    // Sleeping moves a body to the other end of the stores, which must not change what its entity finds.
    first.SetIsSleeping(true);

    REQUIRE(&world.GetRigidBody(first.GetEntity()) == &first);
    REQUIRE(&world.GetRigidBody(third.GetEntity()) == &third);
    REQUIRE(&world.GetRigidBody(fourth.GetEntity()) == &fourth);
    REQUIRE(&std::as_const(world).GetRigidBody(third.GetEntity()) == &third);
}

TEST_CASE("PhysicsWorld - Finds colliders by entity after others are removed", "[physics][world]") {
    SphereShape shape(0.5f);
    PhysicsWorld world(PhysicsWorldSettings("test_world"));
    RigidBody &body = world.CreateRigidBody(at(0.0f));
    Collider &first = body.AddCollider(shape, at(0.0f));
    Collider &second = body.AddCollider(shape, at(1.0f));
    Collider &third = body.AddCollider(shape, at(2.0f));

    body.RemoveCollider(first);

    REQUIRE(body.GetColliderCount() == 2);
    REQUIRE(&world.GetCollider(second.GetEntity()) == &second);
    REQUIRE(&world.GetCollider(third.GetEntity()) == &third);
}

TEST_CASE("PhysicsWorld - Finds joints by entity after others are destroyed", "[physics][world]") {
    PhysicsWorld world(PhysicsWorldSettings("test_world"));
    RigidBody &one = world.CreateRigidBody(at(0.0f));
    RigidBody &two = world.CreateRigidBody(at(1.0f));
    RigidBody &three = world.CreateRigidBody(at(2.0f));

    Joint &ball = world.CreateJoint(BallAndSocketJointData(&one, &two, glm::vec3(0.5f, 0.0f, 0.0f)));
    Joint &fixed = world.CreateJoint(FixedJointData(&two, &three, glm::vec3(1.5f, 0.0f, 0.0f)));

    REQUIRE(&world.GetJoint(ball.GetEntity()) == &ball);
    REQUIRE(ball.GetBodyOne() == &one);
    REQUIRE(ball.GetBodyTwo() == &two);

    // Destroying a body destroys its joints with it.
    world.DestroyRigidBody(one);

    REQUIRE(&world.GetJoint(fixed.GetEntity()) == &fixed);
    REQUIRE(fixed.GetBodyOne() == &two);
    REQUIRE(fixed.GetBodyTwo() == &three);
}

// ===========================================================================================
// Callbacks
// ===========================================================================================

TEST_CASE("PhysicsWorld - TestCollision reports the entities of the colliding pair", "[physics][world]") {
    SphereShape shape(0.5f);
    PhysicsWorld world(PhysicsWorldSettings("test_world"));

    // A lone body first, so the entity of a body and the entity of its collider never line up by accident.
    world.CreateRigidBody(at(100.0f));
    RigidBody &one = addFloatingBody(world, shape, 0.0f);
    RigidBody &two = addFloatingBody(world, shape, 0.75f);
    RigidBody &away = addFloatingBody(world, shape, 10.0f);

    RecordingCallback pairCallback;
    world.TestCollision(one, two, pairCallback);
    REQUIRE(pairCallback.Pairs.size() == 1);
    REQUIRE(pairCallback.Pairs[0].Involves(one, two));

    RecordingCallback bodyCallback;
    world.TestCollision(one, bodyCallback);
    REQUIRE(bodyCallback.Pairs.size() == 1);
    REQUIRE(bodyCallback.Pairs[0].Involves(one, two));

    RecordingCallback awayCallback;
    world.TestCollision(away, awayCallback);
    REQUIRE(awayCallback.Pairs.empty());
}

TEST_CASE("PhysicsWorld - The event listener gets the entities when a contact starts, stays and ends", "[physics][world]") {
    using EventType = CollisionCallback::ContactPair::EventType;

    SphereShape shape(0.5f);
    RecordingListener listener;
    PhysicsWorld world(PhysicsWorldSettings("test_world"));
    world.SetEventListener(&listener);

    world.CreateRigidBody(at(100.0f));
    RigidBody &one = addFloatingBody(world, shape, 0.0f);
    RigidBody &two = addFloatingBody(world, shape, 0.75f);

    world.Update(Timestep(STEP));
    REQUIRE(listener.Pairs.size() == 1);
    REQUIRE(listener.Pairs[0].Event == EventType::ContactStart);
    REQUIRE(listener.Pairs[0].Involves(one, two));

    world.Update(Timestep(STEP));
    REQUIRE(listener.Pairs.size() == 1);
    REQUIRE(listener.Pairs[0].Event == EventType::ContactStay);

    two.SetTransform(at(20.0f));
    world.Update(Timestep(STEP));
    REQUIRE(listener.Pairs.size() == 1);
    REQUIRE(listener.Pairs[0].Event == EventType::ContactExit);
    REQUIRE(listener.Pairs[0].Involves(one, two));
}

// ===========================================================================================
// Stepping
// ===========================================================================================

TEST_CASE("PhysicsWorld - TestOverlap leaves nothing behind for the next step", "[physics][world]") {
    SphereShape shape(0.5f);
    PhysicsWorld world(PhysicsWorldSettings("test_world"));
    RigidBody &one = addFloatingBody(world, shape, 0.0f);
    RigidBody &two = addFloatingBody(world, shape, 0.75f);

    world.TestOverlap(one, two);
    world.Update(Timestep(STEP));

    REQUIRE(world.GetContactPairCount() == 1);
}

TEST_CASE("PhysicsWorld - Picks up a resized shape", "[physics][world]") {
    SphereShape shape(0.5f);
    PhysicsWorld world(PhysicsWorldSettings("test_world"));
    addFloatingBody(world, shape, 0.0f);
    addFloatingBody(world, shape, 3.0f);

    world.Update(Timestep(STEP));
    REQUIRE(world.GetContactPairCount() == 0);

    // The step that sees the new size updates the broad phase at its end, so the pair is found by the one after it.
    shape.SetRadius(2.0f);
    world.Update(Timestep(STEP));
    world.Update(Timestep(STEP));

    REQUIRE(world.GetContactPairCount() == 1);
}

TEST_CASE("PhysicsWorld - A hinge motor reaches its speed and keeps it", "[physics][world][joint]") {
    constexpr f32 MAX_TORQUE = 1000.0f;

    for (const f32 speed : { 2.0f, -2.0f }) {
        INFO("Motor speed " << speed);
        MotorizedHinge scene(speed, MAX_TORQUE);

        // The torque is large enough to reach the speed in one step.
        scene.Step(1);
        REQUIRE_THAT(scene.GetSpeed(), WithinAbs(speed, 1.0e-4));

        scene.Step(20);
        REQUIRE_THAT(scene.GetSpeed(), WithinAbs(speed, 1.0e-4));

        // The bodies have the same inertia, so each of them gets half of the speed.
        REQUIRE_THAT(scene.One.GetAngularVelocity().x, WithinAbs(-0.5f * speed, 1.0e-4));
        REQUIRE_THAT(scene.Two.GetAngularVelocity().x, WithinAbs(0.5f * speed, 1.0e-4));

        // GetAngle() measures the same rotation as the motor, so the angle has to grow in the direction of the speed.
        REQUIRE(scene.Hinge.GetAngle() * speed > 0.0f);
    }
}

TEST_CASE("PhysicsWorld - The maximum torque limits how fast a hinge motor accelerates", "[physics][world][joint]") {
    constexpr f32 MAX_TORQUE = 3.0f;
    constexpr u32 STEPS = 5;

    for (const f32 speed : { 10.0f, -10.0f }) {
        INFO("Motor speed " << speed);
        MotorizedHinge scene(speed, MAX_TORQUE);
        scene.Step(STEPS);

        // The torque turns both bodies in opposite directions, so the speed between them changes by 2 * torque * time.
        const f32 torque = std::copysign(MAX_TORQUE, speed);
        REQUIRE_THAT(scene.GetSpeed(), WithinAbs(2.0f * torque * STEP * static_cast<f32>(STEPS), 1.0e-4));
        REQUIRE_THAT(scene.Hinge.GetMotorTorque(Timestep(STEP)), WithinAbs(torque, 1.0e-3));
    }
}

TEST_CASE("PhysicsWorld - The mixed scene ends at the recorded positions", "[physics][world]") {
    // Where every body is after the last step, in creation order. If a change is meant to alter the simulation, print the
    // new positions and replace these.
    constexpr std::array<std::array<f32, 3>, 25> EXPECTED{ {
        { 0.0f, -2.0f, 0.0f },
        { 0.0f, -10.0f, 0.0f },
        { -7.65f, -19.33349f, 0.2f },
        { -5.0f, -19.783491f, 0.0f },
        { -4.65f, -19.33349f, 0.2f },
        { -2.0f, -19.783491f, 0.0f },
        { -1.65f, -19.33349f, 0.2f },
        { 1.0f, -19.783491f, 0.0f },
        { 1.35f, -19.33349f, 0.2f },
        { 4.0f, -19.783491f, 0.0f },
        { 4.35f, -19.33349f, 0.2f },
        { 7.0f, -19.783491f, 0.0f },
        { 7.35f, -19.33349f, 0.2f },
        { 0.668788f, -19.001757f, 6.062123f },
        { 0.731212f, -18.565226f, 5.937877f },
        { 0.585674f, -19.144472f, 9.128923f },
        { 0.814326f, -18.422508f, 8.871077f },
        { 0.643759f, -18.998281f, 12.07671f },
        { 0.756242f, -18.568707f, 11.92329f },
        { 1.006752f, -19.564156f, 15.044743f },
        { 0.393249f, -18.002844f, 14.955257f },
        { -12.0f, -19.783491f, 0.0f },
        { -12.0f, -19.783491f, 1.4f },
        { 0.0f, 30.0f, 0.0f },
        { 0.3f, -10.986749f, 0.2f },
    } };

    PhysicsTests::MixedScene scene;

    for (u32 step = 0; step < PhysicsTests::MixedScene::STEP_COUNT; ++step) {
        scene.Step();
    }

    // Without contacts the narrow phase was never exercised and the positions would prove little.
    REQUIRE(scene.GetMostContactPairs() == 29);
    REQUIRE(scene.GetSleepingBodyCount() == 1);
    REQUIRE(scene.GetResizedBody().GetCollider(0).GetWorldSpaceAABB().GetMax().x > -12.0f + 0.85f);

    const std::vector<PhysicsTests::BodyState> states = scene.GetBodyStates();
    REQUIRE(states.size() == EXPECTED.size());

    for (usize i = 0; i < states.size(); ++i) {
        INFO("Body " << i);
        REQUIRE_THAT(states[i].Position.x, WithinAbs(EXPECTED[i][0], 1.0e-4));
        REQUIRE_THAT(states[i].Position.y, WithinAbs(EXPECTED[i][1], 1.0e-4));
        REQUIRE_THAT(states[i].Position.z, WithinAbs(EXPECTED[i][2], 1.0e-4));
    }
}
