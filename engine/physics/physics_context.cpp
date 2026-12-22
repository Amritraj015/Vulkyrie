module;

#include "vulkyrie_macros.h"

#include <cstddef>

module vulkyrie.physics.physics_context;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.message;
import vulkyrie.physics.collision.shapes.box_shape;
import vulkyrie.physics.collision.shapes.capsule_shape;
import vulkyrie.physics.collision.shapes.concave_mesh_shape;
import vulkyrie.physics.collision.shapes.convex_mesh_shape;
import vulkyrie.physics.collision.shapes.height_field_shape;
import vulkyrie.physics.collision.shapes.shape_half_edge_meshes;
import vulkyrie.physics.collision.shapes.sphere_shape;
import vulkyrie.physics.physics_world_settings;
import vulkyrie.physics.types.convex_mesh;
import vulkyrie.physics.types.height_field;
import vulkyrie.physics.types.triangle_mesh;
import vulkyrie.physics.world;

namespace Vulkyrie {

    PhysicsContext::PhysicsContext()
        : _boxShapeHalfEdgeMesh(CreateBoxHalfEdgeMesh())
        , _triangleShapeHalfEdgeMesh(CreateTriangleHalfEdgeMesh()) {
    }

    PhysicsContext::~PhysicsContext() {
        // Destroy the physics worlds.
        while (!_physicsWorlds.empty()) {
            DestroyPhysicsWorld(*_physicsWorlds.begin());
        }

        // Destroy the sphere shapes.
        while (!_sphereShapes.empty()) {
            DestroySphereShape(*_sphereShapes.begin());
        }

        // Destroy the box shapes.
        while (!_boxShapes.empty()) {
            DestroyBoxShape(*_boxShapes.begin());
        }

        // Destroy the capsule shapes.
        while (!_capsuleShapes.empty()) {
            DestroyCapsuleShape(*_capsuleShapes.begin());
        }

        // Destroy the convex mesh shapes.
        while (!_convexMeshShapes.empty()) {
            DestroyConvexMeshShape(*_convexMeshShapes.begin());
        }

        // Destroy the heigh-field shapes.
        while (!_heightFieldShapes.empty()) {
            DestroyHeightFieldShape(*_heightFieldShapes.begin());
        }

        // Destroy the concave mesh shapes.
        while (!_concaveMeshShapes.empty()) {
            DestroyConcaveMeshShape(*_concaveMeshShapes.begin());
        }

        // Destroy the convex meshes.
        while (!_convexMeshes.empty()) {
            auto *convexMesh = *_convexMeshes.begin();
            _convexMeshes.erase(convexMesh);

            delete convexMesh;
        }

        // Destroy the triangle meshes.
        while (!_triangleMeshes.empty()) {
            auto *triangleMesh = *_triangleMeshes.begin();
            _triangleMeshes.erase(triangleMesh);

            delete triangleMesh;
        }

        // Destroy the height-fields.
        while (!_heightFields.empty()) {
            DestroyHeightField(*_heightFields.begin());
        }
    }

    PhysicsWorld *PhysicsContext::CreatePhysicsWorld(const PhysicsWorldSettings &worldSettings) {
        auto *world = new PhysicsWorld(worldSettings);

        _physicsWorlds.insert(world);

        return world;
    }

    void PhysicsContext::DestroyPhysicsWorld(PhysicsWorld *world) {
        _physicsWorlds.erase(world);

        delete world;
    }

    SphereShape *PhysicsContext::CreateSphereShape(const f32 radius) {
        if (radius <= f32(0.0)) {
            VERROR("Circle Radius cannot be <= 0, provided radius: {}", radius);

            return nullptr;
        }

        auto *shape = new SphereShape(radius);
        _sphereShapes.insert(shape);

        return shape;
    }

    void PhysicsContext::DestroySphereShape(SphereShape *sphereShape) {
        _sphereShapes.erase(sphereShape);

        delete sphereShape;
    }

