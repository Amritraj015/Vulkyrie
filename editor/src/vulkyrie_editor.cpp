module editor.vulkyrie_editor;

import vulkyrie;
import editor.vulkyrie_layer_ui;

namespace Vulkyrie::Editor {

    VulkyrieEditor::VulkyrieEditor(const ApplicationSettings &settings)
        : Application(settings) {
        PushOverlay<VulkyrieLayerUI>();
    }

} // namespace Vulkyrie::Editor
