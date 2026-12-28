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

    /** @brief The shader modules created so far, found by key. Only one thread may use it at a time.
     * @tparam B The graphics API to use. */
    template <RendererBackend B> class ShaderModuleCache {
    public:
        /** @brief Creates an empty cache. Everything passed in must outlive it.
         * @param context Creates the modules.
         * @param library Holds the compiled shaders. The modules point at its entry point names.
         * @param deletionQueue Frees the modules. */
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

        /** @brief Returns the module of a shader, creating it on the first call. A failure isn't stored, so the next call tries again.
         * @param key The shader, as `ShaderLibrary::Find` gives it.
         * @returns The module, `ShaderNotFound` if the library has no such shader, or why the backend couldn't create it. */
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

        /** @brief Hands every module to the deletion queue and forgets them. */
        VE_INLINE void Clear() {
            for (auto &[k, m] : mModules) {
                mDeletionQueue.Push(m);
            }

            mModules.clear();
        }

    private:
        /** @brief Holds the compiled shaders. */
        const ShaderLibrary &mLibrary;

        /** @brief Creates the modules. */
        B::Context &mContext;

        /** @brief Frees the modules. */
        DeletionQueue<B> &mDeletionQueue;

        /** @brief Holds `ShaderKey` -> module. */
        std::unordered_map<ShaderKey, typename B::ShaderModule, ShaderKeyHasher> mModules;
    };

} // namespace Vulkyrie
