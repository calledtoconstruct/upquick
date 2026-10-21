# UpQuick shell design

Status: In review
Date: 2026-10-20
Issue: joseph/upquick#2
Inputs: closed research on #1 and #3–#7, decisions for #8–#13 in this document. #14 amends the base pack. #9 and #12 are revised in this document. Those issues stay closed.

## Summary

UpQuick is a Qt 6 process that replaces the Up polybar dock on X11 and i3. The shell creates every X window, paints the bar, and plays one short height reveal on a single popup. JavaScript plugins do not create windows. Each plugin is one `JSRuntime` from `quickjs-ng` (Arch extra), with a sealed host object and no POSIX or Qt bindings. A plugin draws into a content rectangle, asks for a content size in logical pixels, and reads plain snapshots the shell pushes.

Version 1 keeps today's top bar: one monitor, 24 pt. The right-hand modules are `cpu`, `memory`, `filesystem`, `network`, `volume`, `battery`, `weather`, `world-clock`, and `date`. The shell paints every label. Five first-party plugins draw cards. The date card is a month readout. The volume card is level and mute. The weather, world-clock, and battery cards read snapshots the shell pushes and do not call `invoke`. The system menu still launches the existing script. `up-plugin` and `up-bundle` stay data and are not on the loader path.

The proposal this design beats is one QuickJS runtime shared by the shell UI and every plugin. The shell UI is C++. Plugins do not share a runtime with the shell or with each other.

## Goals and non-goals

Goals:

- One managed dock and at most one override-redirect popup, both created by the shell.
- Open and close that popup with a height reveal that always finishes.
- Polybar parity for the current `config.ini` row, clicks, and poll intervals, except the parity deltas named below.
- A plugin API small enough to implement from this document: draw, `requestSize`, snapshots, pointer, `invoke`.
- Confine each plugin with the limits in #11 and the loader boundary in #12.
- Stay inside Arch `core` and `extra`. Target roughly 2010 hardware without blur, per-frame pixel scale, or a second full-screen window.

Budgets, not measurements on a 2010 machine. #1 did not profile one, and this design does not either.

- Steady RSS at or under 80 MiB with every default plugin loaded and no popup mapped. At or under 96 MiB while a popup is mapped.
- Bar mapped within 500 ms of process start. Plugin load runs after the bar is mapped.
- Engine heap cap 4 MiB per plugin (`JS_SetMemoryLimit`). Five default plugins are five heaps at that cap. Those heaps are an engine ceiling, not RSS, and they remain a measurement risk.
- One motion lasts at most 180 ms of intended duration and is forced settled by 250 ms of wall time. About 16 ticks at 16 ms. No strut change on those ticks.

Non-goals:

- Loading QML, Quickshell, Wayland layer-shell, or Hyprland.
- A plugin-painted bar slot, a stack of popups, a fullscreen overlay, or a bar on the bottom, left, or right.
- Replacing rofi or redesigning the system-menu tree.
- `polybar-msg` compatibility. Up does not call it. `enable-ipc` is not reimplemented.
- High DPI. Version 1 forces 96 DPI, scale 1, matching `dpi = 96` in `config.ini`.
- Media, MPRIS, bluetooth, Tailscale, speedtest, a wifi QR, Dropbox, a spinnable globe, city search, or any plugin that fetches its own URL. Omarchy's weather pill and the Elsewhen world clock are concepts only. Do not load their QML, do not port the globe, and do not give the plugin Hyprland keyboard focus.
- Editing `/home/joseph/code/up`, restarting the running bar, or installing packages. The swap into `joseph/up` is the last PR, later.

## Window model

Two X windows. A plugin never receives an X id, a display pointer, or a window constructor.

| | Bar | Plugin surface |
| --- | --- | --- |
| `WM_CLASS` instance / class | `upquick` / `UpQuickBar` | `upquick` / `UpQuickSurface` |
| EWMH type | `_NET_WM_WINDOW_TYPE_DOCK` | `_NET_WM_WINDOW_TYPE_POPUP_MENU` |
| `override_redirect` | False | True, set by the shell |
| Strut | `_NET_WM_STRUT` and `_NET_WM_STRUT_PARTIAL`, top edge only | None |
| Map | Mapped for the life of the process | Unmapped until open. Unmapped after close reaches 1 px |
| Animated | No | Yes |
| Input focus | No (`WindowDoesNotAcceptFocus`) | No |

Qt flags for the bar: `FramelessWindowHint` and `WindowDoesNotAcceptFocus`. Do not set `BypassWindowManagerHint`, `Popup`, or `ToolTip` on the bar. Those set `override_redirect` in the Qt 6.12 XCB backend, and i3 then ignores the strut.

There is no public `Qt::WindowType` for a dock. After `winId()` exists and before show, write the dock atom with `xcb_change_property` on the connection from `QNativeInterface::QX11Application`. `QXcbWindow::setWindowFlags` appends `_NET_WM_WINDOW_TYPE_NORMAL`. Re-apply the dock atom after any flag change. i3 treats the window as a dock if the list contains the dock atom.

Strut, set once before map, and rewritten only when the chosen output's geometry changes:

- Partial top width is `output.y + bar_height`, not `bar_height` alone. Other edges are 0. `top_start_x` and `top_end_x` span that output only, in root coordinates.
- Also set `_NET_WM_STRUT` to the same four widths. EWMH says the partial property wins when both are set.
- Never set both `top` and `bottom`. Never animate the strut.

Bar geometry at the forced 96 DPI: `height = 24pt` is 32 px (`24 * 96 / 72`). `border-size = 0` and `[global/wm]` margins are 0, so the strut thickness is 32 px. Width is the output width. Position is the output's top-left in root coordinates, not `(0, 0)`, because `QWindow::setPosition` is in the virtual desktop.

The popup uses `Qt::Popup | Qt::FramelessWindowHint | Qt::BypassWindowManagerHint` so it stays `override_redirect` across a later `setWindowFlags`. Set `_NET_WM_WINDOW_TYPE_POPUP_MENU` the same way as the dock atom. Do not use `DOCK` on this window. A managed normal, dialog, or utility window is reparented by i3, tiled or floated, focused, and bordered by `for_window [class=".*"] border pixel 2`. A height animation cannot win against i3 layout. Override-redirect is how the shell avoids that. It is not a plugin capability. See the #13 decision below.

Pointer hit-testing uses the window rectangle. The shell does not set an input shape larger than the window and does not create an input-only screen window.

### Which window version 1 creates

Enabling a plugin does not map a window. There is no `openSurface` in the version 1 API. The shell creates the popup lazily, unmapped, at startup or on the first open, and maps it only when it handles a left click on the date, volume, weather, world-clock, or battery module for an enabled plugin bound to that slot. A plugin call cannot create, map, restack, retype, or resize an X window.

### Monitor and process lifetime

One bar on one output, same selection as `configs/polybar/launch.sh`:

1. `MONITOR` if it names a connected output.
2. Otherwise the RandR primary.
3. Otherwise the first connected output.

On `XCB_RANDR_SCREEN_CHANGE_NOTIFY`, recompute once. Do not animate. If the pinned output is still connected, stay there. If it is gone, move to the primary, else the first connected output, rewrite the strut, and unmap any popup first.

A second output gets no bar and no strut. The bar still lists every workspace (`pin-workspaces = false`). Popups open only on the bar's output.

Early PRs lock `$XDG_RUNTIME_DIR/upquick-$UID.lock`, or `/tmp/upquick-$UID.lock` if the runtime dir is missing, with `flock -w 2`. They do not open `polybar-launch-$UID.lock` and do not honor or write the polybar defer file. When that flock fails, `launch.sh` runs `pkill -x polybar`. A second locker would make a theme reload kill the live bar and still not own the lock. These PRs must not do that. Two UpQuick processes still refuse to map two docks. The swap PR is what takes over the polybar lock and the defer file, by becoming the process `launch.sh` starts.

