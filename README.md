# wrenvox

A fully offline, lightweight Turkish speech engine that runs as an Android system voice.
Navigation apps, TalkBack and any other app that uses the system voice share the same engine.
The reference device is the Huawei MatePad T8 (2 GB RAM, Android 10).

## Status

Early development; there is nothing to install yet.

Phase 0 is complete. It chose these by measuring on the T8 ([results](docs/measurements/t8.md)):

- Runtime: ONNX Runtime 1.28.2
- Model size: S, about 2.2 million parameters
- Oldest Android version: 7.0 (`minSdk 24`)

With one thread, size S meets the targets for speed, memory and cancellation. It misses the one for first audio with
7.4 seconds of speech in one piece (329.8 ms, target 200 ms). A sentence of navigation length is not measured yet.

Next is Phase 1: the Turkish text frontend, which turns text into its reading.

## Documents

- [Design spec](docs/superpowers/specs/2026-12-26-wrenvox-design.md)
- [Phase 0 plan: T8 benchmark](docs/superpowers/plans/2026-12-26-phase0-t8-benchmark.md)
- [Phase 1 plan: Turkish text frontend](docs/superpowers/plans/2026-12-26-phase1-text-frontend.md)

## License

Code and model: [Apache-2.0](LICENSE). Lexicon: CC0.
