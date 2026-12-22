module;

#include "vulkyrie_macros.h"

export module sandbox.sandbox_application;

import vulkyrie;

// #include "sandbox_void_layer.h"
export namespace Sandbox {
    using namespace Vulkyrie;

    class SandboxApplication : public Application {
    public:
        SandboxApplication(const ApplicationSettings &settings)
            : Application(settings) {
        }

        ~SandboxApplication() override {
            VTRACE("Destroying application sandbox");
        }

        bool OnInit(WindowCreatedEvent &event) override {
            // PushLayer<SandboxLayerShadowMapping>();
            // PushLayer<SandboxLayerFrameBuffer>();
            // PushLayer<SandboxLayerCubes>();
            // PushLayer<SandboxLayerSphere>();
            // PushOverlay<SandboxVoidLayer>();

            return true;
        }
    };

} // namespace Sandbox
