module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.collision.shapes.aabb;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief An axis-aligned bounding box (AABB), stored as its minimum and maximum corner. Its edges are parallel to
     * the axes of the space that it is used in, so it can't be rotated. This makes overlap tests between two boxes very
     * cheap. */
    class AABB final {
    public:
        /** @brief Default constructor for AABB. */
        AABB() = default;

        /** @brief Constructs an AABB from the given minimum and maximum corner coordinates.
         * @param minCoordinates The minimum corner of the box (smallest x, y, z values).
         * @param maxCoordinates The maximum corner of the box (largest x, y, z values). */
        AABB(const glm::vec3 &minCoordinates, const glm::vec3 &maxCoordinates);

        /** @brief Default destructor for AABB. */
        ~AABB() = default;

        /** @brief Returns the minimum corner of the AABB. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetMin() const {
            return _minCoordinates;
        }

        /** @brief Sets the minimum corner of the AABB.
         * @param min The new minimum corner coordinates. */
        VE_INLINE void SetMin(const glm::vec3 &min) {
            VASSERT(min.x <= _maxCoordinates.x && min.y <= _maxCoordinates.y && min.z <= _maxCoordinates.z, "New min must not exceed current max.");

            _minCoordinates = min;
        }

        /** @brief Returns the maximum corner of the AABB. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetMax() const {
            return _maxCoordinates;
        }

        /** @brief Sets the maximum corner of the AABB.
         * @param max The new maximum corner coordinates. */
        VE_INLINE void SetMax(const glm::vec3 &max) {
            VASSERT(max.x >= _minCoordinates.x && max.y >= _minCoordinates.y && max.z >= _minCoordinates.z, "New max must not be less than current min.");

            _maxCoordinates = max;
        }

        /** @brief Sets both corners of the AABB. Use this when both corners change, because SetMin() and SetMax() each
         * check their corner against the other one, which would still have its old value.
         * @param min The new minimum corner.
         * @param max The new maximum corner. No component may be smaller than the one of min. */
        VE_INLINE void SetMinMax(const glm::vec3 &min, const glm::vec3 &max) {
            VASSERT(min.x <= max.x && min.y <= max.y && min.z <= max.z, "New min must not exceed new max.");

            _minCoordinates = min;
            _maxCoordinates = max;
        }

        /** @brief Returns the extents of the AABB, which are the lengths of the box along each axis. This is computed as the difference between the max and
         * min coordinates. */
        [[nodiscard]] VE_INLINE glm::vec3 GetExtents() const {
            return _maxCoordinates - _minCoordinates;
        }

        /** @brief Returns the center point of the AABB. */
        [[nodiscard]] VE_INLINE glm::vec3 GetCenter() const {
            return (_minCoordinates + _maxCoordinates) * 0.5f;
        }

        /** @brief Expands the AABB if necessary so that it contains the given point.
         * @param point The world-space point to include within the AABB. */
        VE_INLINE void Encapsulate(const glm::vec3 &point) {
            _minCoordinates = glm::min(_minCoordinates, point);
            _maxCoordinates = glm::max(_maxCoordinates, point);
        }

        /** @brief Grows the AABB uniformly by subtracting the inflation from the min corner and adding it to the max corner.
         * @param inflation The amount to expand along each axis. */
        VE_INLINE void Inflate(const glm::vec3 &inflation) {
            _minCoordinates -= inflation;
            _maxCoordinates += inflation;

            VASSERT(_minCoordinates.x <= _maxCoordinates.x && _minCoordinates.y <= _maxCoordinates.y && _minCoordinates.z <= _maxCoordinates.z,
                    "Inflation resulted in min exceeding max.");
        }

        /** @brief Scales the AABB relative to the world origin by multiplying both corners by the given scale factors.
         * @param scale The scale factors for each axis. Must be positive. */
        VE_INLINE void Scale(const glm::vec3 &scale) {
            VASSERT(scale.x > 0 && scale.y > 0 && scale.z > 0, "Scale factors must be positive.");

            _minCoordinates = _minCoordinates * scale;
            _maxCoordinates = _maxCoordinates * scale;
        }

        /** @brief Tests whether this AABB overlaps or touches another AABB using the separating axis theorem.
         * @param other The other AABB to test against.
         * @returns True if the two AABBs overlap or touch, false otherwise. */
        [[nodiscard]] VE_INLINE bool CollidesWith(const AABB &other) const {
            if (_maxCoordinates.x < other._minCoordinates.x || other._maxCoordinates.x < _minCoordinates.x) return false;
            if (_maxCoordinates.y < other._minCoordinates.y || other._maxCoordinates.y < _minCoordinates.y) return false;
            if (_maxCoordinates.z < other._minCoordinates.z || other._maxCoordinates.z < _minCoordinates.z) return false;

            return true;
        }

        /** @brief Computes the volume of the AABB.
         * @returns The volume of the box. */
        [[nodiscard]] VE_INLINE f32 GetVolume() const {
            glm::vec3 extents = _maxCoordinates - _minCoordinates;
            return extents.x * extents.y * extents.z;
        }

        /** @brief Tests whether a point is inside this AABB or on its surface.
         * @param point The point to test. It must be in the same space as the box.
         * @param epsilon How far outside of the box the point may be and still count as inside. It makes up for
         * rounding errors when the point is close to the surface. The default is the machine epsilon of f32.
         * @returns True if the box contains the point, false otherwise. */
        [[nodiscard]] VE_INLINE bool Contains(const glm::vec3 &point, f32 epsilon = std::numeric_limits<f32>::epsilon()) const {
            return (point.x >= _minCoordinates.x - epsilon && point.x <= _maxCoordinates.x + epsilon) &&
                   (point.y >= _minCoordinates.y - epsilon && point.y <= _maxCoordinates.y + epsilon) &&
                   (point.z >= _minCoordinates.z - epsilon && point.z <= _maxCoordinates.z + epsilon);
        }

        /** @brief Tests whether this AABB completely contains another AABB, meaning that the other box is entirely inside or on the surface of this box.
         * @param other The other AABB to test for containment.
         * @returns True if this AABB contains the other AABB, false otherwise. */
        [[nodiscard]] VE_INLINE bool Contains(const AABB &other) const {
            return (other._minCoordinates.x >= _minCoordinates.x && other._maxCoordinates.x <= _maxCoordinates.x) &&
                   (other._minCoordinates.y >= _minCoordinates.y && other._maxCoordinates.y <= _maxCoordinates.y) &&
                   (other._minCoordinates.z >= _minCoordinates.z && other._maxCoordinates.z <= _maxCoordinates.z);
        }

        /** @brief Expands this AABB to encompass the volume of another AABB. The resulting AABB will be the smallest box that contains both the original
         * and the other AABB.
         * @param other The other AABB to merge with. */
        VE_INLINE void MergeWithAABB(const AABB &other) {
            _minCoordinates = glm::min(_minCoordinates, other._minCoordinates);
            _maxCoordinates = glm::max(_maxCoordinates, other._maxCoordinates);
        }

        /** @brief Sets this AABB to the smallest box that contains both given AABBs. The current bounds of this AABB
         * are replaced. To include them, use MergeWithAABB().
         * @param first The first AABB to merge.
         * @param second The second AABB to merge. */
        VE_INLINE void MergeTwoAABBs(const AABB &first, const AABB &second) {
            _minCoordinates = glm::min(first._minCoordinates, second._minCoordinates);
            _maxCoordinates = glm::max(first._maxCoordinates, second._maxCoordinates);
        }

        /** @brief Returns the smallest box that contains both given AABBs.
         * @param first The first AABB to merge.
         * @param second The second AABB to merge.
         * @returns A new AABB that contains both given AABBs. */
        [[nodiscard]] VE_INLINE static AABB With(const AABB &first, const AABB &second) {
            return AABB(glm::min(first._minCoordinates, second._minCoordinates), glm::max(first._maxCoordinates, second._maxCoordinates));
        }

    private:
        /** @brief The world-space coordinates of the minimum corner of the AABB, representing the smallest x, y, and z values of the box.
         * This point is diagonally opposite to the maximum corner and defines the extent of the box along each axis. */
        glm::vec3 _minCoordinates;

        /** @brief The world-space coordinates of the maximum corner of the AABB, representing the largest x, y, and z values of the box.
         * This point is diagonally opposite to the minimum corner and defines the extent of the box along each axis. */
        glm::vec3 _maxCoordinates;
    };

} // namespace Vulkyrie
