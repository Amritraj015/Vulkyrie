module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.common.shader_module_cache;

import std;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.rhi.shader_types;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.shaders.shader_library;

export namespace Vulkyrie {

    /** @brief All shader modules that were created so far. Each one is found by its key. Only one thread may use the
     * cache at a time.
     * @tparam B The graphics API to use. */
    template <RendererBackend B> class ShaderModuleCache {
    public:
        /** @brief Creates an empty cache. All parameters must outlive it.
         * @param context Creates the modules.
         * @param library Contains the compiled shaders. The modules point to the names of their entry points.
         * @param deletionQueue Destroys the modules once the GPU has finished with them. */
        ShaderModuleCache(typename B::Context &context, const ShaderLibrary &library, DeletionQueue<B> &deletionQueue) noexcept
            : mLibrary(library)
            , mContext(context)
            , mDeletionQueue(deletionQueue) {
        }

        VE_DELETE_MOVE_AND_COPY(ShaderModuleCache);

        /** @brief Calls `Clear`. */
        ~ShaderModuleCache() {
            Clear();
        }

        /** @brief Returns the module of a shader, and creates it if it doesn't exist yet. A failure isn't stored, so
         * the next call tries again.
         * @param key The key of the shader, which `ShaderLibrary::Find` provides.
         * @returns The module, `ShaderNotFound` if the library doesn't have the shader, or the backend's error. */
        [[nodiscard]] VE_INLINE std::expected<typename B::ShaderModule, StatusCode> Get(const ShaderKey &key) {
            if (auto it = mModules.find(key); mModules.end() != it) {
                return it->second;
            }

            const ShaderEntry *entry = mLibrary.Find(key);

            if (nullptr == entry) {
                return std::unexpected(StatusCode::ShaderNotFound);
            }

            auto expectedShaderModule = mContext.CreateShaderModule(entry->Blob.EntryPoint, entry->Blob);

            if (!expectedShaderModule.has_value()) {
                return std::unexpected(expectedShaderModule.error());
            }

            mModules.emplace(key, *expectedShaderModule);

            return *expectedShaderModule;
        }

        /** @brief Returns the number of modules. */
        [[nodiscard]] VE_INLINE usize Size() const {
            return mModules.size();
        }

        /** @brief Passes every module to the deletion queue and empties the cache. */
        VE_INLINE void Clear() {
            for (auto &[k, m] : mModules) {
                mDeletionQueue.Push(m);
            }

            mModules.clear();
        }

    private:
        /** @brief Contains the compiled shaders. */
        const ShaderLibrary &mLibrary;

        /** @brief Creates the modules. */
        B::Context &mContext;

        /** @brief Destroys the modules. */
        DeletionQueue<B> &mDeletionQueue;

        /** @brief The modules, with the `ShaderKey` as the key. */
        std::unordered_map<ShaderKey, typename B::ShaderModule, ShaderKeyHasher> mModules;
    };

} // namespace Vulkyrie
