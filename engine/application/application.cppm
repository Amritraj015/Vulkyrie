module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.application.application;

import std;
import vulkyrie.application.command_line_args;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;

export import :engine;
export import :layer;
export import :layer_stack;

// These modules are private. Nothing in them is exported.
export import :internal.device_creation_info;
export import :internal.engine_arguments;

export namespace Vulkyrie {

    /** @brief A program that runs on the engine, such as a game or the editor. It holds the layers that the engine
     * calls every frame.
     *
     * The engine creates it after the window and the renderer have started, and destroys it before them. Its
     * constructor is the place to push the first layers and to create everything that they share. */
    class Application {
    public:
        Application() = default;

        VE_DELETE_MOVE_AND_COPY(Application);

        virtual ~Application() = default;

        /** @brief Pushes a new layer onto the layer stack. It is attached at the start of the next frame.
         * @tparam TLayer The type of layer to push.
         * @param args Arguments to forward to the layer's constructor.
         */
        template <typename TLayer, typename... TArgs>
            requires std::derived_from<TLayer, Layer>
        void PushLayer(TArgs &&...args) {
            mLayers.QueuePushLayerOperation<TLayer>(std::forward<TArgs>(args)...);
        }

        /** @brief Pushes a new overlay onto the layer stack. It is attached at the start of the next frame.
         * @tparam TLayer The type of overlay to push.
         * @param args Arguments to forward to the overlay's constructor.
         */
        template <typename TLayer, typename... TArgs>
            requires std::derived_from<TLayer, Layer>
        void PushOverlay(TArgs &&...args) {
            mLayers.QueuePushOverlayOperation<TLayer>(std::forward<TArgs>(args)...);
        }

        /** @brief Pops a layer from the layer stack.
         * @tparam TLayer The type of layer to pop.
         */
        template <typename TLayer>
            requires std::derived_from<TLayer, Layer>
        void PopLayer() {
            return mLayers.QueuePopLayerOperation<TLayer>();
        }

        /** @brief Pops an overlay from the layer stack.
         * @tparam TLayer The type of overlay to pop.
         */
        template <typename TLayer>
            requires std::derived_from<TLayer, Layer>
        void PopOverlay() {
            return mLayers.QueuePopOverlayOperation<TLayer>();
        }

        /** @brief Suspends a layer in the layer stack.
         * @tparam TLayer The type of layer to suspend.
         */
        template <typename TLayer>
            requires(std::derived_from<TLayer, Layer>)
        void SuspendLayer() {
            return mLayers.QueueSuspendLayerOperation<TLayer>();
        }

        /** @brief Resumes a suspended layer in the layer stack.
         * @tparam TLayer The type of layer to resume.
         */
        template <typename TLayer>
            requires(std::derived_from<TLayer, Layer>)
        void ResumeLayer() {
            return mLayers.QueueResumeLayerOperation<TLayer>();
        }

        /** @brief Checks if a layer of the specified type exists in the active or suspended layer stack.
         * @tparam TLayer The type of layer to check for.
         * @returns True if the layer exists, false otherwise.
         */
        template <typename TLayer>
            requires std::derived_from<TLayer, Layer>
        [[nodiscard]] bool HasLayer() const {
            return mLayers.HasLayer<TLayer>();
        }

        /** @brief Gets a layer of the specified type from the layer stack.
         * @tparam TLayer The type of layer to get.
         * @returns A pointer to the layer if found, nullptr otherwise.
         */
        template <typename TLayer>
            requires(std::derived_from<TLayer, Layer>)
        [[nodiscard]] const TLayer *GetLayer() {
            return mLayers.GetActiveLayer<TLayer>();
        }

    private:
        // The engine calls the layers every frame, and destroys them first when the program ends.
        friend class Engine;

        /** @brief The layers of the application. */
        LayerStack mLayers;
    };

    /** @brief What the engine needs to know about an app before it starts. */
    struct ApplicationDescription final {
        /** @brief The settings that the engine starts with. The engine's own command line arguments override them. */
        ApplicationSettings Settings;

        /** @brief Creates the application. The engine calls it once, after the window and the renderer have started. If
         * it is empty or returns null, the program ends with `StatusCode::InvalidApplication`, or with the failure that
         * was passed to `Engine::Stop`. */
        std::move_only_function<Scope<Application>()> Create;
    };

} // namespace Vulkyrie

// Each app defines this function outside of this module. `extern "C++"` attaches the declaration to the global module,
// because otherwise the definition wouldn't link.
/** @brief Describes the app. Every program that uses `Engine` must define this function, and `Engine::Run` calls it
 * once, before anything else.
 * @param commandLineArgs The program's arguments. Take the app's own arguments here. Use them for the settings, or pass
 * them on to the application through `ApplicationDescription::Create`. If an unknown argument is left afterwards, the
 * program ends with `StatusCode::InvalidCommandLineArgs` before a window opens.
 * @returns The settings of the app, and the function that creates it.
 */
export extern "C++" Vulkyrie::ApplicationDescription DescribeApplication(Vulkyrie::CommandLineArgs &commandLineArgs);
