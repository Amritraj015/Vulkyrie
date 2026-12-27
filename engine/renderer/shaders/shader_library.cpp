module;

module vulkyrie.renderer.shaders.shader_library;

import vulkyrie.core.utilities;
import vulkyrie.renderer.shaders.shader_compiler;

namespace Vulkyrie {

    std::unordered_map<std::string, ShaderBlob> ShaderLibrary::Load(std::span<const std::filesystem::path> shaderPaths) {
        std::vector<std::vector<std::byte>> shaderSources;

        for (const auto &path : shaderPaths) {
            const auto shaderSource = ReadBytesFromFile(path);

            if (shaderSource.has_value()) {

            }
        }

        return {};
    }

}