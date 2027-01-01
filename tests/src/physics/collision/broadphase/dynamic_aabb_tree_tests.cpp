#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cstddef>

import std;
import glm;
import vulkyrie;

using namespace Vulkyrie;

// Helper: build an AABB cube of given side length at position (x, y, z).
static AABB MakeAABB(f32 x, f32 y, f32 z, f32 size = 1.0f) {
    return AABB(glm::vec3(x, y, z), glm::vec3(x + size, y + size, z + size));
}

// ===========================================================================================
// Construction
// ===========================================================================================

TEST_CASE("DynamicAABBTree - Default construction creates queryable empty tree", "[physics][bvh]") {
    DynamicAABBTree tree;

    std::vector<u32> results;
    tree.QueryOverlaps(MakeAABB(-1000.0f, -1000.0f, -1000.0f, 2000.0f), results);
    REQUIRE(results.empty());
}

TEST_CASE("DynamicAABBTree - Construction with custom initial capacity", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f, 4);

    // Should be able to add objects without error
    u32 idx = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));
    REQUIRE(idx != AABB_TREE_NULL_NODE);
}

// ===========================================================================================
// AddObject / GetFatAABB
// ===========================================================================================

TEST_CASE("DynamicAABBTree - AddObject returns valid leaf index", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    u32 idx = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), 42);
    REQUIRE(idx != AABB_TREE_NULL_NODE);
}

TEST_CASE("DynamicAABBTree - AddObject with zero inflation stores exact AABB", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    AABB aabb(glm::vec3(1.0f, 2.0f, 3.0f), glm::vec3(4.0f, 5.0f, 6.0f));

    u32 idx = tree.AddObject(aabb, static_cast<size_t>(0));
    const AABB &fat = tree.GetFatAABB(idx);

    REQUIRE(fat.GetMin() == glm::vec3(1.0f, 2.0f, 3.0f));
    REQUIRE(fat.GetMax() == glm::vec3(4.0f, 5.0f, 6.0f));
}

TEST_CASE("DynamicAABBTree - AddObject inflates fat AABB by inflation percentage of extents", "[physics][bvh]") {
    constexpr f32 inflationPct = 0.1f;
    DynamicAABBTree tree(inflationPct);
    AABB aabb(glm::vec3(0.0f), glm::vec3(10.0f)); // extents = (10,10,10), inflation = 1 per side

    u32 idx = tree.AddObject(aabb, static_cast<size_t>(0));
    const AABB &fat = tree.GetFatAABB(idx);

    REQUIRE(fat.GetMin().x == Catch::Approx(-1.0f));
    REQUIRE(fat.GetMin().y == Catch::Approx(-1.0f));
    REQUIRE(fat.GetMin().z == Catch::Approx(-1.0f));
    REQUIRE(fat.GetMax().x == Catch::Approx(11.0f));
    REQUIRE(fat.GetMax().y == Catch::Approx(11.0f));
    REQUIRE(fat.GetMax().z == Catch::Approx(11.0f));
}

TEST_CASE("DynamicAABBTree - Fat AABB contains original AABB after inflation", "[physics][bvh]") {
    DynamicAABBTree tree(0.05f);
    AABB aabb(glm::vec3(-3.0f, -1.0f, 0.0f), glm::vec3(3.0f, 1.0f, 2.0f));

    u32 idx = tree.AddObject(aabb, static_cast<size_t>(0));

    REQUIRE(tree.GetFatAABB(idx).Contains(aabb));
}

TEST_CASE("DynamicAABBTree - AddObject multiple distinct indices", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    u32 i0 = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(MakeAABB(5.0f, 0.0f, 0.0f), 1);
    u32 i2 = tree.AddObject(MakeAABB(10.0f, 0.0f, 0.0f), 2);

    REQUIRE(i0 != i1);
    REQUIRE(i1 != i2);
    REQUIRE(i0 != i2);
}

// ===========================================================================================
// GetNodeData / GetNodeDataPointer
// ===========================================================================================

TEST_CASE("DynamicAABBTree - GetNodeData returns stored integer", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    u32 idx = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), 1337);

    REQUIRE(tree.GetNodeData(idx) == 1337);
}

TEST_CASE("DynamicAABBTree - GetNodeData survives tree mutations", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    u32 idx = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), 99);
    // Add other nodes to force internal node creation
    tree.AddObject(MakeAABB(10.0f, 0.0f, 0.0f), static_cast<size_t>(0));
    tree.AddObject(MakeAABB(20.0f, 0.0f, 0.0f), static_cast<size_t>(0));

    REQUIRE(tree.GetNodeData(idx) == 99);
}

