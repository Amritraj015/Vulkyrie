module;

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/noise.hpp>

module vulkyrie.core.noise_generator;

namespace Vulkyrie {
    std::vector<f32> GeneratePerlinNoiseMap(const NoiseMapSpecification &specification) {
        // Extract and validate specification parameters.
        const size_t width = specification.MapWidth;
        const size_t height = specification.MapHeight;
        const i32 rawOctaves = specification.Octaves;
        const size_t octaves = static_cast<size_t>(std::max(1, rawOctaves));       // Ensure at least 1 octave.
        const f32 persistence = std::clamp(specification.Persistence, 0.0f, 1.0f); // Controls amplitude decay (0-1 range).
        const f32 lacunarity = std::max(specification.Lacunarity, 1.0f);           // Controls frequency growth (must be >= 1.0).
        const f32 halfWidth = static_cast<f32>(width) / 2.0f;
        const f32 halfHeight = static_cast<f32>(height) / 2.0f;
        const f32 invScale = 1.0f / std::max(specification.Scale, 0.0001f); // Pre-compute inverse for performance.
        glm::vec2 offset = glm::mod(specification.Offset, 100000.0f);

        // Track min/max for local normalization.
        f32 maxNoiseHeight = std::numeric_limits<f32>::lowest();
        f32 minNoiseHeight = std::numeric_limits<f32>::max();

        // Allocate the noise map.
        std::vector<f32> noiseMap(width * height);

        // Generate random octave offsets for each octave (deterministic based on seed).
        // Each octave gets a unique offset to create variation in the noise pattern.
        std::mt19937 prng(specification.Seed);
        std::uniform_real_distribution<f32> dist(-100000.0f, 100000.0f);
        std::vector<glm::vec2> octaveOffsets(octaves);
        for (size_t i = 0; i < octaves; ++i) {
            octaveOffsets[i] = glm::vec2(dist(prng), dist(prng));
        }

        // Generate the Perlin noise map by combining multiple octaves.
        for (size_t y = 0; y < height; ++y) {
            const size_t row = y * width;

            for (size_t x = 0; x < width; ++x) {
                f32 amplitude = 1.0f;
                f32 frequency = 1.0f;
                f32 noiseHeight = 0.0f;

                const auto baseX = (static_cast<f32>(x) - halfWidth) * invScale;
                const auto baseY = (static_cast<f32>(y) - halfHeight) * invScale;

                // Combine octaves: higher frequencies add fine details, amplitudes control their strength.
                for (size_t i = 0; i < octaves; ++i) {
                    // Apply transformations in correct order: center → scale → frequency → offset.
                    // This ensures zoom/scale works properly before adding the random offset.
                    const f32 sampleX = baseX * frequency + octaveOffsets[i].x + offset.x;
                    const f32 sampleY = baseY * frequency + octaveOffsets[i].y + offset.y;

                    // Sample Perlin noise (glm::perlin returns values in [-1, 1]).
                    const f32 perlinValue = glm::perlin(glm::vec2(sampleX, sampleY));

                    noiseHeight += perlinValue * amplitude;

                    // Decrease amplitude and increase frequency for next octave.
                    amplitude *= persistence;
                    frequency *= lacunarity;
                }

                // Track min and max for normalization.
                minNoiseHeight = std::min(minNoiseHeight, noiseHeight);
                maxNoiseHeight = std::max(maxNoiseHeight, noiseHeight);

                noiseMap[row + x] = noiseHeight;
            }
        }

        // Normalize the noise map to [0, 1] range using local min/max values.
        const f32 range = maxNoiseHeight - minNoiseHeight;
        if (range > 0.0f) {
            for (f32 &value : noiseMap) {
                value = (value - minNoiseHeight) / range;
            }
        }

        return noiseMap;
    }

} // namespace Vulkyrie
