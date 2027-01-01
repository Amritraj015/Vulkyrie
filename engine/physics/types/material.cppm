module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.types.material;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The surface of a collider (friction and restitution) and its density, from which the mass is computed. */
    class Material final {
    public:
        /** @brief Creates a material.
         * @param frictionCoefficient The resistance to sliding. It can't be negative.
         * @param restitutionCoefficient The part of the speed that is left after a bounce, between 0 (no bounce) and 1
         * (perfectly elastic).
         * @param density The mass per volume. It must be greater than 0. */
        Material(f32 frictionCoefficient, f32 restitutionCoefficient, f32 density = 1.0f);

        /** @brief Destroys the material. */
        ~Material() = default;

        /** @brief Returns the square root of the friction coefficient. The contact solver multiplies the square roots
         * of two materials to get the friction between them, so storing it saves a square root for each contact.
         * @returns The square root of the friction coefficient. */
        [[nodiscard]] VE_INLINE f32 GetFrictionCoefficientSquareRoot() const {
            return _frictionCoefficientSquareRoot;
        }

        /** @brief Returns the friction coefficient, which is the resistance to sliding.
         * @returns The friction coefficient. */
        [[nodiscard]] VE_INLINE f32 GetFrictionCoefficient() const {
            return _frictionCoefficientSquareRoot * _frictionCoefficientSquareRoot;
        }

        /** @brief Sets the friction coefficient, which is the resistance to sliding.
         * @param frictionCoefficient The new value. It can't be negative. */
        VE_INLINE void SetFrictionCoefficient(f32 frictionCoefficient) {
            VASSERT(frictionCoefficient >= 0.0f, "Friction coefficient must be non-negative.");

            _frictionCoefficientSquareRoot = std::sqrt(frictionCoefficient);
        }

        /** @brief Returns the restitution coefficient, which is the part of the speed that is left after a bounce.
         * @returns The value between 0 (no bounce) and 1 (perfectly elastic). */
        [[nodiscard]] VE_INLINE f32 GetRestitutionCoefficient() const {
            return _restitutionCoefficient;
        }

        /** @brief Sets the restitution coefficient, which is the part of the speed that is left after a bounce.
         * @param restitutionCoefficient The new value between 0 (no bounce) and 1 (perfectly elastic). */
        VE_INLINE void SetRestitutionCoefficient(f32 restitutionCoefficient) {
            VASSERT(restitutionCoefficient >= 0.0f && restitutionCoefficient <= 1.0f, "Restitution coefficient must be in the range [0, 1].");

            _restitutionCoefficient = restitutionCoefficient;
        }

        /** @brief Returns the density, which is the mass per volume.
         * @returns The density. */
        [[nodiscard]] VE_INLINE f32 GetDensity() const {
            return _density;
        }

        /** @brief Sets the density, which is the mass per volume. The mass of bodies that already use this material
         * doesn't change until it is computed again.
         * @param density The new value. It must be greater than 0. */
        VE_INLINE void SetDensity(f32 density) {
            VASSERT(density > 0.0f, "Density must be a positive value.");

            _density = density;
        }

    private:
        /** @brief The square root of the friction coefficient, see GetFrictionCoefficientSquareRoot(). */
        f32 _frictionCoefficientSquareRoot;

        /** @brief The part of the speed that is left after a bounce, between 0 and 1. */
        f32 _restitutionCoefficient;

        /** @brief The mass per volume. */
        f32 _density;
    };

} // namespace Vulkyrie
