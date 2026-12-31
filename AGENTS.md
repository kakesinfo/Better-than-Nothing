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
- Use `--seed <uint64>` to reproduce a run and `--deterministic` to force single-threaded `JobSystem` execution when diagnosing nondeterminism.
