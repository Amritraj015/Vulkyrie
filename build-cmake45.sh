#!/usr/bin/env bash
# Temporary: configures and builds a preset with the locally built CMake 4.5.2, until Fedora ships 4.5.
# Usage: ./build-cmake45.sh [preset]   (default clang-all-debug)
set -euo pipefail

CMAKE45_BIN=/home/raj/Projects/CppProjects/cmake_versions/cmake-4.5.2/build/bin
preset=${1:-clang-all-debug}

# On PATH too, so ctest and anything the build spawns resolve to 4.5.
export PATH="$CMAKE45_BIN:$PATH"

cd "$(dirname "$0")"
cmake --preset "$preset"
cmake --build --preset "$preset"
