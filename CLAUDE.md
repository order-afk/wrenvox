# Wrenvox

- Spec: `docs/superpowers/specs/2026-12-26-wrenvox-design.md`
- Phase 0 plan: `docs/superpowers/plans/2026-12-26-phase0-t8-benchmark.md`
- Phase 1 plan: `docs/superpowers/plans/2026-12-26-phase1-text-frontend.md`
- Phase 2 plan: `docs/superpowers/plans/2026-12-28-phase2-core-and-service.md`
- Phase 3a plan: `docs/superpowers/plans/2026-12-29-phase3a-pilot.md`

**One session, one task.** Finish one task of a plan, show the result and stop.

## Global Constraints (Phase 0 plan)

- Android API 24. ABIs: `armeabi-v7a` and `arm64-v8a`.
- ONNX Runtime must not be older than 1.25.0. Pinned version 1.28.2, from the `csukuangfj/onnxruntime-libs` releases.
- No model or prebuilt library enters the repo. Scripts download them, verify SHA-256, and they are listed in `.gitignore`.
- The Piper `fahrettin` voice is for measurement only and goes into no package.
- Code license is Apache-2.0. No GPL dependency is added.
- Targets (T8, one thread): real-time factor ≤ 0.30, first audio ≤ 200 ms, peak memory ≤ 100 MB, cancel p95 ≤ 30 ms. Since Phase 3a Task 4 the acoustic part may use two threads.
- `docs/measurements/` contains only numbers that came from the device. A field that was not measured stays "not measured".
- Docs, code, comments and commit messages are in English. Talk to the project owner in Turkish.

## CI

- `.github/workflows/ci.yml` runs on every pull request. The jobs `qa-harness`, `qa-gate` and `Dependency review` are required checks on `main`: never rename them, never add a paths filter, never bypass them.
- Script tests named `scripts/test_*.sh` or `bench/tests/test_*.sh` run in `qa-harness` automatically. A task that adds Python or C++ tests also adds a step for them to `qa-gate`.
