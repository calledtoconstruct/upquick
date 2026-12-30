# Changelog

## Unreleased

- Show the installed Up Linux version from the UpQuick menu (#6).
- When a menu action cannot spawn, show a message such as "Could not run up-version". If `up-version` is missing, read `/usr/local/share/up/version` when that file exists. Spawning still uses `posix_spawnp` with no shell.
- Add GitHub Actions CI that builds with qmake6 and Qt 6 on Arch Linux and runs the existing test suite.
