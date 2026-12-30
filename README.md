# UpQuick

UpQuick is the bar/shell for Up Linux. The shell opens the X11 windows and animates a popup open and closed. JavaScript plugins draw on a surface, ask the shell for a size, and read data the shell exposes.

Omarchy and Quickshell are the conceptual model. This project does not load that QML.

The design is [docs/design.md](docs/design.md). It was written from the closed research issues. The Up tree at `/home/joseph/code/up` stays unchanged until PR 6 in that design. How to write a card is [docs/plugins.md](docs/plugins.md).

## Build and install

From a clean Arch tree, with packages from core and extra:

```
sudo pacman -S --needed base-devel qt6-base libxcb libpulse quickjs-ng
qmake6 upquick.pro CONFIG+=release
make -j"$(nproc)"
make install INSTALL_ROOT=/tmp/upquick-dest
```

`make install` places `upquick` at `/usr/local/bin/upquick` and the five cards at `/usr/local/share/upquick/plugins/<id>/` (`main.js` and `upquick.json`). `INSTALL_ROOT` prefixes those paths. Qt Network is part of `qt6-base`.

GitLab CI runs the same `qmake6` and `make`, then `strut_test`, `row_test`, `animate_test`, `loader_test`, `js_test`, and `pack_test`. It starts `Xvfb :99` and runs `xvfb_check` for the dock and for the five cards with `UPQUICK_ALLOW_HEADLESS=1`. That variable does not allow a display that belongs to i3, Xorg, X, picom, Xwayland, or Hyprland. An empty `DISPLAY` is refused. Do not point the binary at the desktop session display.

## Base plugin pack

Five first-party cards draw snapshots: calendar, volume, local weather, a world clock, and a battery detail. The shell owns the weather request and the zone calculation. `get("weather")` is the Open-Meteo snapshot when `weather.latitude` and `weather.longitude` are finite and in range, and `unavailable` with no HTTP request otherwise. `get("zones")` is the converted zone list, using UTC, New York, and Tokyo when `zones` is absent. A throw in `onDraw` keeps the last frame and the shell paints a 2 px urgent stripe. Animation ticks do not enter JavaScript. CI builds and tests this tree.

## Closed research

Issues #1–#13 are closed. Each note is a comment on the issue. The workflow label on a finished issue is `state::done`.

| Issue | Result |
| --- | --- |
| [#1](http://meriupol/joseph/upquick/-/work_items/1) | Window classes and the height animation |
| [#2](http://meriupol/joseph/upquick/-/work_items/2) | Shell design |
| [#3](http://meriupol/joseph/upquick/-/work_items/3) | Survey of similar tools |
| [#4](http://meriupol/joseph/upquick/-/work_items/4) | Omarchy concepts translated to X11 and JavaScript |
| [#5](http://meriupol/joseph/upquick/-/work_items/5) | Threat model |
| [#6](http://meriupol/joseph/upquick/-/work_items/6) | UI concepts |
| [#7](http://meriupol/joseph/upquick/-/work_items/7) | Plugin contract |
| [#8](http://meriupol/joseph/upquick/-/work_items/8) | Dismissal and handoff |
| [#9](http://meriupol/joseph/upquick/-/work_items/9) | Click and scroll map |
| [#10](http://meriupol/joseph/upquick/-/work_items/10) | Keyboard focus |
| [#11](http://meriupol/joseph/upquick/-/work_items/11) | QuickJS confinement |
| [#12](http://meriupol/joseph/upquick/-/work_items/12) | Loader boundary with up-plugin |
| [#13](http://meriupol/joseph/upquick/-/work_items/13) | Window, focus, and animation limits |

## License

UpQuick is MIT licensed. See [LICENSE](LICENSE). It uses Qt 6 (LGPL-3.0) and quickjs-ng (MIT) as dynamically linked dependencies.
