module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.shaders.shader_library;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.rhi.shader_types;

export namespace Vulkyrie {

    /** @brief One entry point of a loaded shader file. */
    struct ShaderEntry final {
        /** @brief What a shader module is created from. Points into the library that loaded it. */
        ShaderBlob Blob;

        /** @brief What identifies the shader. Changes when the file's bytes do. */
        ShaderKey Key;
    };

    /** @brief The compiled shaders, found by name. */
    class ShaderLibrary final {
    public:
        /** @brief Creates an empty library. */
        ShaderLibrary() = default;

        VE_DELETE_MOVE_AND_COPY(ShaderLibrary);

        /** @brief Loads every SPIR-V shader (`.spv`) in a directory. Call it once. If a file is bad, the shaders loaded before it stay.
         * @param directory The directory to load from. Its subdirectories are skipped.
         * @returns `Successful`, `FailedToLoadSpirvShaders` if the directory or a file can't be read, `FailedToReflectSpirvShader` if a file isn't a valid
         * shader, or `ShaderLibraryAlreadyLoaded` if the library already holds shaders, which it keeps. */
        [[nodiscard]] StatusCode Load(const std::filesystem::path &directory);

        /** @brief Finds a loaded shader by its name.
         * @param name The name of the shader to find.
         * @returns The shader, or null if no loaded shader has that name. */
        [[nodiscard]] const ShaderEntry *Find(const std::string &name) const;

        /** @brief Finds a loaded shader by its key.
         * @param key The key of the shader to find.
         * @returns The shader, or null if no loaded shader has that key. */
        [[nodiscard]] const ShaderEntry *Find(const ShaderKey &key) const;

    private:
        /** @brief The contents of every loaded file. The blobs point into them. */
        std::vector<std::vector<std::byte>> mFileBytes;

        /** @brief Holds `"{shaderFileName}.{entryPointName}"` -> `ShaderEntry`. */
        std::unordered_map<std::string, ShaderEntry> mLibrary;

        /** @brief Holds `ShaderKey` -> `ShaderEntry`. Points into `mLibrary`. */
        std::unordered_map<ShaderKey, const ShaderEntry *, ShaderKeyHasher> mEntriesByKey;
    };

} // namespace Vulkyrie
