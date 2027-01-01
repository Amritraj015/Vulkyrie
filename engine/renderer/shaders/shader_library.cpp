module;

#include "vulkyrie_macros.hpp"
#include <spirv_reflect.h>

module vulkyrie.renderer.shaders.shader_library;

import vulkyrie.core.logger;
import vulkyrie.core.utilities;
import vulkyrie.core.types;
import vulkyrie.core.utilities.hash_builder;

namespace Vulkyrie {

    namespace {

        [[nodiscard]] VE_INLINE constexpr ShaderStage ToShaderStage(SpvReflectShaderStageFlagBits stages) noexcept {

            switch (stages) {
                case SPV_REFLECT_SHADER_STAGE_VERTEX_BIT:
                    return ShaderStage::Vertex;
                case SPV_REFLECT_SHADER_STAGE_TESSELLATION_CONTROL_BIT:
                    return ShaderStage::TessellationControl;
                case SPV_REFLECT_SHADER_STAGE_TESSELLATION_EVALUATION_BIT:
                    return ShaderStage::TessellationEvaluation;
                case SPV_REFLECT_SHADER_STAGE_GEOMETRY_BIT:
                    return ShaderStage::Geometry;
                case SPV_REFLECT_SHADER_STAGE_FRAGMENT_BIT:
                    return ShaderStage::Fragment;
                case SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT:
                    return ShaderStage::Compute;
                case SPV_REFLECT_SHADER_STAGE_TASK_BIT_NV:
                    return ShaderStage::Task;
                case SPV_REFLECT_SHADER_STAGE_MESH_BIT_NV:
                    return ShaderStage::Mesh;
                case SPV_REFLECT_SHADER_STAGE_RAYGEN_BIT_KHR:
                case SPV_REFLECT_SHADER_STAGE_ANY_HIT_BIT_KHR:
                case SPV_REFLECT_SHADER_STAGE_CLOSEST_HIT_BIT_KHR:
                case SPV_REFLECT_SHADER_STAGE_MISS_BIT_KHR:
                case SPV_REFLECT_SHADER_STAGE_INTERSECTION_BIT_KHR:
                case SPV_REFLECT_SHADER_STAGE_CALLABLE_BIT_KHR:
                    return ShaderStage::RayTracing;
            }

            return ShaderStage::None;
        }

    } // namespace

    StatusCode ShaderLibrary::Load(const std::filesystem::path &directory) {
        // Loading again would free the bytes that the blobs from `Find` still point to.
        if (!mFileBytes.empty()) {
            VWARN("ShaderLibrary::Load was called again. The shaders are already loaded.");
            return StatusCode::ShaderLibraryAlreadyLoaded;
        }

        std::error_code error;

        for (const auto &entry : std::filesystem::directory_iterator(directory, error)) {
            if (!entry.is_regular_file() || entry.path().extension() != ".spv") {
                continue;
            }

            auto optionalBytes = ReadBytesFromFile(entry.path());

            // A SPIR-V header has 20 bytes. spirv-reflect reads a part of it even if it rejects the size, so an empty
            // file would crash it.
            if (!optionalBytes.has_value() || 20 > optionalBytes->size()) {
                return StatusCode::FailedToLoadSpirvShaders;
            }

            SpvReflectShaderModule module{};

            // With `NO_COPY`, the names of the entry points point to the bytes of the file. Otherwise, they would be
            // freed together with `module`, while the blobs still use them.
            const SpvReflectResult reflectResult =
                spvReflectCreateShaderModule2(SPV_REFLECT_MODULE_FLAG_NO_COPY, optionalBytes->size(), optionalBytes->data(), &module);

            if (SPV_REFLECT_RESULT_SUCCESS != reflectResult) {
                return StatusCode::FailedToReflectSpirvShader;
            }

            // Moving the vector doesn't move its bytes, so the names stay valid.
            const std::span<const std::byte> bytes = mFileBytes.emplace_back(std::move(*optionalBytes));
            const std::string filename = entry.path().stem().string();

            for (u32 i = 0; i < module.entry_point_count; ++i) {
                const SpvReflectEntryPoint &entryPoint = module.entry_points[i];
                const std::string_view entryPointName = entryPoint.name;

                const SpvReflectShaderStageFlagBits stageFlags = entryPoint.shader_stage;
                const ShaderStage shaderStage = ToShaderStage(stageFlags);

                if (ShaderStage::None == shaderStage) {
                    spvReflectDestroyShaderModule(&module);

                    return StatusCode::FailedToReflectSpirvShader;
                }

                const HashBuilder::Hash hash = HashBuilder{}.Bytes(bytes).String(entryPointName.data()).Finish();

                const ShaderEntry entry{
                    .Blob = ShaderBlob{ .Bytes = bytes, .Stage = shaderStage, .EntryPoint = entryPointName.data() },
                    .Key = ShaderKey{ .SourceHash = hash, .ShaderStage = shaderStage, .ShaderTarget = ShaderTarget::SpirV },
                };

                const auto [it, inserted] = mLibrary.emplace(std::format("{}.{}", filename, entryPointName), entry);
                mEntriesByKey.emplace(it->second.Key, &it->second);
            }

            spvReflectDestroyShaderModule(&module);
        }

        return error ? StatusCode::FailedToLoadSpirvShaders : StatusCode::Successful;
    }

    const ShaderEntry *ShaderLibrary::Find(const std::string &name) const {
        const auto it = mLibrary.find(name);

        return mLibrary.end() == it ? nullptr : &it->second;
    }

    const ShaderEntry *ShaderLibrary::Find(const ShaderKey &key) const {
        const auto it = mEntriesByKey.find(key);

        return mEntriesByKey.end() == it ? nullptr : it->second;
    }

} // namespace Vulkyrie
