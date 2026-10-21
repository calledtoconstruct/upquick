# UpQuick

UpQuick is the bar/shell for Up Linux. The shell opens the X11 windows and animates a popup open and closed. JavaScript plugins draw on a surface, ask the shell for a size, and read data the shell exposes.

Omarchy and Quickshell are the conceptual model. This project does not load that QML.

The design is [docs/design.md](docs/design.md). It was written from the closed research issues. The Up tree at `/home/joseph/code/up` stays unchanged until PR 6 in that design.

## Base plugin pack

`docs/design.md` includes the base pack. Five first-party cards draw snapshots: calendar, volume, local weather, a world clock, and a battery detail. The shell owns the weather request and the zone calculation. Issues #18–#36 were the first adversarial pass (`7145a61b`). Issues #37–#39 were the second (`d1077d4`). The dock, the row, and the popup are on `main`. Issue #43 adds the quickjs-ng loader. Issues #15–#17 add the weather, world-clock, and battery cards. `get("weather")` stays unavailable and `get("zones")` stays pending until a later shell fetch. Issues #51–#54 correct that loader on `431f6a34`: a failed spawn counts toward `CommandRate`, `onDraw` ctx carries the grant or the settled size, forbidden roots collapse empty path components, and an action argv rejects `/usr/bin/dash` and `-lc`. A second read of that commit found nothing further to file. Issues #55–#57 replay a finished `onDraw` into a cached frame and add the calendar and volume cards. A throw keeps the last frame and the shell paints a 2 px urgent stripe. Animation ticks do not enter JavaScript. The calendar and volume cards were read clean. Issue #58 keeps a nested `onResize` throw from clearing the draw list and replacing that frame. Do not install quickjs-ng from this tree. This series was not built on the development machine.

| Issue | State | Work |
| --- | --- | --- |
| [#14](http://meriupol.local:8080/joseph/upquick/-/work_items/14) | done | Slots and snapshots for the pack |
| [#15](http://meriupol.local:8080/joseph/upquick/-/work_items/15) | done | Local weather card |
| [#16](http://meriupol.local:8080/joseph/upquick/-/work_items/16) | done | World clock card |
| [#17](http://meriupol.local:8080/joseph/upquick/-/work_items/17) | done | Battery card |
| [#43](http://meriupol.local:8080/joseph/upquick/-/work_items/43) | done | quickjs-ng loader and runtime |
| [#51](http://meriupol.local:8080/joseph/upquick/-/work_items/51) | done | Failed spawn counts toward CommandRate |
| [#52](http://meriupol.local:8080/joseph/upquick/-/work_items/52) | done | onDraw ctx width and height |
| [#53](http://meriupol.local:8080/joseph/upquick/-/work_items/53) | done | Forbidden roots collapse empty components |
| [#54](http://meriupol.local:8080/joseph/upquick/-/work_items/54) | done | Action argv rejects /usr/bin/dash and -lc |
| [#55](http://meriupol.local:8080/joseph/upquick/-/work_items/55) | review | Replay the draw list into a cached frame |
| [#56](http://meriupol.local:8080/joseph/upquick/-/work_items/56) | done | Calendar card |
| [#57](http://meriupol.local:8080/joseph/upquick/-/work_items/57) | done | Volume card |
| [#58](http://meriupol.local:8080/joseph/upquick/-/work_items/58) | review | Nested onResize throw keeps the draw list |

## Closed research

Issues #1–#13 are closed. Each note is a comment on the issue. The workflow label on a finished issue is `state::done`.

| Issue | Result |
| --- | --- |
| [#1](http://meriupol.local:8080/joseph/upquick/-/work_items/1) | Window classes and the height animation |
| [#2](http://meriupol.local:8080/joseph/upquick/-/work_items/2) | Shell design |
| [#3](http://meriupol.local:8080/joseph/upquick/-/work_items/3) | Survey of similar tools |
| [#4](http://meriupol.local:8080/joseph/upquick/-/work_items/4) | Omarchy concepts translated to X11 and JavaScript |
| [#5](http://meriupol.local:8080/joseph/upquick/-/work_items/5) | Threat model |
| [#6](http://meriupol.local:8080/joseph/upquick/-/work_items/6) | UI concepts |
| [#7](http://meriupol.local:8080/joseph/upquick/-/work_items/7) | Plugin contract |
| [#8](http://meriupol.local:8080/joseph/upquick/-/work_items/8) | Dismissal and handoff |
| [#9](http://meriupol.local:8080/joseph/upquick/-/work_items/9) | Click and scroll map |
| [#10](http://meriupol.local:8080/joseph/upquick/-/work_items/10) | Keyboard focus |
| [#11](http://meriupol.local:8080/joseph/upquick/-/work_items/11) | QuickJS confinement |
| [#12](http://meriupol.local:8080/joseph/upquick/-/work_items/12) | Loader boundary with up-plugin |
| [#13](http://meriupol.local:8080/joseph/upquick/-/work_items/13) | Window, focus, and animation limits |