If another client is fullscreen, unmap the popup. The shell learns that from the i3 IPC `window` event it already holds, not from a walk of the X tree. `popup_during_fullscreen` does not cover override-redirect windows, and picom unredirect drops opacity. The bar stays.

### Chrome

The shell paints the bar: background, separators, module labels, workspace marks, and a 2 px accent underline under the module that owns the open popup. The underline is bar paint, not a window. The bar height does not change. Labels stay one line. JavaScript does not paint them. The weather label is the `weather` snapshot's `text`, or `—` when that snapshot is not available. The world-clock label is the fixed word `World`. It does not tick. The battery label stays the percent text already specified, including the urgent `! N%` form.

The shell paints the popup chrome. The plugin paints only the content rectangle.

- 4 px physical gap between the bar's bottom and the popup's top. `y` does not move during an open.
- 8 px physical margin from the output edges. The popup is centered on the module, then clamped. The date card, at the right edge, pins to the right margin and hangs left. A left-edge module would pin left. The popup never covers the bar and never crosses outputs.
- Content padding 8 logical px. A 1 px accent rule on the top edge, in the chrome.
- A static shadow, solid `#00000040`, 4 px pad on the left, right, and bottom, inside the window. It does not animate and it is not a blur. Clicks in the chrome, including the shadow pad, are not forwarded and do not dismiss.
- The input rectangle is the window. It is not larger.

Outer size is content plus padding, rule, and shadow pad. If that outer size would exceed the output rectangle below the bar, the shell reduces the content size and the grant reports the reduced content size.

## Open and close animation

Default motion is grow height, from #1. #6's 160 ms / 120 ms figures are not used. #7 assigns the motion curve to #1. The 80 ms horizontal handoff from #6 is kept, because #1 does not give handoff its own duration.

One `QElapsedTimer` on the GUI thread. Interval 16 ms. A late tick jumps to the eased value for the real elapsed time. One `setGeometry` per tick. No second timer, no thread, and no picom animation script.

The plugin is given the granted content size before the first frame and draws that layout once. The shell caches the frame and clips. Intermediate heights are not new grants and do not call `onDraw`. A remaining change of 2 px or less snaps.

X will not map a 0-size window. The hidden height is 1 px, then unmap. Unmap only after the close tick reaches 1 px.

| Motion | Duration | Curve | What moves |
| --- | --- | --- | --- |
| Open | 180 ms | ease-out cubic `1 - (1 - t)^3` | Height only, from 1 px to the granted outer height. `x`, `y`, and width are final on the first frame. Opacity stays 1. |
| Close | 140 ms | ease-in cubic `t^3` | Height from the current height to 1 px, then unmap. |
| Resize | at most 120 ms, at least one frame | ease-out cubic | From the current width and height toward the new grant. `y` stays. Duration is the time still left in the current motion, capped at 120 ms. |
| Handoff of `x` | 80 ms | ease-out cubic | `x` only, toward the new module's clamped anchor. Width and height use the resize row. |

Hard stop: if wall time since the motion's start exceeds 250 ms, jump to the end state on the next tick. Open and resize end settled. Close ends unmapped. A plugin cannot extend this.

Interruption:

- One target. A new `requestSize` replaces it. Several calls in one turn coalesce to the latest. The previous ticket is `superseded`. Finished motions stay finished.
- Close in the same turn as a size request wins. The size request is dropped.
- Close during open, or open during close, reverses from the current height. Do not play out the old motion. Do not unmap if a new open has already retargeted this window.
- A second close while closing is ignored.
- Width is not animated on the default open. A later request may retarget width on the same timer.
- Handoff does not unmap and does not play a close first. It aborts an in-flight reveal or close, swaps plugin content immediately, retargets `x` over 80 ms, and retargets size with the resize rule. One timer writes both. The state stays `Resizing` until the longer of the two deadlines finishes. One window does both jobs. The pointer grab and the Escape grab stay held across the handoff.

Slide-down and fade are not version 1. Slide can paint over the dock unless the shell clips or restacks every frame. Fade writes `_NET_WM_WINDOW_OPACITY`, and Up's picom rule for `popup_menu` forces `opacity = 1.0`, so a client fade is discarded. Picom's own map fade is about 340 ms (`fade-in-step = 0.03`, default `fade-delta` 10 ms) and the `popup_menu` rule already sets `fade = false`. Do not enable picom `animations` for size or position.

The popup-menu rule does not clear blur or dim. On the `glx` / `dual_kawase` profile that blur is the expensive part of the motion. The swap PR adds a picom rule for `class_g = "UpQuickBar"` and `class_g = "UpQuickSurface"`: `fade = false`, `shadow = false`, `blur-background = false`, `dim = 0`, `corner-radius = 0` on the surface. The rule must not assign `opacity`, so a later experiment can still set the client property. Version 1 does not depend on fade. Early PRs in this repository do not edit Up's picom files.

```mermaid
stateDiagram-v2
  [*] --> Closed
  Closed --> Revealing: shell handles a surface click
  Revealing --> Open: height reaches target
  Open --> Resizing: requestSize or handoff
  Revealing --> Resizing: requestSize or handoff
  Resizing --> Open: motion settles
  Revealing --> Closing: Escape, outside press, toggle, or close
  Open --> Closing: Escape, outside press, toggle, or close
  Resizing --> Closing: close wins
  Closing --> Revealing: a new open retargets before unmap
  Closing --> Closed: height is 1 px, then unmap
```

## Drawing surface and the JavaScript runtime

Package: `quickjs-ng` 0.17.0-1 in extra (`libqjs.so`, `quickjs.h`, about 1.3 MiB installed, glibc only). Paint with `qt6-base` 6.12: `QPainter`, fontconfig, FreeType, HarfBuzz, libpng, libjpeg. Do not link `qt6-declarative`, `qt6-webengine`, `webkit2gtk`, `gjs`, or a package named `quickjs`. That package is not in core or extra. `QJSEngine` is the larger engine and would put Qt objects next to the script. It is refused.

One `JSRuntime` and one `JSContext` per loaded plugin. The shell UI has none. Create the context with `JS_NewContextRaw`, then only `JS_AddIntrinsicBaseObjects` and `JS_AddIntrinsicJSON`. Do not call the separate intrinsics for Date, RegExp, Proxy, Promise, Map, TypedArrays, or Performance. Base objects already install `Function`, a global `eval`, `GeneratorFunction`, and BigInt. That is not permission to compile strings. Do not call anything in `quickjs-libc`. Do not call `JS_SetCanBlock(true)`. `Atomics.wait` stays illegal. Do not call `JS_ExecutePendingJob`. `queueMicrotask` callbacks never run, so a plugin cannot re-enter the shell from the job queue.

`JS_Eval` and the `Function` constructor both go through `JS_EvalInternal`, which throws "eval is not supported" until `JS_AddIntrinsicEval` sets `ctx->eval_internal` (`quickjs-ng` 0.17). The host needs that pointer to compile the plugin file. Order:

1. Add the two intrinsics, then `JS_AddIntrinsicEval`.
2. Before `JS_Eval` of the plugin, replace the global `eval`, `Function`, and `GeneratorFunction` (if present) with C functions that throw `TypeError`. Also set `Function.prototype.constructor` to that thrower. The properties are non-writable and non-configurable.
3. Then `JS_Eval` the file as `JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_STRICT`. The C API compiles it. The plugin's own `eval(...)` and `(function(){}).constructor(...)` hit the throwers and gain no bindings.

