# AGENTS.md

## Releasing

Bumping the version, packaging for Fab, or publishing a GitHub Release: follow `docs/RELEASING.md`. Pushing to main publishes a release whenever `VersionName` in the `.uplugin` has no matching tag yet.

## Changing the plugin

- Daily loop and debugging: `Dev.ps1` (link / build / open / log), described in `docs/RELEASING.md`.
- Interface text is written as `"中文 | English"` and shown through `LanguageOneText::Pick` / `PickText` (`Private/LanguageOneText.h`), which keeps the half that matches the editor language. Pick a message before putting anything in front of it (a provider name, an error prefix), or the prefix ends up on one half only.
- `FString::Printf` and `UE_LOG` need a `TEXT("...")` literal as their format. To choose by language, put the choice around `Printf`, not inside it. `python Tools/preflight.py` checks this.
- This plugin is live on Fab: do not change what a translation writes into assets, and do not bump the version or push to main unless asked.

## Agent skills

### Issue tracker

Issues live in GitHub Issues for `AniBullet/language-one`, managed via the `gh` CLI. See `docs/agents/issue-tracker.md`.

### Triage labels

Default vocabulary: `needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: one `GLOSSARY.md` at the repo root and ADRs in `docs/adr/`. See `docs/agents/domain.md`.
