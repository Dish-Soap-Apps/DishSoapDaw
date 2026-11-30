## What changed?

Describe the user-visible outcome and why this implementation fits the project.

## Verification

- [ ] Configured and built the affected targets.
- [ ] Ran `ctest --test-dir build --output-on-failure`.
- [ ] Added or updated model/DSP tests where applicable.
- [ ] Tested the relevant interaction manually.

## Project checks

- [ ] Audio-thread code remains bounded, wait-free, allocation-free, and free of
      file/network I/O.
- [ ] Model edits use the undo system and preserve project compatibility.
- [ ] UI changes use the shared theme tokens and remain keyboard-accessible.
- [ ] New files and dependencies are license-compatible with AGPLv3.
- [ ] `CHANGELOG.md` has an entry for anything a user would notice.
- [ ] `ROADMAP.md` is updated if this completes or changes a roadmap item.

## Notes for reviewers

Call out migrations, performance risks, platform-specific behavior, or follow-up
work that is intentionally outside this pull request.