Install `JS_SetModuleLoaderFunc` with a loader that always fails. That rejects system modules (`std`, `os`), names ending in `.so`, and relative imports. A single script file has no import path. Do not evaluate it as a module.

The only C functions installed with `JS_NewCFunction` or `JS_SetPropertyFunctionList` are the host API below. Define them without `JS_PROP_WRITABLE` and without `JS_PROP_CONFIGURABLE`, then `JS_PreventExtensions` on the host object and on each surface object. Do not install a `QObject`. The plugin global may still gain its own functions. The host object may not.

There is no timer API. The shell calls hooks. One hook finishes before the next starts. JavaScript runs only on the GUI thread. Pulse and i3 callbacks marshal onto that thread before a snapshot is published.

### Host objects

```javascript
function load(shell) {
  shell.data.get(name)                 // latest snapshot, or pending
  shell.data.subscribe(name, fn)       // returns an idempotent unsubscribe
  shell.measureText(text, opts)        // legal before the first draw
  shell.invoke(id)                     // configured action, no extra arguments
  shell.onSurface = (surface) => {}    // shell calls this; the plugin does not open a window
}
```

`invoke` accepts one token matching `[a-z0-9-]{1,64}`. A second argument throws `CommandArgs`. An unknown id throws `UnknownCommand`. An id with no binding throws `CommandUnbound`. The shell executes a stored argv with `posix_spawn` and no shell, or runs an internal operation, and returns `{ ok: true }`. It does not return output. `~` in a stored default argv is expanded from the passwd home, not by a shell.

Surface handlers the plugin assigns: `onShow`, `onHide`, `onDestroy`, `onResize`, `onDraw`, `onPointer`. The plugin may call `surface.requestSize`, `surface.close`, and `surface.invalidate`.

| Step | Who | What the plugin sees |
| --- | --- | --- |
| create | Shell, on the user action | `onSurface(surface)`. State `created`. No X id. |
| show | Shell | `onShow` as the reveal starts. The plugin does not map. |
| resize | Plugin requests, shell animates | `requestSize` return value, then one `onResize` when the motion ends. |
| hide | Shell, or `close()` | Toggle, Escape, outside press, handoff, or `close()`. `onHide`. Drawing stops. The cached frame is clipped through the close. |
| destroy | Shell | `onDestroy`, then the object is dead. Later calls throw `SurfaceClosed`. |

`close()` from inside `onDraw` is deferred until `onDraw` returns. Handoff runs `onHide` and `onDestroy` on the old plugin before `onSurface` on the new one. The old plugin is not told that the X window was reused.

### Draw list

`onDraw` records an immediate-mode list. The shell replays it with `QPainter` only if `onDraw` returns. A throw drops the list and keeps the last good frame, plus a 2 px urgent stripe the shell draws. The list is capped at 2048 calls (`DrawLimit`). Clip-stack depth is capped at 8 (`ClipOverflow`).

```javascript
surface.onDraw = (ctx) => {
  ctx.fill(color)
  ctx.fillRect(x, y, w, h, color)
  ctx.strokeRect(x, y, w, h, color, lineWidth) // lineWidth defaults to 1
  ctx.fillText(text, x, y, opts)
  ctx.measureText(text, opts)                  // { width, height }
  ctx.drawImage(assetId, x, y, w, h)           // w, h optional
  ctx.clip(x, y, w, h)
  ctx.save()
  ctx.restore()
}
```

Coordinates are logical pixels, origin at the top-left of the content rect, y down. The shell clips every call to the content rect and to the revealed height. A plugin clip cannot escape that. `opts` is `{ font, size, color, align, baseline }`. `font` is `"ui"` or `"icon"` only. `size` is the em square in logical pixels. `align` is `left`, `center`, or `right`. `baseline` is `top`, `middle`, or `bottom`. `measureText` uses the same Qt font as `fillText`.

Colors are `#RRGGBB` or `#RRGGBBAA`. A bad color or text longer than 1024 characters throws `RangeError`. `drawImage` takes an asset id, not a path. The manifest may name up to 8 PNG files beside the script, no `..`, each edge at most 256 px. The shell decodes them. One PNG pixel is one logical pixel. No SVG and no network image. A missing id throws `AssetUnknown`.

No gradients, transforms, shadows, blur, or paths in the plugin list. `invalidate()` asks for one later `onDraw`. A data callback for a subscribed source also schedules one `onDraw`. Draws coalesce to one per turn.

### Pointer

```javascript
surface.onPointer = (event) => {
  // type: "down" | "up" | "wheel"
  // button: "left" | null
  // x, y: logical pixels in the content rect
  // delta: -1 or 1 for wheel, else 0
}
```

The shell hit-tests. It forwards left press, left release, and wheel on the content rect only. Right and middle are not forwarded. Move and hover are not in version 1. The bar click that opened the card is not forwarded. It has already become `onSurface`. This forwarding is not a plugin grab.

### Errors

A hook throw is caught at the runtime boundary. The shell logs the plugin id, the hook name, and the message, and does not enter another runtime. One throw does not unload the plugin. The subscription stays.

A hard stop (memory limit, stack limit, or interrupt) disables that runtime, destroys its surface, and leaves the process up. The bar remains.

## Size requests

```javascript
const grant = surface.requestSize({ width, height })
// { ticket, width, height, clamped, scale, phase: "granted" }
```

Units are logical pixels of the content rect, not the outer window and not the bar. There is no `along` axis in version 1. The plugin does not size the bar. `scale` is `dpi / 96`. Version 1 forces `dpi = 96`, so `scale` is 1. The plugin never passes physical pixels, points, or a fraction of the screen.

| Request | Result |
| --- | --- |
| Non-finite or negative | `RangeError` |
| Below 48 by 48 | Raised to 48 on that axis. `clamped` is true. |
| Above the max below | Cut to the max. `clamped` is true. Not rejected. |
| After close has started, or after destroy | `SurfaceClosed` |
| Second call while a target is in flight | Replaces the target. The previous ticket becomes `superseded`. |

Maximum content size, logical pixels, always below a full output:

- Width: `min(480, output_width - 16)`.
- Height: `min(320, output_height - bar_height - 4 - 8)` with `bar_height` 32 at 96 DPI.

480 by 320 is the cost example in #1 (about 600 KB of ARGB32). The gap and the margin are physical pixels and, at scale 1, the same numbers. The outer window adds chrome. If chrome would leave the output, content is reduced again and the grant changes. The plugin is told that content size. It never sets X geometry.

`surface.onResize` runs once when the motion ends:

```javascript
surface.onResize = (event) => {
  // phase: "settled" | "superseded" | "cancelled"
  // width, height: logical content size the shell committed
  // ticket
}
```

`settled` is authoritative. `surface.width` and `surface.height` update at `settled` and are 0 before the first one. The plugin paints `ctx`'s size. If `settled` differs from the grant, the shell calls `onDraw` again. `cancelled` is what close does to an in-flight ticket. A missing `requestSize` in `onSurface` uses 48 by 48.

## Data sources

Push, not poll. The plugin passes no path, query, device, or peer. `get` returns the latest snapshot. `subscribe` calls back when the shell has a new one. Snapshots are frozen JSON clones. A callback does not draw. The shell schedules `onDraw` after it returns. Destroying the realm unsubscribes.

An unknown name throws `UnknownSource`. A known source with no sample yet is `{ source, seq, available: false, reason: "pending" }`. Missing hardware is `{ available: false, reason: "missing" }` or `"unavailable"`. It is not a path the plugin may open. `seq` increases per source.

The shell may read proc, sysfs, the zoneinfo database, the i3 socket, and Pulse inside the process. It may also perform the one Open-Meteo GET specified for `weather`. Those file descriptors and that response body are not installed in the runtime. A plugin cannot open them.

