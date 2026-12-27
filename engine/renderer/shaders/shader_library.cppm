module;

export module vulkyrie.renderer.shaders.shader_library;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.rhi.shader_types;

namespace Vulkyrie {

    class ShaderLibrary final {
    public:
        std::unordered_map<std::string, ShaderBlob> Load(std::span<const std::filesystem::path> shaderPaths);

    private:
        std::unordered_map<std::string, ShaderBlob> mLibrary;
    };

}