    BoxShape *PhysicsContext::CreateBoxShape(const glm::vec3 &extent) {
        if (extent.x <= f32(0.0) || extent.y <= f32(0.0) || extent.z <= f32(0.0)) {
            VERROR("Invalid half extents x: {}, y: {}, z: {}", extent.x, extent.y, extent.z);

            return nullptr;
        }

        auto *shape = new BoxShape(extent, _boxShapeHalfEdgeMesh);

        _boxShapes.insert(shape);

        return shape;
    }

    void PhysicsContext::DestroyBoxShape(BoxShape *boxShape) {
        _boxShapes.erase(boxShape);

        delete boxShape;
    }

    CapsuleShape *PhysicsContext::CreateCapsuleShape(f32 radius, f32 height) {
        if (radius <= f32(0.0)) {
            VERROR("Capsule radius must be > 0, provided radius: {}", radius);

            return nullptr;
        }

        if (height <= f32(0.0)) {
            VERROR("Capsule height must be > 0, provided height: {}", height);

            return nullptr;
        }

        auto *shape = new CapsuleShape(radius, height);

        _capsuleShapes.insert(shape);

        return shape;
    }

    void PhysicsContext::DestroyCapsuleShape(CapsuleShape *capsuleShape) {
        _capsuleShapes.erase(capsuleShape);

        delete capsuleShape;
    }

    ConvexMeshShape *PhysicsContext::CreateConvexMeshShape(ConvexMesh *convexMesh, const glm::vec3 &scaling) {
        auto *shape = new ConvexMeshShape(convexMesh, scaling);

        _convexMeshShapes.insert(shape);

        return shape;
    }

    void PhysicsContext::DestroyConvexMeshShape(ConvexMeshShape *convexMeshShape) {
        _convexMeshShapes.erase(convexMeshShape);

        delete convexMeshShape;
    }

    HeightField *PhysicsContext::CreateHeightField(size_t nbGridColumns,
                                                   size_t nbGridRows,
                                                   const void *heightFieldData,
                                                   HeightField::HeightDataType dataType,
                                                   std::vector<Message> &messages,
                                                   f32 integerHeightScale) {
        auto *heightField = new HeightField(_triangleShapeHalfEdgeMesh);

        const bool isValid = heightField->Initialize(nbGridColumns, nbGridRows, heightFieldData, dataType, messages, integerHeightScale);

        if (!isValid) {
            delete heightField;

            return nullptr;
        }

        _heightFields.insert(heightField);

        return heightField;
    }

    void PhysicsContext::DestroyHeightField(HeightField *heightField) {
        _heightFields.erase(heightField);

        delete heightField;
    }

    HeightFieldShape *PhysicsContext::CreateHeightFieldShape(HeightField *heightField, const glm::vec3 &scaling) {
        auto *shape = new HeightFieldShape(heightField, scaling);

        _heightFieldShapes.insert(shape);

        return shape;
    }

    void PhysicsContext::DestroyHeightFieldShape(HeightFieldShape *heightFieldShape) {
        _heightFieldShapes.erase(heightFieldShape);

        delete heightFieldShape;
    }

    ConcaveMeshShape *PhysicsContext::CreateConcaveMeshShape(TriangleMesh *triangleMesh, const glm::vec3 &scaling) {
        auto *shape = new ConcaveMeshShape(triangleMesh, _triangleShapeHalfEdgeMesh, scaling);

        _concaveMeshShapes.insert(shape);

        return shape;
    }

    void PhysicsContext::DestroyConcaveMeshShape(ConcaveMeshShape *concaveMeshShape) {
        _concaveMeshShapes.erase(concaveMeshShape);

        delete concaveMeshShape;
    }

    // ConvexMesh *CreateConvexMesh(const PolygonVertexArray &polygonVertexArray, std::vector<Message> &messages);
    // ConvexMesh *CreateConvexMesh(const VertexArray &vertexArray, std::vector<Message> &messages);
    // void DestroyConvexMesh(ConvexMesh *convexMesh);
    //
    // TriangleMesh *CreateTriangleMesh(const TriangleVertexArray &triangleVertexArray, std::vector<Message> &messages);
    // void DestroyTriangleMesh(TriangleMesh *triangleMesh);

} // namespace Vulkyrie