| Source | Interval | When `available` | Fields |
| --- | --- | --- | --- |
| `time` | 1 s | always | `epochMs`, `text` (`YYYY-MM-DD HH:MM`), `iso`, and local `year`, `month` (1–12), `day`, `hour`, `minute`. No `Date` intrinsic, so the calendar must use these fields rather than interpret `epochMs` itself. The world-clock plugin must not interpret `epochMs` either. |
| `battery` | 30 s | a battery exists | `percent` 0–100, `charging`, `state` (`charging`, `discharging`, `full`, `unknown`), `low` (discharging and percent ≤ 15). No `BAT0` path. |
| `cpu` | 5 s | always on Linux | `percent` 0–100, one aggregate number |
| `memory` | 5 s | always on Linux | `percent`, `text` (short used string the bar shows) |
| `disk` | 60 s | `statvfs("/")` works | `freePercent`. The path is not a field. |
| `network` | 10 s | always | `up` boolean. `signal` is 0–100 or `null`. No interface name, address, or scan. |
| `volume` | on change | a default sink exists | `percent`, `muted`. Otherwise `reason: "unavailable"`. |
| `i3` | on event | the shell's i3 connection is up | `mode`, `workspaces`: `{ name, index, focused, visible, urgent }`. `index` is the 1-based sorted position. No output names and no window titles. |
| `theme` | on load and config change | always | `background`, `foreground`, `accent`, `urgent` as `#RRGGBB`, `fontFamily`, `iconFontFamily`, `fontSize` |
| `weather` | 30 min, plus once at startup | both coordinates are set and the response is usable | `place`, `condition`, `tempC`, `text`, `days`. No latitude, longitude, URL, or raw code. |
| `zones` | 1 s | always | `zones`: `{ label, hour, minute, text, dayOffset }`. No path. The plugin must not interpret `epochMs`. |

Defaults match `config.ini` `[colors]` and the 10 pt fonts: background `#1e1e2e`, foreground `#cdd6f4`, accent `#89b4fa`, urgent `#f38ba8`, `fontFamily` `DejaVu Sans Mono`, `iconFontFamily` `Symbols Nerd Font`, `fontSize` 13 logical px (10 pt at 96 DPI). The shell paints bar labels from these same snapshots, so the date on the bar and the date in the card cannot drift. Labels stay one line. The weather label is the `weather` snapshot's `text`, or `—` when `weather` is not available. The world-clock label is the fixed word `World` and does not tick. The battery label is unchanged.

### Base pack

| Plugin id | Slot | Snapshot it may read |
| --- | --- | --- |
| `calendar` | `date` | `time`, `theme` |
| `volume` | `volume` | `volume`, `theme` |
| `weather` | `weather` | `weather`, `theme` |
| `world-clock` | `world-clock` | `zones`, `theme` |
| `battery` | `battery` | `battery`, `theme` |

`calendar` and `volume` stay as already specified. This amendment does not re-specify those cards. `weather`, `world-clock`, and `battery` are the new cards. One runtime per slot. A user plugin on the same slot replaces the first-party one. The table is what each card reads. It is not a new filter on `get`. An unknown name still throws `UnknownSource`. The new cards do not need any other source, and they do not call `invoke`.

### Weather snapshot

Push every 30 minutes, and once at startup. The plugin passes no place, URL, query, or coordinate. The shell reads `$XDG_CONFIG_HOME/upquick/config.json`. The plugin does not. The keys are `weather.place` (a display string), `weather.latitude`, and `weather.longitude`.

If either coordinate is missing, the snapshot is `{ source: "weather", seq, available: false, reason: "unavailable" }` and the shell performs no HTTP request.

When both coordinates are set, the shell alone does one HTTPS GET to `https://api.open-meteo.com/v1/forecast`. The query sends the configured latitude and longitude, `current=temperature_2m,weather_code`, `daily=weather_code,temperature_2m_max,temperature_2m_min`, `forecast_days=3`, and `timezone=auto`. There is no API key. The configured coordinates leave the machine on that request. They are not copied into the snapshot.

On timeout, HTTP failure, or a bad body, the snapshot is `available: false` with `reason: "unavailable"`. The shell does not publish a partial object and does not keep a stale body.

Fields when `available` is true: `place` (the configured string), `condition` (`clear`, `cloudy`, `rain`, `snow`, `storm`, `fog`, or `unknown`), `tempC` (integer °C), `text` (at most 16 characters, for example `18°C`), and `days` (length 3) of `{ label, highC, lowC, condition }`. `label` is shell text: `Today`, then a short weekday. The shell maps WMO codes before the plugin sees the snapshot: 0 is `clear`; 1–3 are `cloudy`; 45 and 48 are `fog`; 51–67 and 80–82 are `rain`; 71–77 and 85–86 are `snow`; 95–99 are `storm`; otherwise `unknown`. The plugin must not see latitude, longitude, the URL, or the raw code.

### Zones snapshot

Push every 1 second. The shell computes it from the zoneinfo database. There is no network request. The plugin does not receive a path and must not interpret `epochMs`.

Config key `zones` is at most 6 objects `{ label, tz }` with an IANA name. When the key is absent, the shell uses UTC / `UTC`, New York / `America/New_York`, and Tokyo / `Asia/Tokyo`. The shell drops an invalid name. It keeps at most six valid entries, in order. It does not pass the filesystem path to the plugin.

Fields: `zones`, an array of `{ label, hour (0–23), minute, text (HH:MM, 24-hour, zero-padded), dayOffset (-1, 0, or 1 relative to the local `time` date) }`. No globe, no search, no 12-hour mode.

The shell picks one wireless interface for `network`: the first that is up, else the first. Wired-only means `up: false` and `signal: null` when disconnected from wireless, which matches `interface-type = wireless`. Battery identity stays inside the shell. The plugin sees the aggregate fields only.

Volume changes are shell operations on libpulse (extra), which is also how the shell reads the sink. PipeWire's Pulse server is the expected peer. The plugin cannot name a sink.

Default action ids, stored by the shell, not built by the plugin:

| Id | Default |
| --- | --- |
| `system-menu` | `/usr/local/share/up/configs/scripts/system-menu.sh` |
| `system-monitor` | `dex`, `~/.local/share/applications/system-monitor.desktop` |
| `disk-usage` | `alacritty`, `-e`, `ncdu`, the passwd home |
| `wifi` | `dex`, `~/.local/share/applications/wifi-controls.desktop` |
| `volume-up` | internal: +5 percentage points, clamped 0–100 |
| `volume-down` | internal: −5 |
| `volume-toggle-mute` | internal mute toggle |

`config.ini` does not set a volume step. Five points is the version 1 choice. A user binding in the UpQuick config replaces the default argv and is still executed without a shell and without plugin arguments. Workspace focus and workspace scroll stay in the shell and are not action ids.

## Security constraints

Adopted from #5. First-party and user-enabled plugins share this list. Shipping with the product is not a wider API. `up-plugin` and `up-bundle` are not actors.

Granted:

- Draw on the shell surface, clipped to it.
- `requestSize` inside the host min and max. The shell clamps, animates, and reports the grant.
- Read the snapshot fields above. No path, query, peer, coordinate, forecast URL, or raw WMO argument.
- Left press, left release, and wheel on that content rect, forwarded by the shell.
- Be called on the shell's clock.
- `invoke(id)` where the id selects a fixed argv or an internal operation.

Refused:

