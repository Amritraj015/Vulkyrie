module editor.vulkyrie_editor;

import vulkyrie;
import editor.vulkyrie_layer_ui;

namespace Vulkyrie::Editor {

    VulkyrieEditor::VulkyrieEditor() {
        PushOverlay<VulkyrieLayerUI>();
    }

} // namespace Vulkyrie::Editor
