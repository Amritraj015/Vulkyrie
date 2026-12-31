export module tests.support.test_options;

import std;

export namespace Vulkyrie::Tests {

    /** @brief What the person who runs the tests asked for. Only `main` sets these. */
    struct TestOptions final {
        /** @brief `--device`: tests that need a GPU use only one whose name contains this. Empty allows every GPU. */
        static inline std::string sDeviceName{};

        /** @brief `--update-golden`: save new golden images instead of comparing with the old ones. */
        static inline bool sUpdateGolden{ false };
    };

} // namespace Vulkyrie::Tests
