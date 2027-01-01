# Vulkyrie Game Engine

> [!WARNING]
> This project is a work in progress.

## Table of Contents

- [How to build from source](#how-to-build-from-source)
  - [Prerequisites](#prerequisites)
  - [Build Options](#build-options)
  - [Building with CMake Presets (Recommended)](#building-with-cmake-presets-recommended)
  - [Building without Presets](#building-without-presets)
  - [Editor setup](#editor-setup)
- [Running the Applications](#running-the-applications)
  - [Vulkyrie Editor](#vulkyrie-editor)
  - [Sandbox Application](#sandbox-application)

## How to build from source

### Prerequisites

Make sure you have the following installed:

- **CMake** (version 4.5 or higher)
- A C/C++ compiler that supports C++26, such as:
  - **GCC**
  - **MSVC**
  - **Clang**
- **Ninja** build system, because the engine consists of C++ modules, which [CMake can only build](https://cmake.org/cmake/help/v4.5/manual/cmake-cxxmodules.7.html#generator-support) with Ninja or Visual Studio ([Can be downloaded from here](https://github.com/ninja-build/ninja/wiki/Pre-built-Ninja-packages))
- **vcpkg** with the `VCPKG_ROOT` environment variable set, since the presets use `$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake`

On Windows with **MSVC**, run CMake from an **x64 Developer PowerShell** or **x64 Developer Command Prompt** so `cl.exe`, the Windows SDK, and the STL headers are available to the preset.

Without Ninja, you need Visual Studio, and have to build without presets as described [here](#building-without-presets).

### Build Options

The project supports several CMake options to control what gets built:

- `VULKYRIE_BUILD_EXAMPLES` - Build example applications (default: ON)
- `VULKYRIE_BUILD_EDITOR` - Build the Vulkyrie editor application (default: ON)
- `VULKYRIE_BUILD_CLI` - Build the vulky-cli tool (default: ON)
- `VULKYRIE_BUILD_TESTS` - Build tests (default: ON)
- `VULKYRIE_BUILD_BENCHMARKS` - Build benchmarks (default: OFF; the `all-*` and `benchmarks-*` presets turn it on)
- `VULKYRIE_EXPORT_COMPILE_COMMANDS` - Export compile_commands.json (default: ON)
- `VULKYRIE_UNOPTIMIZED_SHADERS` - Compile shaders without optimization, so that you can step through them (default: OFF)
- `VE_LOG_LEVEL` - Most detailed log messages to build in: 1 errors, 2 warnings, 3 info, 4 debug, 5 trace (default: 5 in Debug, otherwise 1)
- `VE_PROFILING` - Build [the profiler](docs/core/profiler.md) into the engine (default: ON; the Release presets turn it off)

### Building with CMake Presets (Recommended)

The project includes configure and build presets for multiple compilers and target sets. **All presets use the Ninja generator**, and the configure preset name matches the build preset name.

General usage:

```bash
cmake --preset <preset-name>
cmake --build --preset <preset-name>
```

Debug presets include [the profiler](docs/core/profiler.md), and Release presets leave it out completely. To measure a Release build, write `release-profiling` instead of `release` in the name of any preset below, for example `clang-all-release-profiling` or `gcc-all-release-profiling-win`.

To build only [the benchmarks](benchmarks/README.md), write `benchmarks` instead of `tests` in the name of any preset below, for example `clang-benchmarks-release`.

#### System Default Compiler

- Debug presets: `all-debug`, `examples-debug`, `cli-debug`, `tests-debug`
- Release presets: `all-release`, `examples-release`, `cli-release`, `tests-release`
- `all-*` presets build the engine, editor, examples, CLI, tests, and benchmarks

#### GCC

##### Linux

- Debug presets: `gcc-all-debug`, `gcc-examples-debug`, `gcc-cli-debug`, `gcc-tests-debug`
- Release presets: `gcc-all-release`, `gcc-examples-release`, `gcc-cli-release`, `gcc-tests-release`

##### Windows (MinGW)

- Debug presets: `gcc-all-debug-win`, `gcc-examples-debug-win`, `gcc-cli-debug-win`, `gcc-tests-debug-win`
- Release presets: `gcc-all-release-win`, `gcc-examples-release-win`, `gcc-cli-release-win`, `gcc-tests-release-win`

#### Clang

- Debug presets: `clang-all-debug`, `clang-examples-debug`, `clang-cli-debug`, `clang-tests-debug`
- Release presets: `clang-all-release`, `clang-examples-release`, `clang-cli-release`, `clang-tests-release`

#### MSVC (Windows)

- Debug presets: `msvc-all-debug`, `msvc-examples-debug`, `msvc-cli-debug`, `msvc-tests-debug`
- Release presets: `msvc-all-release`, `msvc-examples-release`, `msvc-cli-release`, `msvc-tests-release`
- Use these presets from an x64 Visual Studio developer shell

Example:

```powershell
cmake --preset msvc-all-debug
cmake --build --preset msvc-all-debug
```

### Building without Presets

If you prefer not to use presets:

```bash
cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_MANIFEST_FEATURES=tests
cmake --build build
```

For a Release build, write `Release` instead of `Debug`, and add `-DVE_PROFILING=OFF` to leave out the profiler. Always name a build type: without one, you get neither Debug's checks nor Release's speed.

To build with Visual Studio, leave out `-G Ninja` and `-DCMAKE_BUILD_TYPE=Debug`, and name the build type in the second command: `cmake --build build --config Debug`.

`VCPKG_MANIFEST_FEATURES=tests` installs Catch2, which the tests and benchmarks need. The presets set it for you.

On PowerShell, use `$env:VCPKG_ROOT`. On Windows Command Prompt, use `%VCPKG_ROOT%`.

### Editor setup

clangd needs `--experimental-modules-support`. The VS Code settings in this repo already pass it; in Neovim, add it to clangd's
`cmd`. Use the clangd from the same LLVM build as your compiler, because a different one can't read the build's compiled modules.

## Running the Applications

Executables are written under `build/<preset-name>/...`. On Windows, use the `.exe` suffix.

Graphics API validation is on in Debug builds and off in Release builds. To override that for one run, in either build:

```bash
./sandbox --validation=on
./sandbox --validation=off
```

To run on another GPU, or on Mesa's software driver, give part of its name:

```bash
./sandbox --device=llvmpipe
```

To see the names of GPU objects and passes of a Release build in a tool such as RenderDoc:

```bash
./sandbox --debug-names=on
```

Debug builds show these names by default, and every build shows them while validation is on. Passes only have names if the tool is already attached when the app starts, and if it tells Vulkan that it reads labels, as RenderDoc does.

Every app accepts these arguments. If you pass an argument that the app doesn't know, it logs an error and exits. To add arguments of your own, take them from the `CommandLineArgs` that `DescribeApplication` receives.

### Vulkyrie Editor

```bash
build/<preset-name>/editor/editor
```

### Sandbox Application

```bash
build/<preset-name>/examples/sandbox/sandbox
```

In [a build with the profiler](docs/core/profiler.md#which-builds-have-it), the sandbox can show how long each part of a frame takes on the CPU and on the GPU:

- Press F3 to start measuring. Press it again to print the times.
- Press F4 to start recording a timeline. Press it again to save the timeline as `profile.json` in the working directory. You can open this file in [ui.perfetto.dev](https://ui.perfetto.dev).

[The profiler's documentation](docs/core/profiler.md) explains both, and shows how to measure your own code.

Examples of complete paths:

- `build/clang-all-debug/examples/sandbox/sandbox`
- `build/gcc-all-debug-win/examples/sandbox/sandbox.exe`
- `build/msvc-all-debug/editor/editor.exe`
