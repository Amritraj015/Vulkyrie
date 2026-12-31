export module editor.vulkyrie_editor;

import vulkyrie;

export namespace Vulkyrie::Editor {

    /** @brief The editor. Its layers do the work. */
    class VulkyrieEditor final : public Application {
    public:
        /** @brief Pushes the editor's layers. */
        VulkyrieEditor();
    };

} // namespace Vulkyrie::Editor
