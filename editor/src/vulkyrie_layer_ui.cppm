export module editor.vulkyrie_layer_ui;

import vulkyrie;

export namespace Vulkyrie::Editor {
    using namespace Vulkyrie;

    class VulkyrieLayerUI final : public Layer {
    public:
        ~VulkyrieLayerUI() override = default;

        void OnAttached() override;
        void OnDetached() override;
        void OnUpdate(Timestep deltaTime) override;
        void OnEvent(Event &event) override;
    };
} // namespace Vulkyrie::Editor