- A command string, an argv, or a shell snippet from the plugin.
- Creating, mapping, restacking, retyping, or resizing an X window.
- A size that covers the output.
- Keyboard focus, a pointer or keyboard grab, `override_redirect`, or an input shape larger than the window, as plugin capabilities.
- Opening a window without a shell-handled user action.
- Keeping an animation running, or queueing sizes so it never completes.
- Files, environment, clipboard, cookies, keystrokes, other clients' pixels or titles.
- Arbitrary D-Bus, raw i3 IPC, sysfs, netlink, or any socket.
- Another plugin's surface or JavaScript realm.
- QuickJS `std` or `os`, a native `.so`, Qt, or `QObject`.
- Loading or executing anything from an `up-plugin` or `up-bundle` directory.

### Decision #11: confinement

`quickjs-ng` 0.17 exports the C API #11 names. Bellard's manual, sections 2.3.1, 3.2, 3.3, 3.4.8, and 3.4.9, still describes those controls. The header comments say `JS_SetMemoryLimit` and `JS_SetMaxStackSize` treat 0 as off, so version 1 must not pass 0.

| Control | Value |
| --- | --- |
| Runtimes | One `JS_NewRuntime` per plugin. Not one runtime for the shell. Not one realm shared across plugins. |
| Memory | `JS_SetMemoryLimit(rt, 4 * 1024 * 1024)`. On failure, disable the realm. |
| Stack | `JS_SetMaxStackSize(rt, 256 * 1024)`. The header default is 1 MiB (`JS_DEFAULT_STACK_SIZE`). 256 KiB stays far under the 8 MiB thread stack so a stack-overflow backtrace cannot itself run off the C stack. |
| Interrupt | `JS_SetInterruptHandler`. Each hook entry arms a 100 ms wall deadline. The handler returns non-zero after that. 16 ms would false-trip a cold font measurement. An unbounded hook is what #5 refuses. |
| libc | Do not initialize `quickjs-libc`. Do not honor `--std`. The module loader fails every specifier, including `std`, `os`, and `*.so` (sections 2.3.1, 3.2, 3.3). |
| Host object | Granted functions only, non-writable, non-configurable, then `JS_PreventExtensions`. No Qt object. |
| `eval` | Not compiled out of packaged `libqjs`. `qjsc -fno-eval` is a CLI flag and does not apply. Call `JS_AddIntrinsicEval` so the host `JS_Eval` can compile the one script file. Before that call returns into the plugin, replace JS-visible `eval`, `Function`, `GeneratorFunction`, and `Function.prototype.constructor` with throwers. Those throwers see no extra bindings. The plugin cannot compile a string. |

On interrupt, memory exhaustion, or stack exhaustion during load, `onDraw`, `requestSize`, or a subscription callback: drop a partial frame, do not start a motion from a half-built size, disable that runtime, destroy its surface if it has one, log the plugin id, and keep the process. The other plugins are untouched.

### Decision #12: loader

The JavaScript loader reads only these trees:

- First-party: `/usr/local/share/upquick/plugins/<id>/`, or `UPQUICK_DATA` if set. This is not `/usr/local/share/up`.
- User: `$XDG_CONFIG_HOME/upquick/plugins/<id>/`, default `~/.config/upquick/plugins/<id>/`.

The manifest file is `upquick.json`, never `plugin.manifest` and never `bundle.manifest`. Fields: `id` (`[a-z0-9-]{1,64}`, must match the directory name), `slot` (`date`, `volume`, `weather`, `world-clock`, or `battery`), `entry` (a relative filename, default `main.js`), `assets` (at most 8 relative PNG names). Any other slot is rejected. No command string and no window type.

User code loads only when the id is listed in `$XDG_CONFIG_HOME/upquick/config.json` under `enabled`. First-party `calendar` (slot `date`), `volume` (slot `volume`), `weather` (slot `weather`), `world-clock` (slot `world-clock`), and `battery` (slot `battery`) are on by default. Each is skipped if listed in `disabled`. A user plugin and a first-party plugin on the same slot: the enabled user plugin wins, and only that runtime is created. One runtime per slot. This slot list revises closed issue #12. That issue stays closed.

Before open, `lstat` every path component. A symlink is a reject. `realpath` must stay inside the allowed root. `..`, an absolute entry, and a non-regular file are rejects. The executable bit is not a reason to run the file. The shell reads bytes and evaluates them in the confined runtime, or not at all.

Never read, even if a file there looks like JavaScript:

- `${XDG_STATE_HOME:-~/.local/state}/up/plugins`, including `available/` and `enabled/`. Root's Up state is `/var/lib/up/plugins`. `UP_STATE_DIR/plugins` is the same refusal when that variable is set.
- `~/.config/up-bundles/<id>/` and `~/.local/share/up-bundles/<id>/`.
- `/usr/local/share/up` and any directory whose Up manifest is `plugin.manifest` or `bundle.manifest`.

`up-plugin enable` writes a data file under the state directory. The JavaScript loader does not scan that directory, so enabling an Up data plugin cannot start a runtime. The loader does not source those files, does not execute a bundle, and does not widen the existing rule that an Up plugin command is one `up-*` name.

### Decision #13: window policy

| Case | Host decision | What the plugin observes |
| --- | --- | --- |
| Size | Clamp to the min and max above. Do not reject an oversize finite request. | The grant, then `onResize`. |
| Map, raise, type, strut | Shell only. Popup type is `POPUP_MENU`. Bar type is `DOCK`. | `onShow` / `onHide`. No atoms and no X id. |
| `override_redirect` | The shell sets it on the popup so i3 does not tile it. The plugin is not granted the flag and cannot change it. | Nothing. |
| Focus | The shell does not call `XSetInputFocus` or `XGrabKeyboard`. See #10. | No key events. |
| Grab | No grab API. The shell's own dismissal grab is #8 and is not forwarded as a capability. | Pointer events on its content rect only. |
| Input shape | Equal to the window. No screen-sized input window. | Coordinates inside the content rect. |
| Who creates a surface | Only a shell-handled left click on `date`, `volume`, `weather`, `world-clock`, or `battery`, and only for an enabled plugin on that slot. Enable alone does not map. Still one popup. | `onSurface` during that click. |
| Animation | Max intended duration 180 ms. Forced end by 250 ms. One in-flight target. Close cancels the ticket. | `settled`, `superseded`, or `cancelled`. Never a permanent `granted`. |

## UI concept adopted

Adopt concept 1 from #6, the anchored reveal. The module that was clicked owns the one card. The shell places it under that module, in the 4 px gap, centered then clamped. The bar stays 24 pt. The card is not an i3 window.

Drop:

- Concept 2, the fixed shelf. The card would ignore the module that was clicked.
- Concept 3, strut stretch. i3 would reflow tiled windows.
- A fullscreen or transparent overlay, including one extra overlay per monitor.
- `centerOnBar`, layer-shell slide, hover-to-open, swipe, and a Hyprland keyboard grab.
- A bottom, left, or right bar. The reveal grows down.
- Plugin-painted bar slots, a stack of surfaces, animated blur, and a two-axis scale.
- Right click and middle click as actions.

### Decision #8: dismiss and handoff

No screen-sized window. While the popup is mapped the shell holds:

1. `XGrabPointer` on the popup, `owner_events` true, both modes `GrabModeAsync`, `confine_to` none. Install it after the bar has handled the opening press and before the next turn of the event loop, so that press is not read again as an outside click. Presses on the bar still arrive at the bar, because the bar is the same client. Presses on another client's window, including a window on another monitor, are reported against the grab and are consumed.
2. `XGrabKey` for Escape on the root, passive, while the popup is mapped. The keycode is resolved from the keysym, with `AnyModifier`, and resolved again on a mapping notify. This is not `XGrabKeyboard`. Other keys still go to the focused client.

If Qt's popup flag installs a keyboard grab, the shell releases it after show and does not call `grabKeyboard`. The pointer grab is released on unmap. Both grabs are shell machinery. They are not in the JavaScript API.

