---
description: Compare Release benchmarks of the working tree with another commit
argument-hint: [base-ref] [benchmark-tag]
---

Measure whether the working tree is faster or slower than another commit. Arguments: $ARGUMENTS (default: `main`, and every
benchmark).

1. **Copy the base commit** to a scratch folder outside the repo, called `$SCRATCH` below. Don't switch branches or stash:

   ```bash
   mkdir -p "$SCRATCH/base" && git archive <base-ref> | tar -x -C "$SCRATCH/base"
   ```

2. **Build both in Release,** one after the other, reusing the dependencies vcpkg already built. To compare
   `[profiler]`, or `[vulkan]` with the profiler on, use `clang-benchmarks-release-profiling` instead, because this preset
   leaves the profiler out:

   ```bash
   installed="$PWD/build/clang-all-debug/vcpkg_installed"
   for tree in "$SCRATCH/base" "$PWD"; do
       out="$SCRATCH/bench-$(basename "$tree")"
       (cd "$tree" && cmake --preset clang-benchmarks-release -B "$out" -DVCPKG_INSTALLED_DIR="$installed" \
           -DVCPKG_MANIFEST_INSTALL=OFF -DVULKYRIE_EXPORT_COMPILE_COMMANDS=OFF && cmake --build "$out")
   done
   ```

3. **Run them in turn,** at least twice each and with nothing else running. Run each from its own `benchmarks` folder:
   `./benchmarks "<tag>" --benchmark-samples 25 --benchmark-warmup-time 20 --reporter xml`.

4. **Compare the lowest mean** of each benchmark. Two runs of the same code can differ by about 10%, so rerun anything beyond
   that with the default 100 samples before calling it real.

5. **Report** a table of the benchmarks that changed, and say how many didn't. Then delete the scratch builds.
