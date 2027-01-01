module;

#include "vulkyrie_macros.hpp"

export module sandbox.sandbox_application;

import vulkyrie;
import sandbox.frame_times_layer;

export namespace Sandbox {
    using namespace Vulkyrie;

    /** @brief The sandbox: a place to try the engine's features. */
    class SandboxApplication final : public Application {
    public:
        /** @brief Pushes the sandbox's layers. */
        SandboxApplication() {
#if VE_PROFILING
            PushLayer<FrameTimesLayer>();
#endif
        }

        ~SandboxApplication() override {
            VTRACE("Destroying application sandbox");
        }
    };

} // namespace Sandbox
