export module tests.support.test_options;

import std;

export namespace Vulkyrie::Tests {

    /** @brief The command line options of the tests. Only `main` sets them. */
    struct TestOptions final {
        /** @brief The value of `--device`. Tests that need a GPU only use one whose name contains this text. If it is
         * empty, they can use any GPU. */
        static inline std::string sDeviceName{};

        /** @brief Whether `--update-golden` was given. The tests then save new golden images and don't compare them
         * with the old ones. */
        static inline bool sUpdateGolden{ false };
    };

} // namespace Vulkyrie::Tests
