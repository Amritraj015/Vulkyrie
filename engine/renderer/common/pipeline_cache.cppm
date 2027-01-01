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

    /** @brief A pipeline that `PipelineCache::PreCompile` should build. */
    struct GraphicsPipelineRequest final {
        /** @brief The name that debugging tools show. It must stay valid until `PreCompile` returns. */
        std::string_view DebugName;

        /** @brief The descriptor of the pipeline. */
        GraphicsPipelineDescriptor Descriptor{};
    };

    /** @brief All pipelines that were created so far. Each one is found by its descriptor.
     *
     * Building a pipeline can take longer than a frame, so build all of them before recording starts. While a frame is
     * being recorded, any thread may call `Get` for a pipeline that already exists. At any other time, only one thread
     * may use the cache.
     * @tparam B The graphics API to use. */
    template <RendererBackend B> class PipelineCache {
    public:
        /** @brief Creates an empty cache. All parameters must outlive it.
         * @param context Creates the pipelines.
         * @param shaderCache Provides the shaders that a descriptor names.
         * @param deletionQueue Destroys the pipelines once the GPU has finished with them. */
        explicit PipelineCache(B::Context &context, ShaderModuleCache<B> &shaderCache, DeletionQueue<B> &deletionQueue) noexcept
            : mContext(context)
            , mShaderCache(shaderCache)
            , mDeletionQueue(deletionQueue) {
        }

        VE_DELETE_MOVE_AND_COPY(PipelineCache);

        /** @brief Passes every pipeline to the deletion queue. */
        ~PipelineCache() {
            for (auto &[descriptor, pipeline] : mGraphicsPipelines) {
                mDeletionQueue.Push(pipeline);
            }

            for (auto &[descriptor, pipeline] : mComputePipelines) {
                mDeletionQueue.Push(pipeline);
            }
        }

        /** @brief Returns a graphics pipeline, and builds it if it doesn't exist yet. A failure isn't stored, so the
         * next call tries again.
         * @param debugName The name that debugging tools show. It is ignored if the pipeline already exists.
         * @param descriptor The descriptor of the pipeline.
         * @returns The pipeline, `ShaderNotFound` if a shader isn't loaded, or the backend's error. */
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

        /** @brief Returns a compute pipeline, and builds it if it doesn't exist yet. A failure isn't stored, so the
         * next call tries again.
         * @param debugName The name that debugging tools show. It is ignored if the pipeline already exists.
         * @param descriptor The descriptor of the pipeline.
         * @returns The pipeline, `ShaderNotFound` if the shader isn't loaded, or the backend's error. */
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

        /** @brief Builds several graphics pipelines in parallel on all workers, and returns when all of them are done.
         * Pipelines that already exist are skipped. If one fails, this logs the error and continues with the others.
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

            // Only the call into the backend may run here, because neither of the two caches has a lock.
            ParallelFor(static_cast<u32>(builds.size()), 1, [this, &builds](u32 index) {
                Build &build = builds[index];
                build.Pipeline = mContext.CreateGraphicsPipeline(build.Request->DebugName, build.Request->Descriptor, build.Modules.Used());
            });

            for (const Build &build : builds) {
                if (!build.Pipeline.has_value()) {
                    fail(*build.Request, build.Pipeline.error());
                    continue;
                }

                // If two requests have the same descriptor, two pipelines are built, but only the first one is kept.
                if (!mGraphicsPipelines.emplace(build.Request->Descriptor, *build.Pipeline).second) {
                    mDeletionQueue.Push(*build.Pipeline);
                }
            }

            return status;
        }

        /** @brief Tells the cache whether a frame is being recorded. During that time, building a pipeline triggers an
         * assert in Debug builds.
         * @param recording Pass true just before recording starts, and false once every thread has finished recording.
         */
        VE_INLINE void SetRecording(bool recording) noexcept {
            mRecording = recording;
        }

        /** @brief Returns the number of graphics and compute pipelines. */
        [[nodiscard]] VE_INLINE usize Size() const noexcept {
            return mGraphicsPipelines.size() + mComputePipelines.size();
        }

    private:
        /** @brief The shader modules of one graphics pipeline. */
        struct GraphicsModules final {
            /** @brief The modules, with room for every shader that a descriptor can name. */
            std::array<typename B::ShaderModule, 6> Modules{};

            /** @brief How many modules the descriptor uses. They are at the start of the array. */
            usize Count{ 0 };

            /** @brief Returns the modules in the form that the backend expects. */
            [[nodiscard]] std::span<const typename B::ShaderModule> Used() const noexcept {
                return std::span{ Modules }.first(Count);
            }
        };

        /** @brief Creates the pipelines. */
        typename B::Context &mContext;

        /** @brief Provides the shaders that a descriptor names. */
        ShaderModuleCache<B> &mShaderCache;

        /** @brief Destroys the pipelines. */
        DeletionQueue<B> &mDeletionQueue;

        /** @brief The graphics pipelines. The key is the whole descriptor, so two descriptors with the same hash still
         * get separate pipelines. */
        std::unordered_map<GraphicsPipelineDescriptor, typename B::Pipeline, PipelineDescriptorHasher> mGraphicsPipelines;

        /** @brief The compute pipelines, which are stored in the same way. */
        std::unordered_map<ComputePipelineDescriptor, typename B::Pipeline, PipelineDescriptorHasher> mComputePipelines;

        /** @brief The value that was last passed to `SetRecording`. */
        bool mRecording{ false };

        /** @brief Finds the module of every shader that a descriptor names.
         * @param descriptor The descriptor of the pipeline.
         * @returns The modules, or the reason why one of them couldn't be created. */
        [[nodiscard]] std::expected<GraphicsModules, StatusCode> findModules(const GraphicsPipelineDescriptor &descriptor) {
            // The backend only tells the modules apart by this order.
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