TEST_CASE("DynamicAABBTree - GetNodeDataPointer returns stored pointer", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    Collider *collider = nullptr;

    u32 idx = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), collider);

    REQUIRE(nullptr == tree.GetNodeDataPointer(idx));
}

// ===========================================================================================
// GetRootNodeAABB
// ===========================================================================================

TEST_CASE("DynamicAABBTree - GetRootNodeAABB on single-node tree equals its fat AABB", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    AABB aabb(glm::vec3(1.0f), glm::vec3(3.0f));

    u32 idx = tree.AddObject(aabb, static_cast<size_t>(0));

    REQUIRE(tree.GetRootNodeAABB().GetMin() == tree.GetFatAABB(idx).GetMin());
    REQUIRE(tree.GetRootNodeAABB().GetMax() == tree.GetFatAABB(idx).GetMax());
}

TEST_CASE("DynamicAABBTree - GetRootNodeAABB encompasses all leaf AABBs", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));
    tree.AddObject(MakeAABB(10.0f, 0.0f, 0.0f), 1);
    tree.AddObject(MakeAABB(-5.0f, -5.0f, -5.0f), 2);

    const AABB &root = tree.GetRootNodeAABB();

    REQUIRE(root.Contains(MakeAABB(0.0f, 0.0f, 0.0f)));
    REQUIRE(root.Contains(MakeAABB(10.0f, 0.0f, 0.0f)));
    REQUIRE(root.Contains(MakeAABB(-5.0f, -5.0f, -5.0f)));
}

// ===========================================================================================
// RemoveObject
// ===========================================================================================

TEST_CASE("DynamicAABBTree - RemoveObject from single-node tree leaves tree empty", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    AABB aabb = MakeAABB(0.0f, 0.0f, 0.0f);
    u32 idx = tree.AddObject(aabb, static_cast<size_t>(0));

    tree.RemoveObject(idx);

    std::vector<u32> results;
    tree.QueryOverlaps(MakeAABB(-10.0f, -10.0f, -10.0f, 20.0f), results);
    REQUIRE(results.empty());
}

TEST_CASE("DynamicAABBTree - RemoveObject sibling becomes new root for 2-node tree", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    AABB aabbA = MakeAABB(0.0f, 0.0f, 0.0f);
    AABB aabbB = MakeAABB(10.0f, 0.0f, 0.0f);

    u32 idxA = tree.AddObject(aabbA, 1);
    u32 idxB = tree.AddObject(aabbB, 2);

    tree.RemoveObject(idxA);

    std::vector<u32> resultsA;
    tree.QueryOverlaps(aabbA, resultsA);
    REQUIRE(resultsA.empty());

    std::vector<u32> resultsB;
    tree.QueryOverlaps(aabbB, resultsB);
    REQUIRE(resultsB.size() == 1);
    REQUIRE(resultsB[0] == idxB);
}

TEST_CASE("DynamicAABBTree - Removed node slot can be reused", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    AABB aabb = MakeAABB(0.0f, 0.0f, 0.0f);

    u32 first = tree.AddObject(aabb, 1);
    tree.RemoveObject(first);
    u32 second = tree.AddObject(aabb, 2);

    REQUIRE(tree.GetNodeData(second) == 2);

    std::vector<u32> results;
    tree.QueryOverlaps(aabb, results);
    REQUIRE(results.size() == 1);
    REQUIRE(results[0] == second);
}

TEST_CASE("DynamicAABBTree - RemoveObject from multi-node tree preserves remaining nodes", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(MakeAABB(5.0f, 0.0f, 0.0f), 1);
    u32 i2 = tree.AddObject(MakeAABB(10.0f, 0.0f, 0.0f), 2);
    u32 i3 = tree.AddObject(MakeAABB(15.0f, 0.0f, 0.0f), 3);

    tree.RemoveObject(i1);

    // Remaining three nodes must still be findable
    std::vector<u32> results;
    tree.QueryOverlaps(MakeAABB(-1.0f, -1.0f, -1.0f, 20.0f), results);
    REQUIRE(results.size() == 3);

    std::vector<u32> remaining = { i0, i2, i3 };
    for (u32 r : remaining) {
        std::vector<u32> single;
        tree.QueryOverlaps(tree.GetFatAABB(r), single);
        REQUIRE(!single.empty());
    }
}

