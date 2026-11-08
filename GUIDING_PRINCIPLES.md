# Guiding principles: joseph/upquick

Prepared from authenticated default-branch reads on 2026-11-08 ET. Not committed, deployed or runtime-verified.

## Purpose and stack
C++/Qt X11 bar/shell for Up Linux with a QuickJS JavaScript plugin surface.

Observed repository languages: C++, JavaScript, C, QMake. Language percentages do not establish the supported product host; follow the project-specific facts below.

## Project-specific construction and safety
- README says this is not a QML loader. The shell owns windows/animation and plugins draw snapshots/use exposed data.
- Preserve capability/action/command boundaries described by docs/design.md; do not install the desktop/runtime or modify the separate Up tree merely to verify this repository.

## Verified command references
These commands appear in the reviewed repository evidence or are explicitly identified as a standard targeted form of its configured framework; none was executed here. CI-wide commands below are references, not instructions to run a full suite locally.

| Purpose | Command |
|---|---|
| CI release build generation | `qmake6 upquick.pro CONFIG+=release` |
| CI compile | `make -j"$(nproc)"` |

## Pre-push and review
Before each push use the project's own build/type-check and any existing architecture guard, plus only tests for the changed files/feature. Fix failures in those checks. Do not run the full suite locally as a routine gate; ideas #14 note 6797 assigns full regression testing to MR CI. If this repository lacks such CI coverage, report the gap rather than claim it exists or silently add unrelated infrastructure in this documentation change. Merge requires positive review and applicable latest-head green CI; explain any new CI failure caused by the change. Do not weaken valid tests or raise timeout ceilings to hide failures.

Use the repository's own architecture and interfaces. No source-file size limit, simulation clock contract, framework-specific timeout, release date or token/call quota has been imported from another project. A missing command or architectural policy needs evidence/approval, not invention. Existing project-specific safety and publication restrictions remain in force.

## Open questions
- CI checks executable/plugin artifacts, but targeted runtime/plugin tests and full automated regression coverage need verification.

## Evidence and instruction updates
Live default branch: `main`. Reviewed root references: `.gitlab-ci.yml`, `README.md`. Root CI was present.

Check guiding-principles.version each turn and load these principles on entering this project. Change principles, their version/date and PRINCIPLES_HISTORY.md together; team-process role versions are separate. Histories and unapproved proposals are not routine agent input.
