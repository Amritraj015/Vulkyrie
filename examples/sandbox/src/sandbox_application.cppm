module;

#include "vulkyrie_macros.hpp"

export module sandbox.sandbox_application;

import vulkyrie;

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
            return true;
        }
    };

} // namespace Sandbox
