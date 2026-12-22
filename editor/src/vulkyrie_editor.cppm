export module editor.vulkyrie_editor;

import vulkyrie;

export namespace Vulkyrie::Editor {

    class VulkyrieEditor : public Application {
    public:
        VulkyrieEditor(const ApplicationSettings &settings);
        ~VulkyrieEditor() override = default;
    };

} // namespace Vulkyrie::Editor
