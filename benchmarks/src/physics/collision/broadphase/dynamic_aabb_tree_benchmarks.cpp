#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

import std;
import glm;
import benchmarks.support.benchmark_support;
import vulkyrie.core.types.pair;
import vulkyrie.physics.collision.broadphase.dynamic_aabb_tree;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.core.types;

using namespace Vulkyrie;

namespace {

    /** @brief Leaves per side of the grid: 1000 leaves in all. */
    constexpr u32 PER_SIDE = 10;

    /** @brief Creates boxes with a size of 1.2 at a distance of 1.0, so every leaf overlaps all 26 of its neighbors. */
    std::vector<AABB> GridBoxes() {
        std::vector<AABB> boxes;
        boxes.reserve(static_cast<usize>(PER_SIDE) * PER_SIDE * PER_SIDE);

        for (u32 x = 0; x < PER_SIDE; ++x) {
            for (u32 y = 0; y < PER_SIDE; ++y) {
                for (u32 z = 0; z < PER_SIDE; ++z) {
                    const glm::vec3 min(static_cast<f32>(x), static_cast<f32>(y), static_cast<f32>(z));
                    boxes.emplace_back(min, min + glm::vec3(1.2f));
                }
            }
        }

        return boxes;
    }

} // namespace

TEST_CASE("Dynamic AABB tree", "[physics]") {
    const std::vector<AABB> boxes = GridBoxes();

    BENCHMARK("Build - 1000 leaves") {
        DynamicAABBTree tree;

        for (usize i = 0; i < boxes.size(); ++i) {
            (void)tree.AddObject(boxes[i], i);
        }

        return tree.GetRootNodeAABB().GetMin().x;
    };

    // The queries and reinserts share one tree, built outside the timed region. Neither latches: a pair query walks
    // the whole tree every call, and a forced reinsert always removes and reinserts the leaf.
    DynamicAABBTree tree;
    std::vector<u32> leaves;
    leaves.reserve(boxes.size());

    for (usize i = 0; i < boxes.size(); ++i) {
        leaves.push_back(tree.AddObject(boxes[i], i));
    }

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs(leaves, pairs);
    REQUIRE_FALSE(pairs.empty());

    BENCHMARK("Query overlapping pairs - 1000 leaves") {
        pairs.clear();
        tree.QueryOverlappingPairs(leaves, pairs);
        return pairs.size();
    };

    BENCHMARK("Force-reinsert every leaf - 1000 leaves") {
        u32 reinserted = 0;

        for (usize i = 0; i < leaves.size(); ++i) {
            reinserted += tree.UpdateObject(leaves[i], boxes[i], true) ? 1U : 0U;
        }

        return reinserted;
    };
}
