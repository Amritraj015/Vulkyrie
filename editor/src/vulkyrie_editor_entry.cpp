import vulkyrie;
import editor.vulkyrie_editor;

using namespace Vulkyrie;

Application *CreateApplication() {
    const Vulkyrie::ApplicationInfo appInfo{
        .Name = "Vulkyrie Editor",
        .Version = { 1, 0, 0 },
    };

    const ApplicationSettings settings = {
        .GeneralSettings = appInfo,
        .GraphicsSettings = {
            .ValidationSettings = {},
            .WindowDimensions = Extent2D{ 1500, 800 },
            .API = GraphicsAPI::Vulkan,
            .EnableVSync = false,
        },
    };

    return new Vulkyrie::Editor::VulkyrieEditor(settings);
}
