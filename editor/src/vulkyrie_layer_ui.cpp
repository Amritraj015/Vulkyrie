module;

module editor.vulkyrie_layer_ui;

import vulkyrie;

namespace Vulkyrie::Editor {

    void VulkyrieLayerUI::OnAttached() {
    }

    void VulkyrieLayerUI::OnUpdate(Timestep deltaTime) {
    }

    void VulkyrieLayerUI::OnEvent(Event &event) {
        EventDispatcher dispatcher(event);

        dispatcher.Dispatch<KeyPressedEvent>([](KeyPressedEvent &event) {
            if (event.KeyCode == KeyCode::Escape) {
                Application::GetSingleton().Stop();
                return true;
            }

            return false;
        });
    }

    void VulkyrieLayerUI::OnDetached() {
    }

} // namespace Vulkyrie::Editor
