# The engine's `main`, which starts the process-wide systems and runs the engine. Only apps link it.
vulkyrie_add_library(main ALIAS Main
    PRIVATE_DEPS
        Vulkyrie::Memory
        Vulkyrie::Jobs
        Vulkyrie::Application
)
