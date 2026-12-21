module;

#include <concepts>
#include <type_traits>

export module vulkyrie.events.event_dispatcher;

import vulkyrie.events.event;

export namespace Vulkyrie {

    class EventDispatcher {
    public:
        explicit EventDispatcher(Event &event)
            : mEvent(event) {
        }

        /** Dispatches the event to the provided function if the event type matches.
         * @tparam T The type of the event to dispatch.
         * @tparam F The type of the function to call if the event type matches.
         * @param[in] func The function to call if the event type matches.
         * @returns True if the event was dispatched, false otherwise.
         */
        template <typename T, typename F>
            requires std::derived_from<T, Event> && std::is_invocable_r_v<bool, F, T &>
        bool Dispatch(F &&func) {
            if (mEvent.GetEventType() == T::GetStaticEventType() && !mEvent.Handled) {
                mEvent.Handled |= func(static_cast<T &>(mEvent));

                return true;
            }

            return false;
        }

    private:
        Event &mEvent;
    };

} // namespace Vulkyrie
