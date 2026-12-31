module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.application.application:layer;

import vulkyrie.core.time_step;
import vulkyrie.core.utilities.uuid;
import vulkyrie.platform.events.event;

export namespace Vulkyrie {

    /** @brief Base class representing a layer: a part of an application, such as its UI, that the engine calls every frame. */
    class Layer {
    public:
        /** @brief Default destructor for the Layer. */
        virtual ~Layer() = default;

        /** @brief Called when the layer is attached to the application's layer stack. */
        virtual void OnAttached() {
        }

        /** @brief Called when the layer is detached from the application's layer stack, and when the program ends for any reason, a lost GPU
         * included. Save here what must not be lost. */
        virtual void OnDetached() {
        }

        /** @brief Called when the layer is re-attached to the application's layer stack after being suspended. */
        virtual void OnResumed() {
        }

        /** @brief Called when the layer is suspended (temporarily deactivated). */
        virtual void OnSuspended() {
        }

        /** @brief Called every frame to update the layer.
         * @param deltaTime The time elapsed since the last frame.
         */
        virtual void OnUpdate([[maybe_unused]] Timestep deltaTime) {
        }

        /** @brief Called when an event is dispatched to the layer.
         * @param event The event to handle. Set `Handled` to keep it from the layers below and from the engine: a layer that does so with a
         * `WindowClosedEvent` keeps the window open, for example to ask about unsaved changes first.
         */
        virtual void OnEvent([[maybe_unused]] Event &event) {
        }

        /** @brief Gets the unique identifier of the layer.
         * @returns The UUID of the layer.
         */
        [[nodiscard]] VE_INLINE const UUID &GetLayerID() const {
            return _id;
        }

    protected:
        /** @brief Unique identifier for the layer. */
        UUID _id{};
    };
} // namespace Vulkyrie
