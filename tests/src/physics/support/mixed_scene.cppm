module;

#include "vulkyrie_macros.h"

export module tests.physics.support.mixed_scene;

import std;
import glm;
import vulkyrie;

export namespace Vulkyrie::PhysicsTests {

    /** @brief The part of a body's state that a simulation step changes. */
    struct BodyState final {
        glm::vec3 Position;
        glm::quat Rotation;
        glm::vec3 LinearVelocity;
        glm::vec3 AngularVelocity;
    };

    /** @brief A world with every shape type, every joint type and some changes part-way through, for checking that a
     * change to the engine leaves the simulation's results alone. */
    class MixedScene final {
    public:
        static constexpr u32 STEP_COUNT = 120;

        MixedScene()
            : mWorld(*mContext.CreatePhysicsWorld(PhysicsWorldSettings("mixed_scene")))
            , mSphere(*mContext.CreateSphereShape(0.5f))
            , mResizedSphere(*mContext.CreateSphereShape(0.5f))
            , mCapsule(*mContext.CreateCapsuleShape(0.4f, 1.0f))
            , mBox(*mContext.CreateBoxShape(glm::vec3(0.5f, 0.4f, 0.6f))) {
            addStaticBody(*mContext.CreateBoxShape(glm::vec3(20.0f, 0.5f, 20.0f)), glm::vec3(0.0f, -2.0f, 0.0f));
            addStaticBody(createTerrain(), glm::vec3(0.0f, -10.0f, 0.0f));

            addOverlappingPairs();
            addJoints();

            mResizedBody = &addBody(mResizedSphere, glm::vec3(-12.0f, 0.0f, 0.0f));
            addBody(mBox, glm::vec3(-12.0f, 0.0f, 1.4f));

            // At rest with nothing pulling on it, so it falls asleep.
            RigidBody &sleeper = addBody(mBox, glm::vec3(0.0f, 30.0f, 0.0f));
            sleeper.SetGravityEnabled(false);
        }

        VE_DELETE_MOVE_AND_COPY(MixedScene);
        ~MixedScene() = default;

        /** @brief Runs one step of 1/60 s, making the scene's scripted change first if this step has one. */
        void Step() {
            if (mStep == 30) {
                mResizedSphere.SetRadius(0.9f);
            } else if (mStep == 60) {
                mWorld.DestroyRigidBody(*mBodies[2]);
                mBodies.erase(mBodies.begin() + 2);

                addBody(mCapsule, glm::vec3(0.3f, -6.0f, 0.2f), mTilt);
            } else if (mStep == 90) {
                mWorld.DestroyJoint(*mFirstJoint);
            }

            mWorld.Update(Timestep(1.0f / 60.0f));
            mMostContactPairs = std::max(mMostContactPairs, GetContactPairCount());
            mStep++;
        }

        /** @brief Retrieves the state of every body, in the order the scene created them.
         * @returns One entry per living body. */
        [[nodiscard]] std::vector<BodyState> GetBodyStates() const {
            std::vector<BodyState> states;
            states.reserve(mBodies.size());

            for (const RigidBody *body : mBodies) {
                const TransformComponent &transform = body->GetTransform();
                states.push_back({ transform.Position, transform.Rotation, body->GetLinearVelocity(), body->GetAngularVelocity() });
            }

            return states;
        }

        /** @brief Retrieves how many collider pairs touched in the last step.
         * @returns The number of contact pairs. */
        [[nodiscard]] usize GetContactPairCount() const {
            return mWorld.GetCollisionSystem().GetCurrentContactPairs()->size();
        }

        /** @brief Retrieves the largest number of touching pairs any step had. Zero means the scene never tested the
         * narrow phase.
         * @returns The number of contact pairs. */
        [[nodiscard]] usize GetMostContactPairs() const {
            return mMostContactPairs;
        }

        /** @brief Retrieves how many bodies are asleep.
         * @returns The number of sleeping bodies. */
        [[nodiscard]] usize GetSleepingBodyCount() const {
            return static_cast<usize>(std::ranges::count_if(mBodies, [](const RigidBody *body) { return body->IsSleeping(); }));
        }

        /** @brief Retrieves the body whose sphere grows at step 30.
         * @returns The body. */
        [[nodiscard]] RigidBody &GetResizedBody() const {
            return *mResizedBody;
        }

