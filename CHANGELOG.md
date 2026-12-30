# Changelog

## Unreleased

- Show the installed Up Linux version from the UpQuick menu (#6).
- When a menu action cannot spawn, send one desktop notification "Could not run <command>" with `notify-send`, the same no-shell path `up-version --notify` uses.
- Add GitHub Actions CI that builds with qmake6 and Qt 6 on Arch Linux and runs the existing test suite.
