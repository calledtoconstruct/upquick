# UpQuick

UpQuick is the bar/shell for Up Linux. It opens X11 windows, animates them as they open and close, and hosts JavaScript plugins on drawing surfaces. A plugin asks the shell for a size and reads data sources the shell exposes. The shell owns the windows.

Omarchy plugins and Quickshell are the conceptual model. UpQuick does not load that QML.

The Up tree at `/home/joseph/code/up` stays unchanged until a design says how to swap polybar out.

## Issues

Workflow labels: `state::ready`, `state::doing`, `state::review`, `state::done`. An issue in `state::done` is closed.

| Issue | Track |
| --- | --- |
| [#1](http://meriupol.local:8080/joseph/upquick/-/work_items/1) | X11 windows and open/close animation |
| [#2](http://meriupol.local:8080/joseph/upquick/-/work_items/2) | Design. Starts after the research comments are in review |
| [#3](http://meriupol.local:8080/joseph/upquick/-/work_items/3) | Survey of similar open source tools |
| [#4](http://meriupol.local:8080/joseph/upquick/-/work_items/4) | Omarchy and Quickshell, translated to X11 and JavaScript |
| [#5](http://meriupol.local:8080/joseph/upquick/-/work_items/5) | Security of plugins, sizing, and data sources |
| [#6](http://meriupol.local:8080/joseph/upquick/-/work_items/6) | User interface concepts |
| [#7](http://meriupol.local:8080/joseph/upquick/-/work_items/7) | Plugin contract: drawing, size requests, data sources |

Research agents may open new issues when they find concrete gaps. Those issues start at `state::ready`.
