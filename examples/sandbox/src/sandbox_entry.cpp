import vulkyrie;
import sandbox.sandbox_application;

using namespace Vulkyrie;

ApplicationDescription DescribeApplication([[maybe_unused]] CommandLineArgs &commandLineArgs) {
    return {
        .Settings = {
            .GeneralSettings = { .Name = "Sandbox", .Version = { 1, 0, 0 } },
            .GraphicsSettings = { .WindowDimensions = Extent2D{ 1500, 800 } },
        },
        .Create = [] { return CreateScope<Sandbox::SandboxApplication>(); },
    };
}
