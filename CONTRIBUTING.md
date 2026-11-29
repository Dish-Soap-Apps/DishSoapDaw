# Contributing to Dish Soap DAW

Thanks for your interest in helping build Dish Soap! This guide covers how to get set up, the rules that keep an audio app stable, and how we review changes. Please be respectful and constructive in all project spaces.

## Getting started

1. Build the project (see [README.md](README.md)). Confirm a green build before you start.
2. Read [ARCHITECTURE.md](docs/ARCHITECTURE.md) for the project model and threading rules, and [ROADMAP.md](ROADMAP.md) for current priorities. Follow the [code of conduct](CODE_OF_CONDUCT.md).
3. Open an issue to discuss anything non-trivial before writing a large change.

## Project shape

- **Language/framework:** C++17 + JUCE 8, built with CMake (separate app, plugin, helper, and test targets).
- **Three layers, hard boundaries:** `engine/` (real-time audio), `model/` (the project state, source of truth), `ui/`. Data flows **UI → lock-free FIFO → engine** and **engine → atomics/lock-free FIFO → UI**. Don't reach across a boundary; if a change seems to need it, raise it in the PR.

## 🔴 Real-time audio rules (non-negotiable)

Anything that runs on the audio thread — the device callback and every plugin `processBlock` — must be **bounded and wait-free**. On the audio thread, **never**:

- allocate or free heap memory (`new`/`delete`/`malloc`, `std::vector` resize, `std::string` ops),
- lock or wait (`std::mutex`, `juce::CriticalSection`),
- do file/network I/O, logging, or `DBG`,
- throw, or do anything unbounded/nondeterministic.

Instead: pre-allocate, hand data across threads with lock-free FIFOs (`juce::AbstractFifo`) + atomics, smooth parameters with `juce::SmoothedValue`, and keep the work per block bounded. A clear, allocation-free callback is worth more than a clever one.

## Coding conventions

- Idiomatic JUCE types and patterns. Route model edits through the `UndoManager` so undo/redo is free and app-wide.
- Small functions; comment the **why**, especially on threading and DSP.
- Pull colours/spacing/type from the design tokens in `src/app/ui/theme/` — don't hard-code hex values or magic pixels.
- One logical change per PR. Keep diffs focused.
- Add or update offline tests for model/DSP logic where it makes sense (`ctest`).

## Submitting a change

1. Fork and branch from `main`.
2. Enable the repository's local safety checks once per clone with `git config core.hooksPath .githooks`.
3. Make your change; build the affected targets and run `ctest --test-dir build --build-config Release --output-on-failure` (use your actual configuration).
4. Run `python3 scripts/check_public_repo_privacy.py` before committing. The commit and push hooks repeat the relevant checks, and CI checks the complete reachable history.
5. Open a pull request describing **what** changed and **why**, with test results and any known limitations.
6. Pull-request CI checks Linux. The manual workflow checks macOS, Windows, and Linux; release tags build the full suite. Report platform-specific validation honestly—an unrun job is not a pass.
7. Do not commit build output, local assistant/editor settings, credentials, signing keys, private recordings, personal contact details, or personal filesystem paths. Use synthetic or appropriately licensed fixtures with attribution.

## Documentation

- Keep documentation current: describe a workflow as it works now, and put
  investigations and temporary notes in an issue or pull request.
- Keep [ROADMAP.md](ROADMAP.md) short and forward-looking. Put detailed proposals
  and investigations in an issue or pull request.
- Add shipped user-facing changes to [CHANGELOG.md](CHANGELOG.md).
- Update [ARCHITECTURE.md](docs/ARCHITECTURE.md) only for durable ownership,
  threading, state, or system-design rules.
- Add a guide under `docs/` only when it describes a maintained workflow,
  compatibility contract, test procedure, or feature. Do not commit temporary
  audit reports, local build logs, assistant transcripts, or duplicate status
  checklists.

## Licensing of contributions

Dish Soap is licensed under **AGPLv3**. By submitting a contribution you agree that it is licensed under the same terms and that you have the right to contribute it. Preserve third-party notices and do not introduce incompatible code or assets.

## Questions

Ask in [Discussions](https://github.com/Dish-Soap-Apps/DishSoapDaw/discussions) or, for something that looks like a
bug, open an [issue](https://github.com/Dish-Soap-Apps/DishSoapDaw/issues). Beginners are welcome. For sensitive security reports, follow [SECURITY.md](SECURITY.md).
