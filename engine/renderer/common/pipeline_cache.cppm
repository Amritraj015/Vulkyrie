module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.common.pipeline_cache;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.jobs.parallel_for;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.shader_types;

export namespace Vulkyrie {

    /** @brief One pipeline for `PipelineCache::PreCompile` to build. */
    struct GraphicsPipelineRequest final {
        /** @brief The name that debugging tools show. Must stay valid until `PreCompile` returns. */
        std::string_view DebugName;

        /** @brief What to build. */
        GraphicsPipelineDescriptor Descriptor{};
    };

    /** @brief The pipelines created so far, found by what they were built from.
     *
     * Building a pipeline can take longer than a frame, so build them all before recording starts. While a frame is being recorded, any
     * thread may call `Get`, as long as the pipeline exists. At any other time, only one thread may use the cache.
     * @tparam B The graphics API to use. */
    template <RendererBackend B> class PipelineCache {
    public:
        /** @brief Creates an empty cache. Everything passed in must outlive it.
         * @param context Creates the pipelines.
         * @param shaderCache Finds the shaders that a description names.
         * @param deletionQueue Frees the pipelines. */
        explicit PipelineCache(B::Context &context, ShaderModuleCache<B> &shaderCache, DeletionQueue<B> &deletionQueue) noexcept
            : mContext(context)
            , mShaderCache(shaderCache)
            , mDeletionQueue(deletionQueue) {
        }

        VE_DELETE_MOVE_AND_COPY(PipelineCache);

        /** @brief Hands every pipeline to the deletion queue. */
        ~PipelineCache() {
            for (auto &[descriptor, pipeline] : mGraphicsPipelines) {
                mDeletionQueue.Push(pipeline);
            }

            for (auto &[descriptor, pipeline] : mComputePipelines) {
                mDeletionQueue.Push(pipeline);
            }
        }

        /** @brief Returns a graphics pipeline, building it on the first call. A failure isn't stored, so the next call tries again.
         * @param debugName The name that debugging tools show. Ignored if the pipeline exists.
         * @param descriptor What to build.
         * @returns The pipeline, `ShaderNotFound` if a shader isn't loaded, or why the backend couldn't build it. */
        [[nodiscard]] VE_INLINE std::expected<typename B::Pipeline, StatusCode> Get(std::string_view debugName, const GraphicsPipelineDescriptor &descriptor) {
            if (auto it = mGraphicsPipelines.find(descriptor); mGraphicsPipelines.end() != it) {
                return it->second;
            }

            VASSERT(!mRecording, "Pipeline '{}' must be built before the frame is recorded.", debugName);

            const auto modules = findModules(descriptor);

            if (!modules.has_value()) {
                return std::unexpected(modules.error());
            }

            const auto pipeline = mContext.CreateGraphicsPipeline(debugName, descriptor, modules->Used());

            if (pipeline.has_value()) {
                mGraphicsPipelines.emplace(descriptor, *pipeline);
            }

            return pipeline;
        }

        /** @brief Returns a compute pipeline, building it on the first call. A failure isn't stored, so the next call tries again.
         * @param debugName The name that debugging tools show. Ignored if the pipeline exists.
         * @param descriptor What to build.
         * @returns The pipeline, `ShaderNotFound` if the shader isn't loaded, or why the backend couldn't build it. */
        [[nodiscard]] VE_INLINE std::expected<typename B::Pipeline, StatusCode> Get(std::string_view debugName, const ComputePipelineDescriptor &descriptor) {
            if (auto it = mComputePipelines.find(descriptor); mComputePipelines.end() != it) {
                return it->second;
            }

            VASSERT(!mRecording, "Pipeline '{}' must be built before the frame is recorded.", debugName);

            const auto shaderModule = mShaderCache.Get(descriptor.ComputeShader);

            if (!shaderModule.has_value()) {
                return std::unexpected(shaderModule.error());
            }

            const auto pipeline = mContext.CreateComputePipeline(debugName, descriptor, *shaderModule);

            if (pipeline.has_value()) {
                mComputePipelines.emplace(descriptor, *pipeline);
            }

            return pipeline;
        }

        /** @brief Builds many graphics pipelines at once, on every worker, and returns when all are done. Skips those that exist. One that
         * fails is logged and doesn't stop the others.
         * @param requests The pipelines to build.
         * @returns `Successful` if every pipeline now exists. Otherwise, the status code of one that failed. */
        [[nodiscard]] StatusCode PreCompile(std::span<const GraphicsPipelineRequest> requests) {
            VASSERT(!mRecording, "Pipelines must be built before the frame is recorded.");

            struct Build final {
                const GraphicsPipelineRequest *Request;
                GraphicsModules Modules;
                std::expected<typename B::Pipeline, StatusCode> Pipeline;
            };

            StatusCode status = StatusCode::Successful;

            const auto fail = [&status](const GraphicsPipelineRequest &request, StatusCode error) {
                VERROR("Could not build the pipeline '{}'. Status code: {}.", request.DebugName, std::to_underlying(error));
                status = error;
            };

            std::vector<Build> builds;
            builds.reserve(requests.size());

            for (const GraphicsPipelineRequest &request : requests) {
                if (mGraphicsPipelines.contains(request.Descriptor)) {
                    continue;
                }

                const auto modules = findModules(request.Descriptor);

                if (!modules.has_value()) {
                    fail(request, modules.error());
                    continue;
                }

                builds.push_back(Build{ .Request = &request, .Modules = *modules, .Pipeline = {} });
            }

            // Only the backend's call may run here. Neither cache takes a lock.
            ParallelFor(static_cast<u32>(builds.size()), 1, [this, &builds](u32 index) {
                Build &build = builds[index];
                build.Pipeline = mContext.CreateGraphicsPipeline(build.Request->DebugName, build.Request->Descriptor, build.Modules.Used());
            });

            for (const Build &build : builds) {
                if (!build.Pipeline.has_value()) {
                    fail(*build.Request, build.Pipeline.error());
                    continue;
                }

                // Two requests with the same description build two pipelines. Only the first is kept.
                if (!mGraphicsPipelines.emplace(build.Request->Descriptor, *build.Pipeline).second) {
                    mDeletionQueue.Push(*build.Pipeline);
                }
            }

            return status;
        }

        /** @brief Tells the cache whether a frame is being recorded. Until it ends, building a pipeline stops a Debug build.
         * @param recording True just before recording starts, false once every thread has finished it. */
        VE_INLINE void SetRecording(bool recording) noexcept {
            mRecording = recording;
        }

        [[nodiscard]] bool LoadFromDisk(const std::filesystem::path path);
        [[nodiscard]] bool SaveToDisk(const std::filesystem::path path) const;

        /** @brief Returns the number of pipelines, graphics and compute together. */
        [[nodiscard]] VE_INLINE usize Size() const noexcept {
            return mGraphicsPipelines.size() + mComputePipelines.size();
        }

    private:
        /** @brief The shader modules of one graphics pipeline. */
        struct GraphicsModules final {
            /** @brief One for each shader that a description can name. */
            std::array<typename B::ShaderModule, 6> Modules{};

            /** @brief How many of them the description uses. They come first. */
            usize Count{ 0 };

            /** @brief Returns the modules to pass to the backend. */
            [[nodiscard]] std::span<const typename B::ShaderModule> Used() const noexcept {
                return std::span{ Modules }.first(Count);
            }
        };

        /** @brief Creates the pipelines. */
        typename B::Context &mContext;

        /** @brief Finds the shaders that a description names. */
        ShaderModuleCache<B> &mShaderCache;

        /** @brief Frees the pipelines. */
        DeletionQueue<B> &mDeletionQueue;

        /** @brief The key is the whole description, so two with the same hash still get a pipeline each. */
        std::unordered_map<GraphicsPipelineDescriptor, typename B::Pipeline, PipelineDescriptorHasher> mGraphicsPipelines;

        /** @brief The compute pipelines, stored the same way. */
        std::unordered_map<ComputePipelineDescriptor, typename B::Pipeline, PipelineDescriptorHasher> mComputePipelines;

        /** @brief What `SetRecording` was last given. */
        bool mRecording{ false };

        /** @brief Finds the module of every shader that a description names.
         * @param descriptor The description.
         * @returns The modules, or why one of them couldn't be created. */
        [[nodiscard]] std::expected<GraphicsModules, StatusCode> findModules(const GraphicsPipelineDescriptor &descriptor) {
            // The backend tells the modules apart by this order alone.
            const std::array keys{
                &descriptor.TaskShader,
                &descriptor.MeshShader,
                &descriptor.VertexShader,
                &descriptor.TessellationControlShader,
                &descriptor.TessellationEvaluationShader,
                &descriptor.FragmentShader,
            };

            GraphicsModules modules{};
            static_assert(keys.size() == std::tuple_size_v<decltype(modules.Modules)>);

            for (const ShaderKey *key : keys) {
                if (!key->Valid()) {
                    continue;
                }

                const auto shaderModule = mShaderCache.Get(*key);

                if (!shaderModule.has_value()) {
                    return std::unexpected(shaderModule.error());
                }

                modules.Modules[modules.Count++] = *shaderModule;
            }

            return modules;
        }
    };

} // namespace Vulkyrie
