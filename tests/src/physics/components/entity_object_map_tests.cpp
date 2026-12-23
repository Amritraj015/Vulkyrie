module;

#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.physics.world;

import std;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;

using namespace Vulkyrie;

TEST_CASE("EntityObjectMap - Get returns the object that was set", "[physics][entity-object-map]") {
    EntityObjectMap<i32> map;
    i32 one = 1;
    i32 two = 2;
    const Entity entityOne(0, 0);
    const Entity entityTwo(1, 0);

    REQUIRE_FALSE(map.Contains(entityOne));

    map.Set(entityOne, one);
    map.Set(entityTwo, two);

    REQUIRE(&map.Get(entityOne) == &one);
    REQUIRE(&map.Get(entityTwo) == &two);
}

TEST_CASE("EntityObjectMap - Remove only forgets the given entity", "[physics][entity-object-map]") {
    EntityObjectMap<i32> map;
    i32 one = 1;
    i32 two = 2;
    const Entity entityOne(0, 0);
    const Entity entityTwo(1, 0);
    map.Set(entityOne, one);
    map.Set(entityTwo, two);

    map.Remove(entityOne);

    REQUIRE_FALSE(map.Contains(entityOne));
    REQUIRE(&map.Get(entityTwo) == &two);
}

TEST_CASE("EntityObjectMap - Growing for a high index keeps the existing objects", "[physics][entity-object-map]") {
    EntityObjectMap<i32> map;
    i32 low = 1;
    i32 high = 2;
    map.Set(Entity(3, 0), low);
    map.Set(Entity(5000, 0), high);

    REQUIRE(&map.Get(Entity(3, 0)) == &low);
    REQUIRE(&map.Get(Entity(5000, 0)) == &high);
    REQUIRE_FALSE(map.Contains(Entity(4999, 0)));
    REQUIRE_FALSE(map.Contains(Entity(5001, 0)));
}

TEST_CASE("EntityObjectMap - An index reused by a newer entity does not match the old one", "[physics][entity-object-map]") {
    EntityManager manager;
    EntityObjectMap<i32> map;
    i32 first = 1;
    i32 second = 2;

    const Entity oldEntity = manager.CreateEntity();
    map.Set(oldEntity, first);
    map.Remove(oldEntity);
    manager.DestroyEntity(oldEntity);

    // The manager only hands out a freed index once enough of them are waiting, so build the reused entity directly.
    const Entity newEntity(oldEntity.GetIndex(), oldEntity.GetGeneration() + 1);
    map.Set(newEntity, second);

    REQUIRE(&map.Get(newEntity) == &second);
    REQUIRE_FALSE(map.Contains(oldEntity));
}
