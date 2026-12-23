module;

export module vulkyrie.renderer.geometry.mesh;

import std;
import vulkyrie.core.types;

export namespace Vulkyrie {

    struct Mesh final {
        std::vector<f32> Vertices;
        std::vector<u32> Indices;
    };

} // namespace Vulkyrie
