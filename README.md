# UpQuick

UpQuick is the bar/shell for Up Linux. The shell opens the X11 windows and animates a popup open and closed. JavaScript plugins draw on a surface, ask the shell for a size, and read data the shell exposes.

Omarchy and Quickshell are the conceptual model. This project does not load that QML.

The design is [docs/design.md](docs/design.md). It was written from the closed research issues. The Up tree at `/home/joseph/code/up` stays unchanged until PR 6 in that design.

## Base plugin pack

`docs/design.md` includes the base pack. Five first-party cards draw snapshots: calendar, volume, local weather, a world clock, and a battery detail. The shell owns the weather request and the zone calculation. Issues #18–#36 were the first adversarial pass (`7145a61b`). Issues #37–#39 were the second (`d1077d4`). The dock, PR 1, is on `main` at `aad3ea62`. Plugin issues stay ready until the quickjs-ng loader in issue #43 exists. Do not install quickjs-ng from this tree.

| Issue | State | Work |
| --- | --- | --- |
| [#14](http://meriupol.local:8080/joseph/upquick/-/work_items/14) | done | Slots and snapshots for the pack |
| [#15](http://meriupol.local:8080/joseph/upquick/-/work_items/15) | ready | Local weather card |
| [#16](http://meriupol.local:8080/joseph/upquick/-/work_items/16) | ready | World clock card |
| [#17](http://meriupol.local:8080/joseph/upquick/-/work_items/17) | ready | Battery card |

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
