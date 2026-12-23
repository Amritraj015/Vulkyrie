module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.shapes.height_field_shape;

import std;
import glm;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.concave_shape;
import vulkyrie.physics.types.height_field;

export namespace Vulkyrie {

    class HeightFieldShape final : public ConcaveShape {
    public:
        explicit HeightFieldShape(HeightField *heightField, const glm::vec3 &scaling = glm::vec3(1.0f));

        VE_DELETE_MOVE_AND_COPY(HeightFieldShape);

        ~HeightFieldShape() override = default;

        [[nodiscard]] VE_INLINE HeightField *GetHeightField() const {
            return _heightField;
        }

        [[nodiscard]] VE_INLINE glm::vec3 GetVertexAt(size_t x, size_t y) const {
            return _heightField->GetVertexAt(x, y) * _scale;
        }

        void ComputeOverlappingTriangles(const AABB &localAABB,
                                         std::vector<glm::vec3> &triangleVertices,
                                         std::vector<glm::vec3> &triangleVerticesNormals,
                                         std::vector<u32> &shapeIds) const override;

        AABB GetLocalAABB() const override;

    private:
        HeightField *_heightField;
    };

} // namespace Vulkyrie