TEST_CASE("DynamicAABBTree - Interleaved add and remove keeps tree consistent", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    u32 i0 = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(MakeAABB(5.0f, 0.0f, 0.0f), 1);
    tree.RemoveObject(i0);
    u32 i2 = tree.AddObject(MakeAABB(10.0f, 0.0f, 0.0f), 2);
    tree.RemoveObject(i1);
    u32 i3 = tree.AddObject(MakeAABB(15.0f, 0.0f, 0.0f), 3);

    std::vector<u32> results;
    tree.QueryOverlaps(MakeAABB(-1.0f, -1.0f, -1.0f, 20.0f), results);
    REQUIRE(results.size() == 2);

    std::vector<u32> found = { i2, i3 };
    for (u32 f : found) {
        REQUIRE(tree.GetNodeData(f) == (f == i2 ? 2 : 3));
    }
}

// ===========================================================================================
// UpdateObject
// ===========================================================================================

TEST_CASE("DynamicAABBTree - UpdateObject returns false when new AABB fits inside fat AABB", "[physics][bvh]") {
    DynamicAABBTree tree(0.2f);                   // 20% inflation
    AABB aabb(glm::vec3(0.0f), glm::vec3(10.0f)); // size 10, so the fat AABB is [-2, 12]

    u32 idx = tree.AddObject(aabb, static_cast<size_t>(0));

    // Slight shift still within fat AABB
    AABB slightlyMoved(glm::vec3(0.5f), glm::vec3(10.5f));
    bool updated = tree.UpdateObject(idx, slightlyMoved, false);

    REQUIRE(!updated);
}

TEST_CASE("DynamicAABBTree - UpdateObject returns true when new AABB escapes fat AABB", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f); // no padding, so every movement leaves the fat AABB

    u32 idx = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));

    bool updated = tree.UpdateObject(idx, MakeAABB(50.0f, 50.0f, 50.0f), false);
    REQUIRE(updated);
}

TEST_CASE("DynamicAABBTree - UpdateObject forceReinsert always returns true", "[physics][bvh]") {
    DynamicAABBTree tree(0.5f); // large padding
    AABB aabb(glm::vec3(0.0f), glm::vec3(10.0f));

    u32 idx = tree.AddObject(aabb, static_cast<size_t>(0));

    // Same AABB but forced reinsert
    bool updated = tree.UpdateObject(idx, aabb, true);
    REQUIRE(updated);
}

TEST_CASE("DynamicAABBTree - Updated node is queryable at new position and not at old", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    AABB original = MakeAABB(0.0f, 0.0f, 0.0f);
    AABB moved = MakeAABB(100.0f, 100.0f, 100.0f);

    u32 idx = tree.AddObject(original, 7);
    tree.UpdateObject(idx, moved, false);

    std::vector<u32> oldArea;
    tree.QueryOverlaps(original, oldArea);
    REQUIRE(oldArea.empty());

    std::vector<u32> newArea;
    tree.QueryOverlaps(moved, newArea);
    REQUIRE(newArea.size() == 1);
    REQUIRE(newArea[0] == idx);
}

TEST_CASE("DynamicAABBTree - UpdateObject re-inflates fat AABB around new position", "[physics][bvh]") {
    DynamicAABBTree tree(0.1f);
    AABB original(glm::vec3(0.0f), glm::vec3(10.0f));

    u32 idx = tree.AddObject(original, static_cast<size_t>(0));

    AABB moved(glm::vec3(50.0f), glm::vec3(60.0f));
    tree.UpdateObject(idx, moved, false);

    REQUIRE(tree.GetFatAABB(idx).Contains(moved));
}

TEST_CASE("DynamicAABBTree - UpdateObject data is preserved after reinsert", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    AABB original = MakeAABB(0.0f, 0.0f, 0.0f);

    u32 idx = tree.AddObject(original, 555);
    tree.UpdateObject(idx, MakeAABB(50.0f, 50.0f, 50.0f), false);

    REQUIRE(tree.GetNodeData(idx) == 555);
}

// ===========================================================================================
// QueryOverlaps
// ===========================================================================================

TEST_CASE("DynamicAABBTree - QueryOverlaps on empty tree returns nothing", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    std::vector<u32> results;
    tree.QueryOverlaps(MakeAABB(-1000.0f, -1000.0f, -1000.0f, 2000.0f), results);
    REQUIRE(results.empty());
}

