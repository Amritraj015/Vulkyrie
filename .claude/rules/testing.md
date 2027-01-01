---
paths:
  - "tests/**"
  - "benchmarks/**"
---

# Tests and benchmarks

## Where things go

- `tests/src/<lib>/` and `benchmarks/src/<lib>/` follow the folders under `engine/`. Tests of public and private code sit
  side by side.
- Helper modules are named `<target>.<path under src/>`, such as `tests.jobs.jobs_test_support`.
- Anything both tests and benchmarks import goes in `tests/support/`, such as `tests.support.mock_backend`.

## Public or private code

**Public code:** a plain file that imports the engine like an app does.

**Private code:** the file joins the module it tests. Never make code public to test it.

```cpp
module;

#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.jobs.job_system;

import std;
```

- The file then sees everything the module's main file lists, so it needs no `import :internal...;`.
- Import specific modules, not `vulkyrie`.
- Vulkan tests join `vulkyrie.vulkan.vulkan_renderer` and include `<volk.h>` with Catch2.

## Tests

- Tag each test with its area, such as `[physics]`, `[jobs]` or `[vulkan]`.
- Tag a test that needs a Vulkan driver `[gpu]` too. Start from `MakeTestDeviceInfo()`, so that `--device` works, set
  `DeviceCreationInfo::Headless` unless it tests presenting, and call `SkipWithoutGpu` with what starting Vulkan returned.
  Both are in `tests/src/vulkan/gpu_test_support.cppm`.
- A listener starts the job system for the whole run (`tests/src/jobs/jobs_test_listener.cpp`), so a test can use it
  without starting it.
- A compile error in one test file stops the whole `tests` program from building.

## Benchmarks

- Only measure Release builds. Debug presets build the target only so it can't rot, with two exceptions: `[vulkan]` and
  `[profiler]` are measured in Debug too, because the engine has a speed target for Debug builds.
- Measure what the profiler costs in `release-profiling` or Debug. The `release` presets leave it out.
- Benchmarks aren't registered with CTest: they measure, they don't pass or fail.
- `benchmarks/README.md` explains how to add one.
