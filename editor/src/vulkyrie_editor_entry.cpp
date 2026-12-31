import vulkyrie;
import editor.vulkyrie_editor;

using namespace Vulkyrie;

ApplicationDescription DescribeApplication([[maybe_unused]] CommandLineArgs &commandLineArgs) {
    return {
        .Settings = {
            .GeneralSettings = { .Name = "Vulkyrie Editor", .Version = { 1, 0, 0 } },
            .GraphicsSettings = { .WindowDimensions = Extent2D{ 1500, 800 } },
        },
        .Create = [] { return CreateScope<Editor::VulkyrieEditor>(); },
    };
}
