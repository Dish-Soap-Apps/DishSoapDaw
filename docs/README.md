# Documentation

The documentation is organized by purpose so current guidance stays easy to
find. Completed development diaries, dated audits, and duplicate roadmaps are
kept out of the public tree; Git history and regression tests carry that detail.

## Start here

- [Project README](../README.md) — status, features, build instructions, and support.
- [Roadmap](../ROADMAP.md) — current Now / Next / Later priorities.
- [Changelog](../CHANGELOG.md) — notable user-facing changes.
- [Architecture](ARCHITECTURE.md) — project ownership, threading, routing, and
  media rules.
- [Third-party inventory](../THIRD_PARTY_NOTICES.md) — shipped dependencies,
  embedded content, versions, licenses, and redistribution requirements.
- [Contributing](../CONTRIBUTING.md) — development and submission expectations.

## Release and bug reports

- [Technical release procedure](../RELEASE.md)
- [Bug report template](BUG_REPORT_TEMPLATE.md)

## Integrations

- [Agent access (MCP)](AGENT_ACCESS.md) — opt-in, local-only access for AI
  agents and other MCP tools through the `dishsoap-mcp` helper.

## File formats

- [MusicXML interchange](MUSICXML_INTERCHANGE.md)

## Instruments and effects

- [Dish Soap Duck](DUCK_GUIDE.md)
- [Dish Soap Circuit](CIRCUIT_SYNTH.md)
- [Modeled Guitar](GUITAR_GUIDE.md)
- [Amp metal rigs and cabinets](AMP_METAL_RIG_GUIDE.md)

Documentation should describe a current workflow, contract, or release process.
Temporary investigation notes belong in issues or pull requests. When a feature
ships, summarize it in the changelog; when a lasting technical rule changes,
update the architecture document.