TEST_CASE("DynamicAABBTree - QueryOverlaps finds the single overlapping node", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    AABB aabb = MakeAABB(0.0f, 0.0f, 0.0f);

    u32 idx = tree.AddObject(aabb, 5);

    std::vector<u32> results;
    tree.QueryOverlaps(aabb, results);

    REQUIRE(results.size() == 1);
    REQUIRE(results[0] == idx);
}

TEST_CASE("DynamicAABBTree - QueryOverlaps misses non-overlapping node", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));

    std::vector<u32> results;
    tree.QueryOverlaps(MakeAABB(100.0f, 100.0f, 100.0f), results);
    REQUIRE(results.empty());
}

TEST_CASE("DynamicAABBTree - QueryOverlaps finds all overlapping nodes", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0));
    tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 1); // overlaps first
    tree.AddObject(MakeAABB(50.0f, 50.0f, 50.0f), 2);          // far away

    std::vector<u32> results;
    tree.QueryOverlaps(AABB(glm::vec3(0.0f), glm::vec3(4.0f)), results);
    REQUIRE(results.size() == 2);
}

TEST_CASE("DynamicAABBTree - QueryOverlaps with touching (face-shared) AABB reports overlap", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    u32 idx = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(1.0f)), static_cast<size_t>(0));

    // Query AABB shares exactly one face (x=1 plane)
    std::vector<u32> results;
    tree.QueryOverlaps(AABB(glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(2.0f, 1.0f, 1.0f)), results);
    REQUIRE(results.size() == 1);
    REQUIRE(results[0] == idx);
}

TEST_CASE("DynamicAABBTree - QueryOverlaps appends to existing results vector", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));

    std::vector<u32> results;
    results.push_back(AABB_TREE_NULL_NODE); // sentinel pre-existing element

    tree.QueryOverlaps(MakeAABB(0.0f, 0.0f, 0.0f), results);

    // Results are appended, so the existing element is still the first one.
    REQUIRE(results.size() == 2);
    REQUIRE(results[0] == AABB_TREE_NULL_NODE);
}

TEST_CASE("DynamicAABBTree - QueryOverlaps returns nothing when all nodes removed", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(MakeAABB(5.0f, 0.0f, 0.0f), 1);

    tree.RemoveObject(i0);
    tree.RemoveObject(i1);

    std::vector<u32> results;
    tree.QueryOverlaps(MakeAABB(-10.0f, -10.0f, -10.0f, 30.0f), results);
    REQUIRE(results.empty());
}

// ===========================================================================================
// QueryOverlappingPairs
// ===========================================================================================

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs on empty tree returns nothing", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({}, pairs);
    REQUIRE(pairs.empty());
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs single node produces no pairs", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    u32 idx = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ idx }, pairs);
    REQUIRE(pairs.empty());
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs two non-overlapping nodes produce no pairs", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(MakeAABB(0.0f, 0.0f, 0.0f), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(MakeAABB(10.0f, 0.0f, 0.0f), 1);

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ i0, i1 }, pairs);
    REQUIRE(pairs.empty());
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs finds one overlapping pair", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 1);

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ i0, i1 }, pairs);

    REQUIRE(pairs.size() == 2);
    REQUIRE(pairs[0].First == std::min(i0, i1));
    REQUIRE(pairs[0].Second == std::max(i0, i1));
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs both-active pair appears exactly twice (once per test node)", "[physics][bvh]") {
    // When both endpoints are in nodeIndices each acts as the test node and finds the other,
    // so the same geometric pair is emitted twice (no deduplication).
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 1);

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ i0, i1 }, pairs);

    REQUIRE(pairs.size() == 2);
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs finds one overlapping pair (no dedupe)", "[physics][bvh]") {
    // No deduplication: two active nodes each find the other, producing 2 raw entries.
    // Both entries must reference the same two nodes in canonical (smaller-first) order.
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 1);

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ i0, i1 }, pairs);

    REQUIRE(pairs.size() == 2);
    for (const auto &[a, b] : pairs) {
        REQUIRE(a == std::min(i0, i1));
        REQUIRE(b == std::max(i0, i1));
    }
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs three mutually overlapping nodes yield six raw entries", "[physics][bvh]") {
    // There are 3 pairs of boxes. Every active node finds the two others, so there are 3 * 2 = 6 raw entries.
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(3.0f)), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(4.0f)), 1);
    u32 i2 = tree.AddObject(AABB(glm::vec3(2.0f), glm::vec3(5.0f)), 2);

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ i0, i1, i2 }, pairs);

    REQUIRE(pairs.size() == 6);
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs mixed: one overlapping, one not", "[physics][bvh]") {
    // i0 and i1 overlap, and i2 overlaps nothing. i0 and i1 are both active, so each of them finds the other one and
    // their pair appears twice.
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 1); // overlaps i0
    u32 i2 = tree.AddObject(MakeAABB(50.0f, 50.0f, 50.0f), 2);          // isolated

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ i0, i1, i2 }, pairs);

    REQUIRE(pairs.size() == 2);
    for (const auto &[a, b] : pairs) {
        REQUIRE(a == std::min(i0, i1));
        REQUIRE(b == std::max(i0, i1));
    }
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs appends to existing output vector", "[physics][bvh]") {
    // The two active nodes overlap, so two raw entries are added after the one that is already in the vector.
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 1);

    std::vector<Pair<u32, u32>> pairs;
    pairs.emplace_back(AABB_TREE_NULL_NODE, AABB_TREE_NULL_NODE); // sentinel

    tree.QueryOverlappingPairs({ i0, i1 }, pairs);

    REQUIRE(pairs.size() == 3); // sentinel + 2 raw entries
    REQUIRE(pairs[0] == (Pair<u32, u32>{ AABB_TREE_NULL_NODE, AABB_TREE_NULL_NODE }));
}