| Input | Result |
| --- | --- |
| Left click on the owning module | Close. Toggle. |
| Left click on a different module among `date`, `volume`, `weather`, `world-clock`, and `battery` | Handoff. Same window, retarget `x`, do not unmap. |
| Left click on a workspace | Focus that workspace, and close. |
| Left click on system menu, cpu, disk, or network | Run that module's action, and close. |
| Left click on memory | Close. No other action. |
| Left click on `volume`, `weather`, `world-clock`, or `battery` when that slot's plugin is not loaded | Nothing. Does not open, close, or hand off. |
| Left click or any button press outside the bar and outside the popup, including on another monitor | Close. The press is consumed. The bar does not move. No popup opens on the other monitor. |
| Right or middle click on the bar or inside the popup | Ignored. Not forwarded. Does not dismiss and does not hand off. |
| Wheel on a workspace or on the volume label | The shell action below. Does not dismiss. |
| Wheel inside the content rect | Forwarded. Does not dismiss by itself. |
| Escape | Close. The key is not delivered to the plugin. |
| Plugin `close()` | Close. |

A click on another monitor is the outside-press row. There is no bar there to hand off to.

### Decision #9: clicks and scroll

Right, middle, and hover do nothing. Scroll inside an open card belongs to that plugin. Scroll on a label does not open a card.

| Module | Left click | Scroll while the card is closed |
| --- | --- | --- |
| system menu | `invoke("system-menu")`. Rofi stays. The glyph does not open a card. | Nothing |
| workspaces | Focus that workspace by its i3 name. Shell IPC, not a plugin. | Wrap, as `wrapping-scroll = true`. Shell sends `workspace "<name>"` for the next or previous sorted workspace. |
| cpu | `system-monitor` | Nothing |
| memory | Nothing | Nothing |
| disk | `disk-usage` | Nothing |
| network | `wifi` | Nothing |
| volume | Toggle the volume card if the volume plugin is loaded. If it is disabled, the click does nothing. | ±5 points, shell internal, whether or not the plugin is loaded. Does not open the card. |
| battery | Toggle the battery card if the battery plugin is loaded. If it is disabled, the click does nothing. | Nothing |
| weather | Toggle the weather card if the weather plugin is loaded. If it is disabled, the click does nothing. | Nothing |
| world-clock | Toggle the world-clock card if the world-clock plugin is loaded. If it is disabled, the click does nothing. | Nothing |
| date | Toggle the calendar card if the calendar plugin is loaded. If it is disabled, the click does nothing. | Nothing |

The calendar is a readout anchored to the date, not a day picker and not screen-centered. Six week rows, so changing the month does not change the size. Wheel steps the month. A left click on a day does nothing and does not close. Close is the date label again, Escape, an outside press, or a handoff.

The volume card shows the percent and mute, using the granted fields only. It does not list sinks, devices, or per-app streams. Those names are not in the #5 field list, and #7 does not publish them. Wheel on the card calls `volume-up` or `volume-down`. A left click on the mute control calls `volume-toggle-mute`. The card may still `requestSize` while open. Version 1's own volume layout does not need to grow. The grow path exists for the contract, not for a stream list.

The weather card reads the `weather` snapshot and `theme` only. It draws `place`, `condition`, `tempC`, `text`, and the three `days`. It does not see latitude, longitude, the forecast URL, or the raw WMO code. It does not call `invoke` and it does not fetch.

The world-clock card reads the `zones` snapshot and `theme` only. It draws each entry's `label`, `text`, and `dayOffset`. It must not interpret `epochMs`. There is no globe, no city search, no zoneinfo path, and no 12-hour mode. It does not call `invoke`.

The battery card reads the existing `battery` snapshot and `theme` only. It does not read a `BAT0` path. It does not call `invoke` and it does not run power actions.

Scroll on the weather label and scroll on the world-clock label do nothing. They do not open a card, change a value, or dismiss. The battery row above is the only #9 click row this amendment changes. Memory stays nothing. Cpu, disk, and network keep their commands. #9 stays closed.

The menu tree is unchanged. The weather, world-clock, and battery cards do not call `invoke`. Version 1 does not add a card whose job is to `invoke` and `close`.

### Decision #10: keyboard

Version 1 is pointer-only, plus Escape handled by the shell. The popup does not take keyboard focus. No key is forwarded. The clock does not use arrows, brackets, or a "today" key. Month changes are wheel events. The volume card does not use a key list. The weather card and the world-clock card do not use keys. The world-clock card has no 12-hour mode. There is no focus to restore on close, and a handoff does not move focus. There is no global summon shortcut. Super+Space stays on the system-menu script.

Escape works without focus because of the passive `XGrabKey` in #8, not because the popup becomes the key client.

## Omarchy concept map

Omarchy is a map of jobs, not a runtime. Do not load its QML. The weather pill and the Elsewhen world clock are concepts only. Do not port the globe, do not add city search, and do not give the plugin Hyprland keyboard focus.

| Omarchy kind or API | Version 1 |
| --- | --- |
| Plugin manifest | `upquick.json` names a script and a slot. It does not name QML and it does not create a window. |
| `bar` | The shell's dock. A plugin cannot replace it. |
| `bar-widget` | Not a JavaScript surface in version 1. #6 and #7 refuse plugin-painted slots. The shell paints the label. #4's `along` size request is not in this API. |
| `panel` | The one popup. The plugin draws and requests a content size. |
| `overlay` | No version 1 kind. No fullscreen plugin window. |
| `menu` | Not a plugin kind. The system-menu click runs the configured argv. |
| `service` | Not a plugin. The shell collects the fact and pushes a snapshot. |
| First-party vs user | Same capability list. Different directories and a default-on bit. Not one unsandboxed scene. |
| `requestPopout` / `releasePopout` | The shell opens one card. `onSurface` and `close`. A plugin does not see the other owner. |
| Theme and font | The `theme` snapshot. The plugin does not set the system font or the window chrome. |
| Bar edge and thickness | Shell configuration. Top dock, 32 px. Plugins cannot move it. |
| Clicks | The shell hit-tests. Version 1's meaning per module is #9, not "whatever the plugin decides" for the bar label. |
| Tooltips | Not in version 1. No tooltip window. |
| `run(command)` | `invoke(id)`. Never a string the plugin assembled. |
| `Model.js` | Pure logic inside the plugin, over values the shell already handed over. |

No layer-shell, `WlSessionLock`, `HyprlandFocusGrab`, Quickshell service objects, `omarchy-shell` IPC, QML hot reload, or a shared scene graph.

## Version 1 polybar parity

Source: `/home/joseph/code/up/configs/polybar/config.ini`. Left: `system-menu`, `i3`. Right: `cpu`, `memory`, `filesystem`, `network`, `volume`, `battery`, `weather`, `world-clock`, `date`. `weather` and `world-clock` are shell-painted labels inserted immediately left of `date`. They are not polybar modules. Separator `|` in the accent color. Width 100% of one output. Height 32 px. Background and foreground from `[colors]`. Labels stay one line.

