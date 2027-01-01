#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

import std;
import glm;
import vulkyrie;

using namespace Vulkyrie;
using Catch::Approx;

namespace {

    struct View final {
        f32 VerticalFieldOfView;
        f32 Aspect;
        f32 NearPlane;

        [[nodiscard]] glm::mat4 Projection() const {
            return MakePerspective(VerticalFieldOfView, Aspect, NearPlane);
        }

        /** @brief Returns half of the height that the camera sees at a distance. */
        [[nodiscard]] f32 HalfHeightAt(f32 distance) const {
            return distance * std::tan(VerticalFieldOfView * 0.5F);
        }
    };

    // Square, wide and tall views, narrow and wide angles, and near planes below, at and above 1.
    constexpr View kViews[]{
        { std::numbers::pi_v<f32> / 2.0F, 1.0F, 1.0F },
        { std::numbers::pi_v<f32> / 3.0F, 16.0F / 9.0F, 0.1F },
        { 0.2F, 0.5F, 0.01F },
        { 2.5F, 2.4F, 5.0F },
    };

    /** @brief Returns the position of a point after the projection. Inside of the view, x and y are from -1 to 1. z is
     * the depth. */
    [[nodiscard]] glm::vec3 Project(const glm::mat4 &projection, const glm::vec3 &point) {
        const glm::vec4 clip = projection * glm::vec4(point, 1.0F);
        return glm::vec3(clip) / clip.w;
    }

} // namespace

TEST_CASE("MakePerspective - depth is 1 everywhere on the near plane", "[renderer][projection]") {
    const View view = GENERATE(from_range(std::begin(kViews), std::end(kViews)));
    const glm::mat4 projection = view.Projection();
    const f32 halfHeight = view.HalfHeightAt(view.NearPlane);

    CHECK(Project(projection, { 0.0F, 0.0F, -view.NearPlane }).z == Approx(1.0F));
    CHECK(Project(projection, { halfHeight * view.Aspect, halfHeight, -view.NearPlane }).z == Approx(1.0F));
    CHECK(Project(projection, { -halfHeight * view.Aspect, -halfHeight, -view.NearPlane }).z == Approx(1.0F));
}

TEST_CASE("MakePerspective - depth falls towards 0 with distance and never reaches it", "[renderer][projection]") {
    const View view = GENERATE(from_range(std::begin(kViews), std::end(kViews)));
    const glm::mat4 projection = view.Projection();
    f32 previous = Project(projection, { 0.0F, 0.0F, -view.NearPlane }).z;

    for (f32 multiple = 2.0F; multiple < 1.0e9F; multiple *= 2.0F) {
        const f32 depth = Project(projection, { 0.0F, 0.0F, -view.NearPlane * multiple }).z;
        CAPTURE(multiple);

        REQUIRE(depth < previous);
        REQUIRE(depth > 0.0F);
        REQUIRE(depth == Approx(1.0F / multiple));
        previous = depth;
    }
}

TEST_CASE("MakePerspective - a point infinitely far away has depth 0", "[renderer][projection]") {
    const View view = GENERATE(from_range(std::begin(kViews), std::end(kViews)));

    // With a w of 0, this is a direction. It stands for a point that is infinitely far away.
    const glm::vec4 clip = view.Projection() * glm::vec4(0.0F, 0.0F, -1.0F, 0.0F);

    CHECK(clip.z == 0.0F);
    CHECK(clip.w == 1.0F);
}

TEST_CASE("MakePerspective - what is too close or behind the camera is outside the view", "[renderer][projection]") {
    const View view = GENERATE(from_range(std::begin(kViews), std::end(kViews)));
    const glm::mat4 projection = view.Projection();

    // The GPU only keeps points whose z is between 0 and w.
    const glm::vec4 tooClose = projection * glm::vec4(0.0F, 0.0F, -view.NearPlane * 0.5F, 1.0F);
    CHECK(tooClose.z > tooClose.w);

    const glm::vec4 behind = projection * glm::vec4(0.0F, 0.0F, view.NearPlane * 2.0F, 1.0F);
    CHECK(behind.z > behind.w);
}

TEST_CASE("MakePerspective - Y is up and X is right", "[renderer][projection]") {
    const View view = GENERATE(from_range(std::begin(kViews), std::end(kViews)));
    const glm::mat4 projection = view.Projection();
    const f32 distance = view.NearPlane * 10.0F;

    const glm::vec3 centre = Project(projection, { 0.0F, 0.0F, -distance });
    CHECK(centre.x == 0.0F);
    CHECK(centre.y == 0.0F);

    const glm::vec3 above = Project(projection, { 0.0F, view.NearPlane, -distance });
    CHECK(above.x == 0.0F);
    CHECK(above.y > 0.0F);

    const glm::vec3 right = Project(projection, { view.NearPlane, 0.0F, -distance });
    CHECK(right.x > 0.0F);
    CHECK(right.y == 0.0F);
}

TEST_CASE("MakePerspective - the field of view and the aspect ratio set the edges of the view", "[renderer][projection]") {
    const View view = GENERATE(from_range(std::begin(kViews), std::end(kViews)));
    const glm::mat4 projection = view.Projection();

    // At any distance, the edges of the view must be at the same place on the screen.
    for (const f32 distance : { view.NearPlane, view.NearPlane * 7.0F, view.NearPlane * 5000.0F }) {
        const f32 halfHeight = view.HalfHeightAt(distance);
        const f32 halfWidth = halfHeight * view.Aspect;
        CAPTURE(distance);

        const glm::vec3 topRight = Project(projection, { halfWidth, halfHeight, -distance });
        CHECK(topRight.x == Approx(1.0F));
        CHECK(topRight.y == Approx(1.0F));

        const glm::vec3 bottomLeft = Project(projection, { -halfWidth, -halfHeight, -distance });
        CHECK(bottomLeft.x == Approx(-1.0F));
        CHECK(bottomLeft.y == Approx(-1.0F));
    }
}

TEST_CASE("MakePerspective - tells surfaces a centimetre apart from each other a kilometre away", "[renderer][projection]") {
    const glm::mat4 projection = MakePerspective(std::numbers::pi_v<f32> / 3.0F, 16.0F / 9.0F, 0.1F);

    const f32 closer = Project(projection, { 0.0F, 0.0F, -1000.0F }).z;
    const f32 farther = Project(projection, { 0.0F, 0.0F, -1000.01F }).z;

    CHECK(closer > farther);
}