// ===========================================================================================
// Capacity growth
// ===========================================================================================

TEST_CASE("DynamicAABBTree - Tree capacity grows automatically when exceeded", "[physics][bvh]") {
    // Start with room for 2 nodes. The pool doubles its size whenever it is full.
    DynamicAABBTree tree(0.0f, 2);

    std::vector<u32> indices;
    for (int i = 0; i < 16; ++i) {
        auto x = static_cast<f32>(i * 3);
        indices.push_back(tree.AddObject(MakeAABB(x, 0.0f, 0.0f), i));
    }

    // All nodes must still report correct data
    for (int i = 0; i < 16; ++i) {
        REQUIRE(tree.GetNodeData(indices[i]) == i);
    }
}

TEST_CASE("DynamicAABBTree - All nodes queryable after capacity growth", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f, 2);

    std::vector<u32> indices;
    for (int i = 0; i < 8; ++i) {
        auto x = static_cast<f32>(i * 5);
        indices.push_back(tree.AddObject(MakeAABB(x, 0.0f, 0.0f), i));
    }

    for (int i = 0; i < 8; ++i) {
        auto x = static_cast<f32>(i * 5);
        std::vector<u32> results;
        tree.QueryOverlaps(MakeAABB(x, 0.0f, 0.0f), results);
        REQUIRE(results.size() == 1);
        REQUIRE(results[0] == indices[i]);
    }
}

// ===========================================================================================
// Large-tree structural integrity
// ===========================================================================================

TEST_CASE("DynamicAABBTree - 50 non-overlapping objects: each found by exact query", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    std::vector<u32> indices;
    for (int i = 0; i < 50; ++i) {
        auto x = static_cast<f32>(i * 3); // 2-unit gap between each
        indices.push_back(tree.AddObject(MakeAABB(x, 0.0f, 0.0f), i));
    }

    for (int i = 0; i < 50; ++i) {
        auto x = static_cast<f32>(i * 3);
        std::vector<u32> results;
        tree.QueryOverlaps(MakeAABB(x, 0.0f, 0.0f), results);

        REQUIRE(results.size() == 1);
        REQUIRE(results[0] == indices[i]);
        REQUIRE(tree.GetNodeData(results[0]) == i);
    }
}

