module;

#include "vulkyrie_macros.h"

#include <cstddef>
#include <vector>

#include <glm/glm.hpp>

export module vulkyrie.physics.world:collision.shapes.height_field_shape;

import vulkyrie.physics.types.height_field;
import :collision.shapes.concave_shape;
import vulkyrie.types;
import vulkyrie.physics.collision.shapes.aabb;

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
