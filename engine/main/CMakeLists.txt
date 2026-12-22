# The engine's `main`, which calls the app's CreateApplication. Apps link it; tests and benchmarks get theirs from
# Catch2.
vulkyrie_add_library(main ALIAS Main
    PRIVATE_DEPS
        Vulkyrie::Memory
        Vulkyrie::Jobs
        Vulkyrie::Application
)
