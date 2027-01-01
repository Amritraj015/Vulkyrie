---
description: Full check before calling an engine change done - Clang and GCC debug, Clang release without and with the profiler, all tests, both apps
argument-hint: [quick]
---

Check the working tree the way a finished change has to be checked. Arguments: $ARGUMENTS

With `quick`, do only steps 1, 5 and 6.

Put every extra build in a scratch folder outside the repo, called `$SCRATCH` below, and delete those builds at the end.
Run the builds one after another: each one already uses every core.

1. **Clang debug.** `cmake --preset clang-all-debug && cmake --build --preset clang-all-debug`, then run the tests in four
   parallel parts from `build/clang-all-debug/tests`. All four need the same seed: each part shuffles the tests before it
   takes its share, so with different seeds the parts overlap and some tests never run.

   ```bash
   seed=$RANDOM
   for i in 0 1 2 3; do ./tests --rng-seed $seed --shard-count 4 --shard-index $i > "$SCRATCH/tests-$i.log" 2>&1 & done; wait
   tail -qn2 "$SCRATCH"/tests-[0-3].log
   ```

2. **GCC debug, and Clang release without and with the profiler.** `clang-all-release` leaves the profiler out, so it fails
   if a line uses it without `#if VE_PROFILING`. Reuse the dependencies vcpkg already built, and keep
   `compile_commands.json` pointing at the Clang debug build. Then run the tests of each the same way:

   ```bash
   for preset in gcc-all-debug clang-all-release clang-all-release-profiling; do
       cmake --preset $preset -B "$SCRATCH/$preset" \
           -DVCPKG_INSTALLED_DIR="$PWD/build/clang-all-debug/vcpkg_installed" -DVCPKG_MANIFEST_INSTALL=OFF \
           -DVULKYRIE_EXPORT_COMPILE_COMMANDS=OFF && cmake --build "$SCRATCH/$preset"
   done
   ```

3. **Apps.** From `build/clang-all-debug/editor` and `build/clang-all-debug/examples/sandbox`, run
   `timeout -s INT 5 ./editor` and `timeout -s INT 5 ./sandbox`. Exit code 124 means it ran until the timeout, which is a pass.
   Look for errors and validation messages in the output. Both need a display and a Vulkan driver; if there is none, say so.

4. **Nothing compiles twice.** This prints nothing:

   ```bash
   grep -oP '^build \S+\.o: CXX_COMPILER\S* \K\S+' build/clang-all-debug/build.ninja | sort | uniq -d
   ```

5. **The diff.** Look for a private file (`:internal.`) that exports something besides its module line, a new public module
   missing from its umbrella, a dependency missing from `docs/architecture.md`, and any test whose assertions were removed or
   loosened. Run `clang-format --dry-run --Werror` on the changed C++ files.

6. **Report** what passed, what failed with its output, and what couldn't be run. Never report a check that didn't run.