    private:
        /** @brief Declared first so it is destroyed last: it owns the world and every shape. */
        PhysicsContext mContext;
        PhysicsWorld &mWorld;

        SphereShape &mSphere;
        SphereShape &mResizedSphere;
        CapsuleShape &mCapsule;
        BoxShape &mBox;

        std::vector<RigidBody *> mBodies;
        RigidBody *mResizedBody = nullptr;
        Joint *mFirstJoint = nullptr;

        glm::quat mTilt = glm::normalize(glm::quat(0.9f, 0.3f, -0.2f, 0.25f));
        usize mMostContactPairs = 0;
        u32 mStep = 0;

        RigidBody &addBody(CollisionShape &shape, const glm::vec3 &position, const glm::quat &rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) {
            RigidBody &body = mWorld.CreateRigidBody({ rotation, position });

            Collider &collider = body.AddCollider(shape, { glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.0f) });
            collider.SetSimulationCollider(true);

            mBodies.push_back(&body);

            return body;
        }

        void addStaticBody(CollisionShape &shape, const glm::vec3 &position) {
            addBody(shape, position).SetBodyType(BodyType::Static);
        }

        /** @brief One overlapping pair for each combination of sphere, capsule and box, falling side by side through
         * the static bodies. */
        void addOverlappingPairs() {
            const std::array<CollisionShape *, 3> shapes{ &mSphere, &mCapsule, &mBox };
            f32 x = -8.0f;

            for (usize i = 0; i < shapes.size(); ++i) {
                for (usize j = i; j < shapes.size(); ++j) {
                    RigidBody &first = addBody(*shapes[i], glm::vec3(x, 0.0f, 0.0f), mTilt);
                    addBody(*shapes[j], glm::vec3(x + 0.35f, 0.45f, 0.2f));

                    first.UpdateMassPropertiesFromColliders();
                    first.SetAngularVelocity(glm::vec3(0.4f, -0.7f, 0.2f));
                    x += 3.0f;
                }
            }
        }

        void addJoints() {
            const auto addPair = [this](f32 z) {
                RigidBody &one = addBody(mSphere, glm::vec3(0.0f, 0.0f, z));
                RigidBody &two = addBody(mBox, glm::vec3(0.8f, 0.0f, z));

                one.SetAngularVelocity(glm::vec3(0.0f, 0.5f, 1.0f));
                two.SetLinearVelocity(glm::vec3(0.3f, 1.0f, 0.0f));

                return std::pair<RigidBody *, RigidBody *>(&one, &two);
            };

            const auto [ballOne, ballTwo] = addPair(6.0f);
            BallAndSocketJointData ball(ballOne, ballTwo, glm::vec3(0.4f, 0.0f, 6.0f));
            ball.CollisionEnabled = false;
            mFirstJoint = &mWorld.CreateJoint(ball);

            const auto [fixedOne, fixedTwo] = addPair(9.0f);
            mWorld.CreateJoint(FixedJointData(fixedOne, fixedTwo, glm::vec3(0.4f, 0.0f, 9.0f)));

            const auto [hingeOne, hingeTwo] = addPair(12.0f);
            mWorld.CreateJoint(HingeJointData(hingeOne, hingeTwo, glm::vec3(0.4f, 0.0f, 12.0f), glm::vec3(0.0f, 0.0f, 1.0f)));

            const auto [sliderOne, sliderTwo] = addPair(15.0f);
            mWorld.CreateJoint(SliderJointData(sliderOne, sliderTwo, glm::vec3(0.4f, 0.0f, 15.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
        }

        /** @brief A bumpy height field, the scene's only concave shape.
         * @returns The shape, owned by the context. */
        [[nodiscard]] CollisionShape &createTerrain() {
            constexpr usize SIZE = 33;

            for (usize row = 0; row < SIZE; ++row) {
                for (usize column = 0; column < SIZE; ++column) {
                    mHeights.push_back(static_cast<f32>((row * 7 + column * 3) % 5) * 0.2f);
                }
            }

            std::vector<Message> messages;
            HeightField *field = mContext.CreateHeightField(SIZE, SIZE, mHeights.data(), HeightField::HeightDataType::F32, messages);

            return *mContext.CreateHeightFieldShape(field);
        }

        std::vector<f32> mHeights;
    };

} // namespace Vulkyrie::PhysicsTests