TEST_CASE("DynamicAABBTree - Remove half then query remaining are still correct", "[physics][bvh]") {
    DynamicAABBTree tree(0.0f);

    std::vector<u32> indices;
    for (int i = 0; i < 30; ++i) {
        auto x = static_cast<f32>(i * 3);
        indices.push_back(tree.AddObject(MakeAABB(x, 0.0f, 0.0f), i));
    }

    // Remove the first 15
    for (int i = 0; i < 15; ++i) {
        tree.RemoveObject(indices[i]);
    }

    // Removed range should be gone
    for (int i = 0; i < 15; ++i) {
        auto x = static_cast<f32>(i * 3);
        std::vector<u32> results;
        tree.QueryOverlaps(MakeAABB(x, 0.0f, 0.0f), results);
        REQUIRE(results.empty());
    }

    // The other nodes (15 to 29) must still be found.
    for (int i = 15; i < 30; ++i) {
        auto x = static_cast<f32>(i * 3);
        std::vector<u32> results;
        tree.QueryOverlaps(MakeAABB(x, 0.0f, 0.0f), results);
        REQUIRE(results.size() == 1);
        REQUIRE(tree.GetNodeData(results[0]) == i);
    }
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs on 10 overlapping objects yields N*(N-1) raw entries", "[physics][bvh]") {
    // All 10 objects are at the same position, so each of the 10 active nodes finds the 9 others. This gives 90 raw
    // entries, in which every pair appears twice.
    DynamicAABBTree tree(0.0f);

    std::vector<u32> indices;
    for (int i = 0; i < 10; ++i) {
        indices.push_back(tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(1.0f)), i));
    }

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs(indices, pairs);

    // 10 active nodes * 9 other nodes = 90 raw entries
    REQUIRE(pairs.size() == 90);
}

// ===========================================================================================
// QueryOverlappingPairs — active-vs-static deduplication
// ===========================================================================================

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs: moved node (higher index) finds static node (lower index)", "[physics][bvh]") {
    // Only i1 has moved and is in the list of nodes to test. i0 is static and has the lower index, because it was added
    // first. i1 finds i0, which gives exactly one raw entry.
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0)); // static
    u32 i1 = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 1); // "moved"

    // Only test the node that has moved.
    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ i1 }, pairs);

    REQUIRE(pairs.size() == 1);
    // Implementation normalizes to canonical order (smaller index first).
    // i0 < i1, so the entry is (i0, i1) even though i1 was the test node.
    REQUIRE(pairs[0].First == std::min(i0, i1));
    REQUIRE(pairs[0].Second == std::max(i0, i1));
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs: moved node finds static node, no false positives", "[physics][bvh]") {
    // The moved node overlaps one of the two static nodes. Only the moved node is tested, so there is one raw entry.
    DynamicAABBTree tree(0.0f);
    u32 iStatic0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0)); // overlaps moved
    u32 iStatic1 = tree.AddObject(MakeAABB(50.0f, 50.0f, 50.0f), 1);          // far away
    u32 iMoved = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 2);   // overlaps only iStatic0

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ iMoved }, pairs);

    REQUIRE(pairs.size() == 1);
    // Implementation normalizes to canonical order (smaller index first).
    REQUIRE(pairs[0].First == std::min(iStatic0, iMoved));
    REQUIRE(pairs[0].Second == std::max(iStatic0, iMoved));
    (void)iStatic1;
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs: mixed active+static, raw entry count", "[physics][bvh]") {
    // The active nodes iA and iB overlap the static node and each other.
    // - iA finds iStatic and iB, which gives 2 entries.
    // - iB finds iStatic and iA, which gives 2 entries.
    // This makes 4 raw entries. The pair of the two active nodes appears twice, and each pair with the static node
    // appears once.
    DynamicAABBTree tree(0.0f);
    u32 iStatic = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(5.0f)), static_cast<size_t>(0)); // overlaps everything
    u32 iA = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(4.0f)), 1);
    u32 iB = tree.AddObject(AABB(glm::vec3(2.0f), glm::vec3(5.0f)), 2);

    std::vector<Pair<u32, u32>> pairs;
    tree.QueryOverlappingPairs({ iA, iB }, pairs);

    REQUIRE(pairs.size() == 4);
    (void)iStatic;
}

TEST_CASE("DynamicAABBTree - QueryOverlappingPairs: both nodes active, query order does not affect entry count", "[physics][bvh]") {
    // Querying with i1 first or i0 first should still emit 2 raw entries.
    DynamicAABBTree tree(0.0f);
    u32 i0 = tree.AddObject(AABB(glm::vec3(0.0f), glm::vec3(2.0f)), static_cast<size_t>(0));
    u32 i1 = tree.AddObject(AABB(glm::vec3(1.0f), glm::vec3(3.0f)), 1);

    std::vector<Pair<u32, u32>> pairsAB, pairsBA;
    tree.QueryOverlappingPairs({ i0, i1 }, pairsAB);
    tree.QueryOverlappingPairs({ i1, i0 }, pairsBA);

    REQUIRE(pairsAB.size() == 2);
    REQUIRE(pairsBA.size() == 2);
}