| Polybar module | Bar paint | Click and scroll | Delta |
| --- | --- | --- | --- |
| `system-menu` | Glyph ``, accent | Left runs the same script, without a shell | No card |
| `i3` | Index labels, focused and urgent colors, mode pill when mode is not `default` | Click focuses, scroll wraps, all workspaces | Shell speaks i3 IPC itself. Names stay in the snapshot. |
| `cpu` | Icon plus aggregate percent | Left opens the system monitor | Interval stays 5 s |
| `memory` | Icon plus used text | None | Interval stays 5 s |
| `filesystem` | Icon plus free percent of `/` | Left runs `ncdu` of the home directory | The snapshot has no path |
| `network` | Icon plus signal, or `down` in urgent | Left opens wifi controls | No interface name |
| `volume` | Percent, or `Muted` in urgent | Scroll changes the level. Left opens the card | New card. Step is 5, not a polybar default. |
| `battery` | Percent. `low` uses the urgent form `! N%` | Left toggles the battery card when that plugin is loaded. If it is disabled, the click does nothing. Scroll does nothing. | Label text is unchanged. `low` is ≤ 15 while discharging. `config.ini` does not set `low-at`. No `BAT0` in the snapshot. The card reads this snapshot only and does not call `invoke`. |
| `weather` | Snapshot `text`, or `—` when not available | Left toggles the weather card when that plugin is loaded. Scroll does nothing. | Not a polybar module. The shell paints the label. |
| `world-clock` | The fixed word `World`. It does not tick. | Left toggles the world-clock card when that plugin is loaded. Scroll does nothing. | Not a polybar module. The shell paints the label. |
| `date` | `YYYY-MM-DD HH:MM` with the calendar icon | Left opens the readout | New card. The bar text still matches `date = %Y-%m-%d %H:%M`. Tick is 1 s so the card and the label match. Polybar's module interval is 15 s. |

The shell does not implement `cursor-click`, `cursor-scroll`, `line-size`, `radius`, or `enable-ipc`. `screenchange-reload` is the RandR behavior above, without restarting the process.

## Alternatives considered

One shared `JSRuntime` for the shell and every plugin. Fewer heaps, and it fails #5: a plugin could read another plugin's objects, and a shell UI written in that runtime would hand the plugin the same global. Rejected. The shell UI stays C++. One runtime per plugin is the isolation boundary.

`QJSEngine` from `qt6-declarative`. It is what Quickshell and Plasma embed, and #3 says to use it unless the contract picks another extra library. #7 picks `quickjs-ng` and refuses `QJSEngine`, because `newQObject` is a path back into the process. Rejected. The contract wins over the survey's default.

`qt6-webengine`. A Chromium paint target of hundreds of mebibytes. It misses the 2010 budget and #6's refusal of a GPU shell. Rejected. `gjs` pulls GTK and is the AGS runtime, not this one. Rejected.

Fade, or picom's map fade, as the open animation. Up's `popup_menu` rule forces opacity 1 and disables picom fade, and a compositor fade is not under the shell's interruption rules. Rejected. Slide-down stays a documented non-default from #1. Height grow does not cover the bar.

Concept 2 and concept 3. Rejected in the UI section. A plugin-built command string, which is Omarchy `run(command)`. Rejected in the capability list.

## Key Decisions

1. **Qt owns both windows. JavaScript does not.** The bar is a managed dock with a one-edge partial strut. The popup is override-redirect `POPUP_MENU` with no strut. The flag is a host requirement so i3 will not tile the card. #13 does not grant that flag to the plugin.
2. **Motion is height grow.** Open 180 ms ease-out cubic. Close 140 ms ease-in cubic to 1 px, then unmap. Resize at most 120 ms. Handoff moves `x` over 80 ms and does not unmap. Wall-clock cap 250 ms. One target. Close wins.
3. **`quickjs-ng`, one `JSRuntime` per plugin, none for the shell.** Not `QJSEngine`, not a web view, not one shared heap. Memory 4 MiB, stack 256 KiB, hook deadline 100 ms, no `std` / `os`. The host may compile the script. The plugin's `eval` and `Function` throw. The host object is sealed. Jobs are not drained.
4. **Concept 1, five cards, still one popup.** Date opens a fixed month readout. Volume opens level and mute. Weather, world-clock, and battery open cards on the `weather`, `zones`, and `battery` snapshots. Those three do not call `invoke`. Memory stays nothing. Cpu, disk, and network keep today's commands. Rofi stays. Streams, device names, coordinates, and raw weather codes are not plugin-visible fields.
5. **Dismissal is a shell pointer grab with `owner_events`, plus a passive Escape key grab.** No fullscreen window, no keyboard focus, no `XGrabKeyboard`. Outside presses are consumed, including on another monitor. The bar stays clickable so workspace focus and handoff still happen.
6. **The loader's only roots are `/usr/local/share/upquick/plugins` and `$XDG_CONFIG_HOME/upquick/plugins`.** `upquick.json` is the manifest. Up's state directory, `plugin.manifest`, `bundle.manifest`, and `up-bundles` are never read. Symlinks are rejected. User scripts require `enabled`. Slots are `date`, `volume`, `weather`, `world-clock`, and `battery`. Any other slot is rejected. First-party calendar, volume, weather, world-clock, and battery are default-on, honor `disabled`, and use the same capability list. One runtime per slot. A user plugin on the same slot wins.
7. **Size is logical content pixels, clamped, not rejected.** Minimum 48 by 48. Maximum `min(480, output_width - 16)` by `min(320, output_height - bar - gap - margin)`. Scale is 1. The plugin is told the grant.
8. **Data is eleven push snapshots.** The original nine stay, including the local `time` fields and the rule that a calendar must not interpret `epochMs`. `weather` and `zones` are added. No snapshot gains a sink name, an interface name, a window title, or a coordinate. Intervals for the nine match polybar except time at 1 s. Volume writes go through shell-owned libpulse operations or a stored argv, never a plugin string. The weather, world-clock, and battery cards do not call `invoke`.
9. **Early PRs stay in `joseph/upquick` and do not touch the running Up bar.** They use `upquick-$UID.lock`, not the polybar lock. The last PR, later, swaps the launcher inside `joseph/up`, takes over that lock and the defer file, and adds the picom class rules.

### Risks

| Risk | Severity | Mitigation |
| --- | --- | --- |
| Qt's `Popup` flag grabs the keyboard and breaks #10 | Major | After show, release any keyboard grab. Test that a letter key still reaches the previously focused client. |
| Picom blurs the unfocused popup on the glx profile | Major | Swap PR sets `blur-background = false` for both classes. Version 1 does not animate blur and does not depend on fade. |
| Strut `top` uses 32 instead of `output.y + 32` | Major | Formula in the window section. Unit test with a non-zero output origin and a second output that must not be reserved. |
| A plugin hook does not return | Major | 100 ms interrupt disables that realm only. Process and bar stay up. Test with a busy loop. |
| Steady RSS exceeds 80 MiB because of Qt | Minor | Measure in the first PR on the dev machine. The 2010 figure is a budget, not a claim that it was measured. |
| `JS_SetMemoryLimit` accounts engine malloc, not RSS | Minor | The 4 MiB cap is the confinement control. Five heaps at that cap are an engine ceiling, not process RSS. The 80 MiB figure is process RSS with every default plugin loaded and no popup. Do not treat the heaps and the RSS budget as one number. That remains a measurement risk, not a new product choice. |

## Open Questions

None. #8, #9, #10, #11, #12, and #13 are decided above. #14 amends the #9 battery row and the #12 slot list in this document. Those issues stay closed. RSS on a 2010 machine is a measurement for the test plan, not a product choice. Five 4 MiB heaps are an engine ceiling, not RSS, and the same measurement risk. `polybar-msg` is out of scope, not an open question.

## PR Plan

Early PRs are in `joseph/upquick` only. They do not edit `/home/joseph/code/up`, do not `pkill` polybar, and do not reload i3. A reviewer runs tests against Xvfb (`xorg-server-xvfb` is already in extra; do not install it from a PR) or against off-screen unit tests. `QT_QPA_PLATFORM=xcb` with that private `DISPLAY`.

### PR 1. Map one dock

Components: `src/main.cc`, `src/bar/`, `src/x11/atoms.cc`, process lock. No JavaScript and no popup.

Dependencies: none.

