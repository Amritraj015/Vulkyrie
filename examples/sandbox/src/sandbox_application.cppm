module;

#include "vulkyrie_macros.hpp"

export module sandbox.sandbox_application;

import vulkyrie;

export namespace Sandbox {
    using namespace Vulkyrie;

    /** @brief The sandbox: a place to try the engine's features. */
    class SandboxApplication final : public Application {
    public:
        ~SandboxApplication() override {
            VTRACE("Destroying application sandbox");
        }
    };

} // namespace Sandbox
