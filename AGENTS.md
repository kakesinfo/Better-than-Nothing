# AGENTS.md

Guidelines for coding agents working on **Better than Nothing**.

## Determinism (Mandatory)

Every change in the codebase MUST take into account that the engine must remain deterministic.

- **No global mutable RNG state or unseeded randomness:** Never use `std::rand`, `std::random_device`, unseeded `std::mt19937`, or platform-dependent `std::uniform_real_distribution` in simulation, procedural generation, VFX, audio, or rendering code.
- **Use domain-isolated seeded streams:** Use `BetterThanNothing::RandomStream` (in `<Common/Random.hpp>`) with an explicit `RandomDomain` (`Gameplay`, `ProceduralGeneration`, `VFX`, `Audio`, `Rendering`) derived from the active master seed. Never share a single RNG stream across unrelated systems.
- **Parallel RNG must be per-index:** Inside `JobSystem::ParallelFor`, derive a dedicated stream from the task index (`RandomStream(masterSeed, domain, index)`) rather than capturing and mutating a shared stream across worker threads.
- **Prefer stateless hashing for procedural generation:** Use coordinate- or stable-ID-based hashing (`HashCoords2D`, `HashCoords3D`, `HashEntityId`, `Hash2D`) wherever generation order must not affect the output.
- **Respect the `JobSystem::ParallelFor` determinism contract:**
  1. Each task writes only to memory locations indexed by its own index (e.g., `output[i]`, `scratch[chunkIdx]`).
  2. No task reads mutable state written by another task in the same batch.
  3. Results are merged sequentially in fixed index order after the barrier.
  4. Never perform unordered parallel floating-point reductions (e.g., `std::atomic<float>` sums) or `push_back` into shared containers from parallel tasks.
- **Fixed timestep & update order:** Keep gameplay/simulation logic driven by `FixedTimestepClock` with deterministic system update order. Do not depend on wall-clock time (`steady_clock`) or thread scheduling order for simulation outcomes.
- **Preserve reproducibility tests:** When adding or modifying randomized, procedural, or parallel code, add/update unit tests covering same-seed repeatability, stream isolation, and single-worker vs multi-worker equivalence.

## Verification & Style

- Follow the repository's `.clang-format` rules (tabs, Allman braces, 140-column limit, sorted includes).
- Build with `cmake --build --preset ninja-debug --parallel $(nproc)`.
- Run tests with `ctest --test-dir .build/debug --output-on-failure`.
- Use `--seed <uint64>` (decimal) to reproduce a run and `--deterministic` to force `JobSystem` to 1 worker (`ParallelFor` runs sequentially on the caller) when diagnosing nondeterminism.

## Commit & PR Guidelines

- **Never add `Co-authored-by:` trailers** in commit messages or PR descriptions. Commits must be authored solely by the person making the change.
- Commit messages use an emoji prefix followed by a concise description (e.g. `✨ Add feature`, `🐛 Fix bug`, `♻️ Refactor`, `🎨 UI change`, `🧹 Cleanup`).
- Write commit messages and PR descriptions in English.

### Available CLI Options (`./.build/debug/bin/Runtime [options]`)

All options support `--option <value>` and `--option=<value>` (except boolean flags). When repeated, the last occurrence wins.

**Camera**
- `--camera-position <x,y,z>` — Camera position (e.g. `44,16,34`)
- `--camera-rotation <yaw,pitch>` — Camera rotation in degrees (e.g. `42,-15`)
- `--camera-fov <degrees>` — Camera field of view, in `(0, 180)` (e.g. `55`)
- `--camera-exposure <ev>` — Exposure compensation in EV
- `--camera-aperture <f>` — Physical camera aperture `> 0` (e.g. `11.0`)
- `--camera-shutter <seconds>` — Physical camera shutter speed `> 0` (e.g. `0.008`)
- `--camera-iso <iso>` — Physical camera ISO `> 0` (e.g. `100`)

**Window**
- `--width <px>` — Window width `> 0` (default: `1280`)
- `--height <px>` — Window height `> 0` (default: `720`)
- `--fullscreen` — Start in fullscreen mode
- `--vsync <on|off>` — Enable or disable VSync (default: `on`; accepts `on/off`, `true/false`, `1/0`)

**Render toggles**
- `--no-taa` — Disable TAA
- `--no-rt-shadows` — Disable ray-traced shadows
- `--no-bloom` — Disable bloom
- `--no-grass` — Disable procedural grass
- `--no-clouds` — Disable clouds
- `--no-water-reflection` — Disable water planar reflections
- `--no-water-refraction` — Disable water refraction
- `--no-sss` — Disable screen-space shadows
- `--no-light-tiling` — Disable light tiling
- `--no-mdi` — Disable multi-draw indirect (use per-packet indirect draws)
- `--no-instancing` — Disable instanced rendering for repeated scene objects
- `--no-gpu-culling` — Disable GPU-driven culling (fall back to CPU frustum culling)

**Benchmark**
- `--frames <N>` — Render `N` frames then exit (`N > 0`)
- `--target-fps <N>` — Render thread FPS cap (`>= 0`, `0` = VSync only)

**Simulation**
- `--fixed-dt <seconds>` — Fixed simulation timestep `> 0` (default: `1/60`)
- `--max-frame-time <seconds>` — Max accumulated frame time `> 0` (default: `0.25`)
- `--max-substeps <N>` — Max simulation substeps per frame `> 0` (default: `8`)
- `--no-interpolation` — Disable render state interpolation (`alpha = 1`)

**Determinism**
- `--seed <uint64>` — Override master RNG seed (decimal uint64) for reproducible runs
- `--deterministic` — Force `JobSystem` to 1 worker (`ParallelFor` runs sequentially on caller)

**Debug**
- `--validation` — Force-enable Vulkan validation layers
- `--no-validation` — Force-disable Vulkan validation layers
- `--validate-gpu-culling` — Compare GPU culling visibility against CPU frustum culling
- `--stress-lights <N>` — Spawn `N` point lights for stress testing
- `--stress-light-cd <cd>` — Per-light candela for stress test
- `--water-heightfield` — Enable water heightfield prototype

**Other**
- `--help` — Show this help message
