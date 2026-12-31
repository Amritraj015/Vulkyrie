#include <catch2/catch_session.hpp>

import std;
import tests.support.test_options;

using Catch::Clara::Opt;
using Vulkyrie::Tests::TestOptions;

int main(int argc, char **argv) {
    Catch::Session session;

    session.cli(session.cli() |
                Opt(TestOptions::sDeviceName, "part of its name")["--device"]("run the [gpu] tests only on a GPU with this in its name, such as llvmpipe") |
                Opt(TestOptions::sUpdateGolden)["--update-golden"]("save new golden images instead of comparing, which needs --device=llvmpipe"));

    return session.run(argc, argv);
}