A reviewer can see, on Xvfb: one mapped window, class `UpQuickBar`, dock atom present, `override_redirect` clear, a partial top strut of `output.y + 32` spanning that output only, and a second run refusing `upquick-$UID.lock`. The polybar lock file is not created or locked. A fixture output at a non-zero origin does not reserve the root's `y = 0` band.

### PR 2. Paint the polybar row

Components: `src/data/` (time, battery, cpu, memory, disk, network, volume via libpulse, i3 IPC, theme), `src/bar/layout.cc`.

Dependencies: PR 1.

A reviewer can see the nine polybar labels, the separator, workspace focus and wrap, and the four command ids spawning a recorded argv with no shell. Volume scroll changes a fake sink by 5 without opening a window. Snapshots for a missing battery and a missing sink are `available: false`. No plugin is loaded. The `weather` and `world-clock` labels, the Open-Meteo GET, and the zoneinfo conversion are not this PR.

### PR 3. Animate one popup

Components: `src/surface/`, `src/animate/`. A C++ test driver stands in for the plugin.

Dependencies: PR 1. Module rectangles may be fixtures until PR 2. PR 5 is what joins the real layout to this window.

A reviewer can see class `UpQuickSurface`, `override_redirect`, `POPUP_MENU`, no strut, height 1 to the grant in 180 ms, unmap after the 140 ms close, retarget when a second size arrives, close winning over a size request, and no keyboard grab left held. Escape and an outside press unmap. A second module click moves `x` without an unmap in between. The motion stays in `Resizing` until the 80 ms and 120 ms deadlines have both elapsed. Another monitor's press unmaps and does not move the bar. The lock file is `upquick-$UID.lock`, not the polybar lock.

### PR 4. Confine quickjs-ng and the loader

Components: `src/js/runtime.cc`, `src/loader/`. Fixture scripts, not the real calendar yet.

Dependencies: none for the loader and the runtime unit tests. Integration with a window depends on PR 3.

A reviewer can see one runtime per fixture, a failed import of `std`, `os`, and `foo.so`, no `eval` on the global, a sealed host, a busy loop disabled inside 100 ms with the process still alive, and a 4 MiB allocation failure disabling only that runtime. A tree containing `plugin.manifest`, a symlink `main.js`, and a path under `up-bundles` or `~/.local/state/up/plugins` does not start a runtime. A user id loads only when `enabled` lists it. A slot other than `date`, `volume`, `weather`, `world-clock`, or `battery` does not start a runtime.

### PR 5. Date and volume cards

Components: `plugins/calendar/`, `plugins/volume/`, draw-list replay, pointer forward, `requestSize`.

Dependencies: PR 2, PR 3, PR 4.

A reviewer can see a left click on the date open a six-row readout clipped during the reveal, a wheel step that does not change the grant, and a volume card that shows percent and mute and calls the internal volume ids. Right click does nothing. The bar label and the card use one `time` snapshot. Handoff from date to volume destroys the first surface object and reuses the window. This PR does not add the weather, world-clock, or battery plugins. The design's handoff set is `date`, `volume`, `weather`, `world-clock`, and `battery`.

### PR 6. Swap the Up launcher, later

Components: `joseph/up` only: the bar `exec_always` target, the switch from `upquick-$UID.lock` to the polybar lock and defer file in `launch.sh`, and the picom class rules named in the animation section. No i3 `for_window` change. The dock is not a normal window, and the popup is override-redirect, so the existing border rule does not apply. This PR is the first time UpQuick may take the polybar lock, and it does that by becoming the process `launch.sh` starts, not by killing a running polybar from this repository.

Dependencies: PR 1 through PR 5, reviewed in this repository.

A reviewer can see a single UpQuick dock after login, polybar not started, the defer file still suppressing a double start during theme reload, and picom not blurring `UpQuickSurface`. Rollback is pointing `exec_always` back at polybar. This PR is not part of the early series.

### Later, not this amendment

PR 5 stays calendar and volume only. PR 6 stays the launcher swap in `joseph/up`. The three new plugins land later in this repository as `plugins/<id>/upquick.json` and `plugins/<id>/main.js` for `weather`, `world-clock`, and `battery`. They do not modify `/home/joseph/code/up`. The Open-Meteo GET and the zoneinfo conversion are later shell work in the data-source module. They are not PR 1, they are not added to PR 2's nine sources, and they are not this issue.

## Test plan

Unit tests, no X:

- Easing at t = 0, 0.5, and 1 for open, close, and resize. A tick whose elapsed time already past the duration returns the end state. Elapsed time past 250 ms returns the end state.
- Clamp: 0, 47, 48, 480, 481, a non-finite width, a negative height, and an output shorter than the bar. Oversize is `clamped: true`, not an error.
- Anchor: a module at the right edge pins `x` to `output.x + output_width - 8 - outer_width`. A module at the left pins to `output.x + 8`. `y` is `output.y + 32 + 4`.
- Strut: output at `(1920, 0)` reserves `top = 32` only on that output's x range. Output at `(0, 200)` reserves `top = 232`. Both edges non-zero is a test failure if constructed.
- Loader rejects: symlink, `..`, `plugin.manifest` as the entry, a file under `up/plugins/enabled`, a file under `.config/up-bundles/demo`, an id that is not in `enabled`, a slot other than `date`, `volume`, `weather`, `world-clock`, or `battery`.
- Runtime: `eval("1")`, `Function("return 1")`, and `(function(){}).constructor("return 1")` throw. `import("std")` and `import("os")` fail. Host `invoke` is not writable. A loop that never returns is disabled. A second runtime still evaluates. A `queueMicrotask` callback has not run when the hook returns. The host was still able to compile the fixture, which is the C `JS_Eval` path.
- Snapshot shape: each source's allowed keys, and no extra keys for path, address, title, sink name, interface name, window title, or coordinate. `weather` has no latitude, longitude, URL, or raw WMO code. `zones` has no zoneinfo path. `seq` increases. Mutation of a returned object does not change the next `get`. A calendar or world-clock test must not interpret `epochMs`.

Xvfb tests, private display, not the session bar:

- PR 1 atoms and the lock, including the defer file.
- PR 2 label text for a scripted i3 and a scripted Pulse connection. Command ids record argv and do not invoke `/bin/sh`.
- PR 3 timing: unmap happens only after the height is 1. A size request during close does not leave the window mapped. Handoff does not deliver an `UnmapNotify` between the two owners. `XGrabKeyboard`'s grab window is not the popup. Escape unmaps. A button press on a second screen's window unmaps.
- PR 5: the draw list is not replayed per tick (spy on `onDraw` count: one for the open, plus one if `settled` differs). An `onDraw` throw keeps the previous frame. `requestSize` during close throws `SurfaceClosed`.

Process budget, recorded in PR 1 and rechecked in PR 5, on the dev machine: RSS at or under 80 MiB with every default plugin loaded and the popup unmapped, at or under 96 MiB with the popup mapped, bar mapped within 500 ms. A miss fails the test. It does not silently move the budget. PR 5 loads calendar and volume and rechecks this same budget. The five-plugin figure is that same budget once weather, world-clock, and battery are loaded, not a higher cap. Five heaps at the 4 MiB engine cap are not the RSS number.

Failure cases from #1 that the tests must include: strut ignored because the bar was override-redirect (the test asserts the bit is clear), output disappearing mid-motion (unmap, then one strut rewrite), and a negative output origin still clamping inside that output rather than against `(0, 0)`.

Logging: stderr, prefix `upquick`, one line per map, unmap, and plugin disable. No log file under the home directory and no network telemetry. A disable line names the plugin id and the stop reason (`interrupt`, `memory`, `stack`, or the hook error). That is the version 1 observation surface.
