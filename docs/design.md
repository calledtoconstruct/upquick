# UpQuick shell design

Status: In review
Date: 2026-10-20
Issue: joseph/upquick#2
Inputs: closed research on #1 and #3–#7, decisions for #8–#13 in this document. #14 amends the base pack. #9 and #12 are revised in this document. Those issues stay closed.

## Summary

UpQuick is a Qt 6 process that replaces the Up polybar dock on X11 and i3. The shell creates every X window, paints the bar, and plays one short height reveal on a single popup. JavaScript plugins do not create windows. Each plugin is one `JSRuntime` from `quickjs-ng` (Arch extra), with a sealed host object and no POSIX or Qt bindings. A plugin draws into a content rectangle, asks for a content size in logical pixels, and reads plain snapshots the shell pushes.

Version 1 keeps today's top bar: one monitor, 24 pt. The right-hand modules are `cpu`, `memory`, `filesystem`, `network`, `volume`, `battery`, `weather`, `world-clock`, and `date`. The shell paints every label. Five first-party plugins draw cards. The date card is a month readout. The volume card is a level slider, plus and minus, and mute. The weather, world-clock, battery, and calendar cards read snapshots the shell pushes and do not call `invoke`. The system menu still launches the existing script. `up-plugin` and `up-bundle` stay data and are not on the loader path.

The proposal this design beats is one QuickJS runtime shared by the shell UI and every plugin. The shell UI is C++. Plugins do not share a runtime with the shell or with each other.

## Pieces

```mermaid
flowchart LR
  qt["Qt host src/main.cc UpQuickBar"] --> runtime["QuickJS src/js/runtime.cc"]
  runtime --> plugins["plugins upquick.json and main.js"]
  qt --> surfaces["src/surface/surface.cc"]
  plugins --> surfaces
```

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
- The 500 ms budget is for the case where at least one output is connected: the bar is then mapped within 500 ms of process start, on the output the UpQuick placement chooses, even when the pin is empty or names an output that is not connected. If no output is connected, do not map and retry on the next RandR notify, and that wait is not a miss. Plugin load runs after the bar is mapped. The Open-Meteo GET starts after that map and must not delay it.
- Engine heap cap 4 MiB per plugin (`JS_SetMemoryLimit`). Five default plugins are five heaps at that cap. Those heaps are an engine ceiling, not RSS, and they remain a measurement risk.
- File reads have their own process RSS bounds, and those bounds are not the 4 MiB engine heap. Decision #12 caps the entry script at 64 KiB, `upquick.json` at 4 KiB, `config.json` at 16 KiB, and each PNG at 64 KiB. Do not raise the 80 MiB or 96 MiB figures to make room for a larger file.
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
| Map | Mapped while a connected output is selected. Not mapped when no output is connected | Unmapped until open. Unmapped after close reaches 1 px |
| Animated | No | Yes |
| Input focus | No (`WindowDoesNotAcceptFocus`) | No |

Qt flags for the bar: `FramelessWindowHint` and `WindowDoesNotAcceptFocus`. Do not set `BypassWindowManagerHint`, `Popup`, or `ToolTip` on the bar. Those set `override_redirect` in the Qt 6.12 XCB backend, and i3 then ignores the strut.

There is no public `Qt::WindowType` for a dock. After `winId()` exists and before show, write the dock atom with `xcb_change_property` on the connection from `QNativeInterface::QX11Application`. `QXcbWindow::setWindowFlags` appends `_NET_WM_WINDOW_TYPE_NORMAL`. Re-apply the dock atom after any flag change. i3 treats the window as a dock if the list contains the dock atom.

Strut, set once before map, and rewritten only when the chosen output's geometry changes:

- `_NET_WM_STRUT_PARTIAL` top is `output.y + 32`, and the partial x range is that output (`top_start_x = output.x`, `top_end_x = output.x + output_width - 1`). Other edges are 0. The top value is the distance from the root edge, not a second bar height. i3 reserves the output that contains the dock window, at the window's 32 px height. Setting this property does not place the window.
- Also set `_NET_WM_STRUT` to the same four widths. EWMH says the partial property wins when both are set.
- Never set both `top` and `bottom`. Never animate the strut.

24 pt at 96 DPI is 32 px (`24 * 96 / 72`). That is one height, not two. `border-size = 0` and `[global/wm]` margins are 0, so the bar height and the reserved thickness are that same 32 px. Place the dock at `x = output.x`, `y = output.y`, width = output width, height = 32. i3 reserves the output that contains the dock window, so the window must sit on that output, including when `output.y` is negative or not zero. Do not place the dock at `(0, 0)` unless that is the output origin. `QWindow::setPosition` is in the virtual desktop.

Qt::Popup is refused. Version 1 does not use `Qt::Popup`. That flag forwards presses to Qt's popup machinery before the bar sees them, so handoff and toggle never run. The shell creates a plain Qt window (`FramelessWindowHint` and `WindowDoesNotAcceptFocus` only; not `Popup`, `ToolTip`, or `BypassWindowManagerHint`), then sets override-redirect and `_NET_WM_WINDOW_TYPE_POPUP_MENU` itself, the same way as the dock atom. Re-apply both after any flag change so a later `setWindowFlags` cannot clear them. Do not use `DOCK` on this window. A managed normal, dialog, or utility window is reparented by i3, tiled or floated, focused, and bordered by `for_window [class=".*"] border pixel 2`. A height animation cannot win against i3 layout. Override-redirect is how the shell avoids that. It is not a plugin capability. See the #13 decision below.

Pointer hit-testing uses the window rectangle. The shell does not set an input shape larger than the window and does not create an input-only screen window.

### Which window version 1 creates

Enabling a plugin does not map a window. There is no `openSurface` in the version 1 API. The shell creates the popup lazily, unmapped, at startup or on the first open, and maps it only when it handles a left click on the date, volume, weather, world-clock, or battery module for an enabled plugin bound to that slot. A plugin call cannot create, map, restack, retype, or resize an X window.

### Monitor and process lifetime

One bar on one output. Startup pins the `MONITOR` value `configs/polybar/launch.sh` actually exports, in this order, and does not use the RandR primary or the first output of a longer list:

1. If `MONITOR` is non-empty, export that name unchanged and pin it. The script does not query RandR and does not check that the name is connected. A missing or disconnected name is still exported and is still the pin.
2. If `MONITOR` is unset or empty and `xrandr` is on `PATH`, run `xrandr --query`. When the number of lines containing ` connected` is exactly one, set `MONITOR` to the first field of the first such line, export it, and pin that output. A primary flag on that line is ignored.
3. Otherwise leave `MONITOR` unset. That is the unset-or-empty case when `xrandr` is missing, the query fails or shows no connected output, or more than one output is connected. No output is chosen in this step.

`configs/polybar/config.ini` has `monitor = ${env:MONITOR:}`, so an unset `MONITOR` is an empty `monitor` value. The three steps above are only the pin. A non-empty `MONITOR` is kept even if that name is not connected. An empty `MONITOR` is set only when exactly one output is connected. That step still does not read the RandR primary. UpQuick then places the dock before the first map, because a dock cannot map without a rectangle and the 500 ms budget still applies when any output is connected. If the pin names a connected output, place the dock there. If the pin is empty, or it names an output that is not connected, place the dock on the RandR primary when that output is connected, otherwise on the first connected output in RandR order (the order `xrandr --query` lists outputs, not name order and not x position). That placed output is the selected output, and the dock and strut sentences above apply to it. `launch.sh` does not do this fallback. If no output is connected, do not map and retry on the next RandR notify.

On `XCB_RANDR_SCREEN_CHANGE_NOTIFY`, recompute once. Do not animate. Choose the selected output again with the UpQuick placement paragraph above, which is the same rule when the pin is empty or the pinned output is gone: the pin if that output is connected, otherwise the RandR primary when that output is connected, otherwise the first connected output in RandR order. Version 1 still has one bar on the selected output. A change that moves or resizes the selected output repositions the dock to `x = output.x`, `y = output.y`, width = output width, height = 32, rewrites the strut, and unmaps the popup. Do not leave the override-redirect window on the old root coordinates. A screen change that does not move or resize the selected output does not unmap the popup. If the selected output changes, place the one dock on the new output the same way, rewrite the strut, and unmap the popup first. If no output is connected, unmap the dock if it is mapped, do not write a strut, and retry on the next RandR notify.

A second output gets no bar and no strut. The bar still lists every workspace (`pin-workspaces = false`). Popups open only on the bar's output.

Early PRs lock `$XDG_RUNTIME_DIR/upquick-$UID.lock`, or `/tmp/upquick-$UID.lock` if the runtime dir is missing, with `flock -w 2`. They do not open `polybar-launch-$UID.lock` and do not honor or write the polybar defer file. When that flock fails, `launch.sh` runs `pkill -x polybar`. A second locker would make a theme reload kill the live bar and still not own the lock. These PRs must not do that. Two UpQuick processes still refuse to map two docks. The swap PR is what takes over the polybar lock and the defer file, by becoming the process `launch.sh` starts.

If another client is fullscreen, unmap the popup. The shell learns that from the i3 IPC `window` event it already holds, not from a walk of the X tree. `popup_during_fullscreen` does not cover override-redirect windows, and picom unredirect drops opacity. The bar stays.

### Chrome

The shell paints the bar: background, separators, module labels, workspace marks, and a 2 px accent underline under the module that owns the open popup. The underline is bar paint, not a window. The bar height does not change. Labels stay one line. JavaScript does not paint them. The weather label is the `weather` snapshot's `text`, or `—` when that snapshot is not available. The shell paints that label without calling the plugin. The world-clock label is the fixed word `World`. It does not tick, and a `zones` push does not enter the world-clock runtime while its card is closed. The battery label stays the percent text already specified, including the urgent `! N%` form.

The shell paints the popup chrome. The plugin paints only the content rectangle.

- 4 px physical gap between the bar's bottom and the popup's top. `y` does not move during an open.
- 8 px physical margin from the output edges. The popup is centered on the module, then clamped. The date card, at the right edge, pins to the right margin and hangs left. A left-edge module would pin left. The popup never covers the bar and never crosses outputs.
- Content padding 8 logical px. A 1 px accent rule on the top edge, in the chrome.
- A static shadow, solid `#00000040`, 4 px pad on the left, right, and bottom, inside the window. It does not animate and it is not a blur. Clicks in the chrome, including the shadow pad, are not forwarded and do not dismiss.
- The input rectangle is the window. It is not larger.

Outer size is content plus padding, rule, and shadow pad. If that outer size would exceed the output rectangle below the bar, the shell reduces the content size and the grant reports the reduced content size.

## Open and close animation

Default motion is grow height, from #1. #6's 160 ms / 120 ms figures are not used. #7 assigns the motion curve to #1. The 80 ms horizontal handoff from #6 is kept, because #1 does not give handoff its own duration.

One `QElapsedTimer` on the GUI thread. Interval 16 ms. A late tick jumps to the eased value for the real elapsed time. One `setGeometry` per tick. No second animation timer, no animation thread, and no picom animation script. This rule is the reveal only and does not put the Open-Meteo GET on the GUI thread.

The plugin is given the granted content size before the first frame and draws that layout once. The shell caches the frame. An animation tick only clips the cached frame. It does not call `onDraw`, does not call `measureText`, and does not walk the draw list in JavaScript. The expose from that tick's `setGeometry` is the same clip. Intermediate heights are not new grants. A remaining change of 2 px or less snaps. onDraw is not called from an animation tick.

X will not map a 0-size window. The hidden height is 1 px, then unmap. Unmap only after the close tick reaches 1 px.

| Motion | Duration | Curve | What moves |
| --- | --- | --- | --- |
| Open | 180 ms | ease-out cubic `1 - (1 - t)^3` | Height only, from 1 px to the granted outer height, and only on `Closed --> Revealing`. `x`, `y`, and width are final on the first frame. Opacity stays 1. A handoff does not use this row and does not pass through the 1 px height. |
| Close | 140 ms | ease-in cubic `t^3` | Height from the current height to 1 px, then unmap. |
| Resize | at most 120 ms, at least one frame | ease-out cubic | From the current width and height toward the new grant. `y` stays. A height change uses the time still left in the current height motion, capped at 120 ms. If no height motion is running and the granted size differs, the new height motion is at most 120 ms. If the granted size is unchanged, height does not restart. The handoff `x` move is 80 ms and does not stretch the height deadline to 120 ms. `Resizing` ends when the longer of the active deadlines finishes. A settled handoff with an unchanged size ends at 80 ms, not at 120 ms. A handoff that interrupts a reveal with T ms left uses min(T, 120) for height and ends at the longer of that and 80 ms. The 250 ms wall-clock cap still applies. |
| Handoff of `x` | 80 ms | ease-out cubic | `x` only, toward the new module's clamped anchor. Width and height use the resize row. |

Hard stop: if wall time since the motion's start exceeds 250 ms, jump to the end state on the next tick. Open and resize end settled. Close ends unmapped. A plugin cannot extend this.

Interruption:

- One target. A new `requestSize` replaces it. Several calls in one turn coalesce to the latest. The previous ticket is `superseded`. Finished motions stay finished.
- Close in the same turn as a size request wins. The size request is dropped.
- Close during open, or open during close, reverses from the current height. Do not play out the old motion. Do not unmap if a new open has already retargeted this window.
- A second close while closing is ignored.
- Width is not animated on the default open. A later request may retarget width on the same timer.
- A handoff while the popup is revealing, resizing, or closing aborts the height motion, keeps the window mapped at its current height, and moves `x` over 80 ms. It runs `onHide` and `onDestroy` on the old plugin, then `onSurface` on the new one, and replaces the cached frame when the new plugin's `onDraw` returns. It does not play the close curve. It does not pass through the 1 px height and it does not unmap. Width and height retarget with the resize row's duration rule, using the time still left before the abort. One timer writes both. `Resizing` ends as that rule states. A handoff during close cancels that close. Close still wins over `requestSize`. One window does both jobs. It does not release the pointer grab or the Escape grab. Those grabs stay held across the handoff.

Slide-down and fade are not version 1. Slide can paint over the dock unless the shell clips or restacks every frame. The shell does not animate opacity and does not write a fade. Do not enable picom `animations` for size or position.

The `!focused && !fullscreen` rule sets `blur-background = true`. The later `popup_menu` rule sets `opacity = 1.0` and does not clear blur. On the `glx` / `dual_kawase` profile that blur is the expensive part of the motion. The later Up swap appends one picom rule, last, for classes `UpQuickBar` and `UpQuickSurface`: blur-background = false and opacity = 1.0. Last is required so it beats the unfocused blur rule and the `popup_menu` opacity rule. For both classes that rule also sets `fade = false`, `shadow = false`, `dim = 0`, and `corner-radius = 0`. It does not omit `opacity`. Do not add these classes only to the `Polybar` / `i3bar` rule. The swap itself stays in `joseph/up` and is not done from this repository. Version 1 does not depend on fade. Early PRs in this repository do not edit Up's picom files.

```mermaid
stateDiagram-v2
  [*] --> Closed
  Closed --> Revealing: shell handles a surface click
  Revealing --> Open: height reaches target
  Open --> Resizing: requestSize or handoff
  Revealing --> Resizing: requestSize, or a handoff that aborts the height motion
  Resizing --> Resizing: handoff or requestSize
  Resizing --> Open: motion settles
  Revealing --> Closing: Escape, outside press, toggle, or close
  Open --> Closing: Escape, outside press, toggle, or close
  Resizing --> Closing: close wins over requestSize
  Closing --> Resizing: handoff cancels the close, window stays mapped
  Closing --> Revealing: a new open, not a handoff, retargets before unmap
  Closing --> Closed: height is 1 px, then unmap
```

## Drawing surface and the JavaScript runtime

Package: `quickjs-ng` 0.17.0-1 in extra (`libqjs.so`, `quickjs.h`, about 1.3 MiB installed, glibc only). Paint with `qt6-base` 6.12: `QPainter`, fontconfig, FreeType, HarfBuzz, libpng, libjpeg. Do not link `qt6-declarative`, `qt6-webengine`, `webkit2gtk`, `gjs`, or a package named `quickjs`. That package is not in core or extra. `QJSEngine` is the larger engine and would put Qt objects next to the script. It is refused.

One `JSRuntime` and one `JSContext` per loaded plugin. The shell UI has none. Create the context with `JS_NewContextRaw`, then only `JS_AddIntrinsicBaseObjects` and `JS_AddIntrinsicJSON`. Do not call the separate intrinsics for Date, RegExp, Proxy, Promise, Map, TypedArrays, or Performance. Base objects already install `Function`, a global `eval`, and BigInt. They also install the generator-function constructor off the global object. `(function*(){}).constructor` compiles a string, its `[[Prototype]]` is the real `Function`, and there is no global `GeneratorFunction` property. That is not permission to compile strings. If the base intrinsics expose an async generator constructor, that constructor compiles a string the same way. Do not call anything in `quickjs-libc`. Do not call `JS_SetCanBlock(true)`. `Atomics.wait` stays illegal. Do not call `JS_ExecutePendingJob`. `queueMicrotask` callbacks never run, so a plugin cannot re-enter the shell from the job queue.

`JS_Eval` and the `Function` constructor both go through `JS_EvalInternal`, which throws "eval is not supported" until `JS_AddIntrinsicEval` sets `ctx->eval_internal` (`quickjs-ng` 0.17). The host needs that pointer to compile the plugin file. Order:

1. Add the two intrinsics, then `JS_AddIntrinsicEval`.
2. After `JS_AddIntrinsicEval` and before the plugin script runs, every string-compiling constructor reachable without `eval` throws `TypeError`. That set is the global `eval`, `Function`, `GeneratorFunction` when it exists, `Function.prototype.constructor`, and the constructor reached by `(function*(){}).constructor`, including that object's prototype constructor if it is a different object. "If present" is not enough when the constructor is only reachable from a generator instance. Define the generator-function prototype's `constructor` with `JS_DefinePropertyValue`, because the stock property is configurable and not writable. Point that constructor's `[[Prototype]]` at the thrower, not at the original compiling `Function` and not at `Function.prototype`. If the base intrinsics expose an async generator constructor, replace `(async function*(){}).constructor` and that object's prototype constructor the same way. Each replaced property is non-writable and non-configurable. Do not call `JS_AddIntrinsicEval` again after these throwers. The throwers close over no host bindings.
3. Then `JS_Eval` the file as `JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_STRICT`. The C API compiles it. The plugin's own `eval(...)`, `(function(){}).constructor(...)`, and `(function*(){}).constructor(...)` hit the throwers and do not run the string. The host `JS_Eval` still uses `ctx->eval_internal` and still succeeds.

Install `JS_SetModuleLoaderFunc` with a loader that always fails. That rejects system modules (`std`, `os`), names ending in `.so`, and relative imports. A single script file has no import path. Do not evaluate it as a module.

The only C functions installed with `JS_NewCFunction` or `JS_SetPropertyFunctionList` are the host API below. Define them without `JS_PROP_WRITABLE` and without `JS_PROP_CONFIGURABLE`, then `JS_PreventExtensions` on the host object and on each surface object. Do not install a `QObject`. The plugin global may still gain its own functions. The host object may not.

There is no timer API. The shell calls hooks. One hook finishes before the next starts. JavaScript runs only on the GUI thread. Pulse and i3 callbacks marshal onto that thread before a snapshot is published. Publishing a snapshot does not enter a runtime whose popup is not mapped. The Open-Meteo GET is not a JavaScript hook and does not run on that thread.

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

`invoke` accepts one token matching `[a-z0-9-]{1,64}`. A second argument throws `CommandArgs`. An unknown id throws `UnknownCommand`. An id with no binding throws `CommandUnbound`. Those throws do not `posix_spawn`, do not run an internal operation, and do not count as a command. `invoke` runs at most one stored command per hook call, and at most 4 commands per plugin per second. One command is one stored argv or one internal operation. The shell executes that stored argv with `posix_spawn` and no shell, or runs that internal operation, and returns `{ ok: true }`. It does not return output. `~` in a stored default argv is expanded from the passwd home, not by a shell. A further call in the same hook throws `CommandRate` and does not `posix_spawn` and does not run an internal operation. A call past 4 commands for that plugin in the same second throws `CommandRate` the same way. Neither `CommandRate` counts as a command. The 100 ms interrupt stays, and it is not the rate limit. `CommandRate` does not disable the runtime. Weather, world-clock, battery, and calendar do not call `invoke`. Volume's up, down, and mute actions use the same cap. `volume-set-N` (`N` from 0 to 100, no leading zero) is internal too. From an `onPointer` hook it still counts as that hook's one command and does not count toward the 4-per-second window, so a drag can follow the pointer. From any other hook it uses that window. It is not an `actions` key. The cap is per plugin hook call (`load`, a surface handler, or a subscription callback). A shell module click or label scroll is not a plugin hook call, is not this cap, and stays the #9 row. A user plugin that replaces a slot has this same `invoke`, not a private command API.

Surface handlers the plugin assigns: `onShow`, `onHide`, `onDestroy`, `onResize`, `onDraw`, `onPointer`. The plugin may call `surface.requestSize`, `surface.close`, and `surface.invalidate`.

| Step | Who | What the plugin sees |
| --- | --- | --- |
| create | Shell, on the user action | `onSurface(surface)`. State `created`. No X id. |
| show | Shell | `onShow` as the reveal starts. The plugin does not map. |
| resize | Plugin requests, shell animates | `requestSize` return value, then one `onResize` when the motion ends. |
| hide | Shell, or `close()` | Toggle, Escape, outside press, or `close()`. `onHide`. Drawing stops. The cached frame is clipped down to 1 px, then the window unmaps. Handoff is not this step. |
| destroy | Shell | `onDestroy`, then the object is dead. Later calls throw `SurfaceClosed`. |

`close()` from inside `onDraw` is deferred until `onDraw` returns. Handoff is not a close. It keeps the window mapped at its current height, runs `onHide` and `onDestroy` on the old plugin, then `onSurface` on the new one, replaces the cached frame when the new plugin's `onDraw` returns, and moves `x` over 80 ms. It does not play the close curve and it does not release the pointer grab or the Escape grab. That `onDraw` runs once, before the 80 ms `x` motion, and it is not an animation tick. Ticks after it returns only clip the new frame. A different grant still retargets with the resize row from the current size. The old plugin is not told that the X window was reused.

### Draw list

`onDraw` records an immediate-mode list. The shell replays it with `QPainter` only if `onDraw` returns, and that replay fills the cached frame. An animation tick does not replay the list. It does not call `onDraw`, does not call `measureText`, and does not walk the draw list in JavaScript. A throw drops the list and keeps the last good frame, plus a 2 px urgent stripe the shell draws. The list is capped at 2048 calls (`DrawLimit`). Clip-stack depth is capped at 8 (`ClipOverflow`).

```javascript
surface.onDraw = (ctx) => {
  ctx.fill(color)
  ctx.fillRect(x, y, w, h, color)
  ctx.strokeRect(x, y, w, h, color, lineWidth) // lineWidth defaults to 1
  ctx.fillCircle(x, y, radius, color)
  ctx.strokeCircle(x, y, radius, color, lineWidth) // lineWidth defaults to 1
  ctx.strokeLine(x1, y1, x2, y2, color, lineWidth) // lineWidth defaults to 1
  ctx.fillText(text, x, y, opts)
  ctx.measureText(text, opts)                  // { width, height }
  ctx.drawImage(assetId, x, y, w, h)           // w, h optional
  ctx.clip(x, y, w, h)
  ctx.save()
  ctx.restore()
}
```

Coordinates are logical pixels, origin at the top-left of the content rect, y down. The shell clips every draw-list call to the content rect when it replays the list into the cached frame. A plugin clip cannot escape that. An animation tick does not replay those calls. It only clips the cached frame to the revealed height. `opts` is `{ font, size, color, align, baseline }`. `font` is `"ui"` or `"icon"` only. `size` is the em square in logical pixels. `align` is `left`, `center`, or `right`. `baseline` is `top`, `middle`, or `bottom`. `measureText` uses the same Qt font as `fillText`. An animation tick does not call `measureText`.

Colors are `#RRGGBB` or `#RRGGBBAA`. A bad color or text longer than 1024 characters throws `RangeError`. `drawImage` takes an asset id, not a path. The manifest may name up to 8 PNG files beside the script, no `..`. Each file is at most 64 KiB (65536 bytes) and each edge is at most 256 px, under the Decision #12 read cap. Reject a PNG before decode when the file is larger than 64 KiB, or unless both IHDR edges are in 1..256 (0 and a missing IHDR fail). The decoder reads the file descriptor from the loader open and does not open the path. For that decode, set Qt's image allocation limit to 1 MiB with `QImageReader::setAllocationLimit(1)`. Never pass 0. `QT_IMAGEIO_MAXALLOC` overrides that static limit, including with 0, so the size and IHDR rejects still run first and a crafted header cannot allocate hundreds of mebibytes. The shell decodes a PNG only when it is within both caps. A rejected asset fails that plugin load and does not enter the 4 MiB engine heap. Discard the compressed bytes after a successful decode. One PNG pixel is one logical pixel. No SVG and no network image. A missing id throws `AssetUnknown`. A file over 64 KiB is a load error for that plugin and is not decoded, even when the edges would be within 256 px.

No gradients, transforms, shadows, blur, or path objects. `fillCircle`, `strokeCircle`, and `strokeLine` are single calls, same as `strokeRect`. A radius or line width that is not a finite number greater than 0 throws `RangeError`. The circle is centered on `x, y`. The stroke of a circle is centered on that radius. The stroke of a line is centered on the segment. Replay antialiases those three calls. Rectangles stay crisp. `invalidate()` asks for one later `onDraw`. A data callback for a subscribed source schedules one `onDraw` only when that callback runs, and that callback runs only while that plugin's popup is mapped. `invalidate` coalesces to one `onDraw` per turn. An `invalidate` from inside `onDraw` is deferred until the next turn and still coalesces, so a plugin cannot spin the GUI thread.

### Pointer

```javascript
surface.onPointer = (event) => {
  // type: "down" | "up" | "move" | "wheel"
  // button: "left" | null
  // x, y: logical pixels in the content rect
  // delta: -1 or 1 for wheel, else 0
}
```

The shell hit-tests. It forwards left press, left release, wheel, and a left-button drag on the content rect. A drag is type `move` and is forwarded only while the left button is held. If the pointer leaves the rect during that drag, x and y are clamped into the rect so a slider can run to either end. Hover, with no button held, is not forwarded. Right and middle are not forwarded. The bar click that opened the card is not forwarded. It has already become `onSurface`. This forwarding is not a plugin grab.

### Errors

A hook throw is caught at the runtime boundary. The shell logs the plugin id, the hook name, and the message, and does not enter another runtime. One throw does not unload the plugin. The subscription stays. `CommandRate` is this kind of throw. It does not disable the runtime. The 100 ms interrupt is the hard stop, and it is not the rate limit.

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

Push, not poll. The plugin passes no path, query, device, or peer. `get` returns the latest snapshot. `subscribe(name, fn)` calls `fn` with that same frozen snapshot when the shell has a new one. A subscribed JavaScript callback runs only while that plugin's popup is mapped. subscribe callbacks do not run while the popup is unmapped. Snapshots are frozen JSON clones. A callback does not draw. When the callback runs, the shell schedules `onDraw` after it returns. While that popup is unmapped, the shell does not enter that runtime, does not clone the snapshot into that heap, and does not schedule `onDraw`. Pushes from while it was unmapped are not queued and are not replayed on map. On `onShow` the plugin reads the latest snapshot with `get`. Destroying the realm unsubscribes. One open card means one runtime is invoked. Closed plugins are not woken at 1 Hz.

An unknown name throws `UnknownSource`. `pending` means the shell has not yet produced a sample: `{ source, seq, available: false, reason: "pending" }`. Sources marked `always` or `always on Linux` publish their first sample before any plugin `get` or `subscribe` callback, so the plugin does not observe `pending` for them. `zones` is marked `always` and is the exception: `pending` remains for `zones` before the first conversion. `pending` also remains for `battery` when the read has not finished, `volume` before the sink answer, `i3` before the connection's first payload, and `weather` before the first completed fetch. A later failure uses `missing` or `unavailable`, not `pending`. The word `always` is not a second value of `available`. Missing hardware is `{ available: false, reason: "missing" }` or `"unavailable"`. It is not a path the plugin may open. `seq` increases per source.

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
| `i3` | on event | the shell's i3 connection is up | `mode`, `workspaces`: `{ name, index, focused, visible, urgent }`. `index` is the workspace number polybar paints for `%index%` when `index-sort = true` (i3's `num`). The config comment calls that token the workspace number; this field is that number, not a second counter and not the 1-based position in the visible list. The painted workspace label is `index`. `name` is not the label. Workspaces `"1"` and `"10"` paint `1` and `10`. No output names and no window titles. |
| `theme` | on load and config change | always | `background`, `foreground`, `accent`, `urgent` as `#RRGGBB`, `fontFamily`, `iconFontFamily`, `fontSize` |
| `weather` | 30 min from the last completed attempt, plus once after the bar is mapped | both coordinates are finite JSON numbers in range and the body is the expected Open-Meteo JSON | `place`, `condition`, `tempC`, `text`, `days`. No latitude, longitude, URL, or raw code. |
| `zones` | 1 s | always | `zones`: `{ label, hour, minute, text, dayOffset }`. No path. The plugin must not interpret `epochMs`. |

Defaults match `config.ini` `[colors]` and the 10 pt fonts: background `#1e1e2e`, foreground `#cdd6f4`, accent `#89b4fa`, urgent `#f38ba8`, `fontFamily` `DejaVu Sans Mono`, `iconFontFamily` `Symbols Nerd Font`, `fontSize` 13 logical px (10 pt at 96 DPI). The shell reads those values from `$XDG_CONFIG_HOME/upquick/theme.json` (default `~/.config/upquick/theme.json`) at process start. The plugin does not read that file. The object fields are the seven snapshot fields. A missing file uses the defaults. A color that is not `#RRGGBB`, or a font name that is empty, longer than 128 bytes, or contains a slash, quote, or other non-printable byte, keeps that field's default. `fontSize` is accepted only when it is the number 13. Unknown keys are ignored, so weather coordinates and action argv in this file do nothing. Invalid JSON, a symlink, a non-regular file, a forbidden path, or a file larger than 4 KiB (4096 bytes) keeps every default and is not parsed as a prefix. The log is one stderr line, `upquick: theme.json invalid` or `upquick: theme.json rejected`, with no file text. The theme switcher writes this file and still writes polybar `config.ini`, which a polybar rollback reads. The shell paints bar labels from these same snapshots, so the date on the bar and the date in the card cannot drift. Labels stay one line. The shell still updates `time`, `cpu`, `memory`, `disk`, `network`, `battery`, `volume`, `i3`, and `theme` for its own labels without entering a runtime. The world-clock label is the fixed word `World` and does not tick, so a `zones` push does not enter the world-clock runtime while its card is closed. `weather` is the same: the shell paints `text` or `—` without calling the plugin. The battery label is unchanged.

### Base pack

| Plugin id | Slot | Snapshot it may read |
| --- | --- | --- |
| `calendar` | `date` | `time`, `theme` |
| `volume` | `volume` | `volume`, `theme` |
| `weather` | `weather` | `weather`, `theme` |
| `world-clock` | `world-clock` | `zones`, `theme` |
| `battery` | `battery` | `battery`, `theme` |

`calendar` and `volume` stay as already specified. This amendment does not re-specify those cards. `weather`, `world-clock`, and `battery` are the new cards. One runtime per slot. A user plugin on the same slot replaces the first-party one. The table is what each card reads. It is not a new filter on `get`. An unknown name still throws `UnknownSource`. The new cards do not need any other source, and they do not call `invoke`. The calendar card does not call `invoke` either. A row in this table does not by itself enter a runtime. A subscribed callback still runs only while that plugin's popup is mapped.

### Weather snapshot

The shell refreshes the `weather` snapshot once after the bar is mapped, then every 30 minutes measured from the last completed attempt. While that card is closed, the shell paints `text` or `—` without calling the plugin. The plugin passes no place, URL, query, or coordinate. The shell reads `$XDG_CONFIG_HOME/upquick/config.json`. The plugin does not. The keys are `weather.place` (a display string), `weather.latitude`, and `weather.longitude`.

Latitude and longitude must be finite JSON numbers in range before any request: latitude -90..90, longitude -180..180, inclusive. If either coordinate is missing, not a finite JSON number, or outside that range, the snapshot is `{ source: "weather", seq, available: false, reason: "unavailable" }` and the shell performs no HTTP request. The shell does not read a coordinate from a JSON string and does not concatenate config text into the URL.

When both coordinates pass that check, the shell alone does one HTTPS GET. The shell requests only `https://api.open-meteo.com/v1/forecast` and disables redirect following. The query sends the latitude and longitude the shell formatted from those numbers, `current=temperature_2m,weather_code`, `daily=weather_code,temperature_2m_max,temperature_2m_min`, `forecast_days=3`, and `timezone=auto`. There is no API key. The configured coordinates leave the machine on that request. They are not copied into the snapshot. The plugin still receives no URL and no coordinates.

The GET runs off the GUI thread, on one worker that is not the `QGuiApplication` thread. Use the HTTP client already in `qt6-base` (Qt Network), and create that client on the worker. Do not add curl, `qt6-websockets`, or a JavaScript fetch. The GUI thread must not call a blocking get, `waitForFinished`, or a synchronous DNS, connect, TLS, or read. The worker posts the finished snapshot to the GUI thread. Do not move the GET onto the GUI thread. The GET has a 3 second connect-and-read timeout and accepts at most 64 KiB, then closes the socket. The bar map does not join the GET, so the GET does not delay mapping within 500 ms. At most one request is in flight; the next attempt waits until the previous attempt has completed. The timeout is 3 seconds. The body cap is 64 KiB. The GET does not block bar map. Those four bounds are issue #19's. This paragraph repeats them so the comments agree. It is not a second timeout, a second cap, or a second thread.

The body is parsed only as the expected Open-Meteo JSON: a JSON object with numeric `current.temperature_2m` and `current.weather_code`, and `daily` arrays of length 3 for `weather_code`, `temperature_2m_max`, and `temperature_2m_min`. The shell reads only those values and maps them with the WMO table in this section. It does not copy any other JSON value into the snapshot. Extra keys on a normal Open-Meteo forecast object are ignored, not another shape, and coordinates echoed in that body are not copied into the snapshot. Any other host, scheme, redirect, or shape yields `available: false`, `reason: "unavailable"`. On timeout, a late response, an oversized response, HTTP failure, or a bad body, the snapshot is `available: false` with `reason: "unavailable"`. A late or oversized response is not parsed. The shell does not publish a partial object and does not keep a stale body. The shell does not log the coordinates or the full URL.

Fields when `available` is true: `place` (the configured string), `condition` (`clear`, `cloudy`, `rain`, `snow`, `storm`, `fog`, or `unknown`), `tempC` (integer °C), `text` (at most 16 characters, formatted by the shell from the integer `tempC`, for example `18°C`, not copied from a JSON string), and `days` (length 3) of `{ label, highC, lowC, condition }`. `label` is shell text: `Today`, then a short weekday. The shell maps WMO codes before the plugin sees the snapshot: 0 is `clear`; 1–3 are `cloudy`; 45 and 48 are `fog`; 51–67 and 80–82 are `rain`; 71–77 and 85–86 are `snow`; 95–99 are `storm`; otherwise `unknown`. The plugin must not see latitude, longitude, the URL, or the raw code.

### Zones snapshot

The shell computes a new `zones` snapshot every 1 second. The shell resolves each accepted `tz` name through the C library zone database and computes civil time from that result, without calling `tzset` and without changing the process timezone. It does not concatenate the config string onto a directory and open it. Computing a zone entry does not change the local `year`, `month`, `day`, `hour`, or `minute` of the `time` snapshot. A `zones` push does not enter the world-clock runtime while its card is closed. There is no network request. The plugin does not receive a path and must not interpret `epochMs`.

Config key `zones` is at most 6 objects `{ label, tz }` with an IANA name. When the key is absent, the shell uses UTC / `UTC`, New York / `America/New_York`, and Tokyo / `Asia/Tokyo`. A `tz` string is accepted only when it matches `^[A-Za-z0-9_+-]+(/[A-Za-z0-9_+-]+)*$`, contains no `.`, no `..`, and no leading slash, and is not a POSIX TZ rule or a `TZ=:` path. An unknown or rejected name is dropped from the snapshot. The shell keeps at most six accepted entries, in order. The plugin still receives no path. A successful `tzset` or a successful `open` is not acceptance. `UTC`, `America/New_York`, and `Asia/Tokyo` match the pattern and are not POSIX TZ rules. A digit or `+` does not by itself reject a name, so `Etc/GMT+5` stays eligible. `EST5EDT` matches the pattern and is still rejected because it is a POSIX TZ rule. `America/../../.ssh/id_rsa`, an absolute path, `..`, and `TZ=:` / `:/tmp/...` fail the pattern and are dropped.

Fields: `zones`, an array of `{ label, hour (0–23), minute, text (HH:MM, 24-hour, zero-padded), dayOffset (-1, 0, or 1 relative to the local `time` date) }`. No globe, no search, no 12-hour mode.

The shell picks one wireless interface for `network`: the first that is up, else the first. Wired-only means `up: false` and `signal: null` when disconnected from wireless, which matches `interface-type = wireless`. Battery identity stays inside the shell. The plugin sees the aggregate fields only.

Volume changes are shell operations on libpulse (extra), which is also how the shell reads the sink. PipeWire's Pulse server is the expected peer. The plugin cannot name a sink.

Default action ids, stored by the shell, not built by the plugin:

| Id | Default |
| --- | --- |
| `system-menu` | `/usr/local/share/up/configs/scripts/system-menu.sh` |
| `system-monitor` | `dex`, `~/.local/share/applications/system-monitor.desktop` |
| `disk-usage` | `alacritty`, `--class`, `up-disk`, `-e`, `ncdu`, the passwd home |
| `wifi` | `dex`, `~/.local/share/applications/wifi-controls.desktop` |
| `volume-up` | internal: +5 percentage points, clamped 0–100 |
| `volume-down` | internal: −5 |
| `volume-toggle-mute` | internal mute toggle |
| `volume-set-N` | internal: set the level to `N`. `N` is 0–100 with no leading zero. Not an `actions` key. |

`config.ini` does not set a volume step. Five points is the version 1 choice. An `actions` entry in `$XDG_CONFIG_HOME/upquick/config.json` replaces one built-in id from the table above and is still `posix_spawn` with no shell and no plugin arguments. Cap that argv at 8 strings, each at most 256 bytes. The shell does not execute a string from the file. An omitted id keeps its row. Workspace focus and workspace scroll stay in the shell and are not action ids.

A left click on disk runs the built-in `disk-usage` argv only when that storage window is not already open. The shell first focuses i3 instance `up-disk`. If that misses, it focuses an existing `alacritty` whose command is `ncdu`, including one started before the class was set, and does not spawn. A replaced `disk-usage` argv is spawned as stored and is not focused this way.

## Security constraints

Adopted from #5. First-party and user-enabled plugins share this list. Shipping with the product is not a wider API. `up-plugin` and `up-bundle` are not actors.

Granted:

- Draw on the shell surface, clipped to it.
- `requestSize` inside the host min and max. The shell clamps, animates, and reports the grant.
- Read the snapshot fields above. No path, query, peer, coordinate, forecast URL, or raw WMO argument.
- Left press, left release, wheel, and left-button drag on that content rect, forwarded by the shell. Hover is not forwarded.
- Be called on the shell's clock only while that plugin's popup is mapped.
- `invoke(id)` where the id selects a fixed argv or an internal operation, at most one stored command per hook call and at most 4 commands per plugin per second. Volume's up, down, and mute actions use that same cap.

Refused:

- A command string, an argv, or a shell snippet from the plugin.
- A further `invoke` in the same hook, or a command past 4 for that plugin in the same second. That throws `CommandRate` and does not `posix_spawn`.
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
| Memory | `JS_SetMemoryLimit(rt, 4 * 1024 * 1024)`. On failure, disable the realm. This limit is engine malloc after the runtime exists. It does not cap the shell's file reads. Those caps are Decision #12 and are process RSS bounds, not this 4 MiB heap. This limit does not account for the Qt image buffer. A rejected asset fails that plugin load and does not enter this heap. |
| Stack | `JS_SetMaxStackSize(rt, 256 * 1024)`. The header default is 1 MiB (`JS_DEFAULT_STACK_SIZE`). 256 KiB stays far under the 8 MiB thread stack so a stack-overflow backtrace cannot itself run off the C stack. |
| Interrupt | `JS_SetInterruptHandler`. Each hook entry arms a 100 ms wall deadline. The handler returns non-zero after that. 16 ms would false-trip a cold font measurement. An unbounded hook is what #5 refuses. |
| Command rate | Not the interrupt. `invoke` runs at most one stored command per hook call, and at most 4 commands per plugin per second. A further call in the same hook throws `CommandRate` and does not `posix_spawn`. Volume's up, down, and mute actions use the same cap. |
| libc | Do not initialize `quickjs-libc`. Do not honor `--std`. The module loader fails every specifier, including `std`, `os`, and `*.so` (sections 2.3.1, 3.2, 3.3). |
| Host object | Granted functions only, non-writable, non-configurable, then `JS_PreventExtensions`. No Qt object. |
| `eval` | Not compiled out of packaged `libqjs`. `qjsc -fno-eval` is a CLI flag and does not apply. Call `JS_AddIntrinsicEval` so the host `JS_Eval` can compile the one script file. After `JS_AddIntrinsicEval` and before the plugin script runs, every string-compiling constructor reachable without `eval` throws `TypeError`. That set is the global `eval`, `Function`, `GeneratorFunction` when it exists, `Function.prototype.constructor`, and the constructor reached by `(function*(){}).constructor`, including that object's prototype constructor if it is a different object. "If present" is not enough when the constructor is only reachable from a generator instance. An async generator constructor is in that set if the base intrinsics expose it. Those throwers see no extra bindings. The plugin cannot compile a string. |

A subscribed callback is a hook entry only while that plugin's popup is mapped. The 100 ms interrupt still covers that call. Closed plugins are not woken at 1 Hz, so a `time` or `zones` push does not arm a deadline for a runtime whose popup is unmapped.

On interrupt, memory exhaustion, or stack exhaustion during load, `onDraw`, `requestSize`, or a subscription callback: drop a partial frame, do not start a motion from a half-built size, disable that runtime, destroy its surface if it has one, log the plugin id, and keep the process. The other plugins are untouched.

### Decision #12: loader

The JavaScript loader reads only these trees:

- First-party: `/usr/local/share/upquick/plugins/<id>/`, or `UPQUICK_DATA` if set. This is not `/usr/local/share/up`.
- User: `$XDG_CONFIG_HOME/upquick/plugins/<id>/`, default `~/.config/upquick/plugins/<id>/`.

The manifest file is `upquick.json`, never `plugin.manifest` and never `bundle.manifest`. Fields: `id` (`[a-z0-9-]{1,64}`, must match the directory name), `slot` (`date`, `volume`, `weather`, `world-clock`, or `battery`), `entry` (a relative filename, default `main.js`), `assets` (at most 8 relative PNG names). Any other slot is rejected. No command string and no window type.

The shell reads `$XDG_CONFIG_HOME/upquick/config.json`, default `~/.config/upquick/config.json`. The plugin never reads this file. The object is:

```json
{
  "enabled": ["my-clock"],
  "disabled": ["volume"],
  "weather": { "place": "Home", "latitude": null, "longitude": null },
  "zones": [{ "label": "UTC", "tz": "UTC" }],
  "actions": { "disk-usage": ["alacritty", "-e", "ncdu", "/home/user"] }
}
```

Theme colors are not keys of this object. They live in `theme.json` beside this file. `enabled` and `disabled` are arrays of plugin ids (`[a-z0-9-]{1,64}`). `weather.place` is a string. `weather.latitude` and `weather.longitude` are each a number or null. `zones` is at most 6 objects `{ label, tz }`. `actions` is an object whose values are arrays of strings. Unknown keys are ignored. The shell does not execute a string from the file.

A missing file uses defaults: `enabled` empty, `disabled` empty, weather coordinates null, `zones` absent so the shell default zones apply, and `actions` absent so the built-in argv table applies. Invalid JSON logs the plugin-unrelated error and uses those defaults. The bar still maps. The log is one stderr line, prefix `upquick`, names no plugin id, and is not a plugin disable and not network telemetry. It does not include the file text, `place`, or a coordinate.

A key whose JSON type is not the type above uses that key's default and is not executed. A `latitude` or `longitude` that is not a number and not null is null, which is a missing coordinate. A `zones` value that is not that array is absent. An `actions` value that is a string, an empty array, an array of more than 8 strings, or a string longer than 256 bytes does not replace that id and is not executed. The shell does not truncate the argv.

User code loads only when the id is listed under `enabled`. First-party `calendar` (slot `date`), `volume` (slot `volume`), `weather` (slot `weather`), `world-clock` (slot `world-clock`), and `battery` (slot `battery`) are on by default. Each is skipped if listed in `disabled`. An id listed in both does not load. A user plugin and a first-party plugin on the same slot: the enabled user plugin wins, and only that runtime is created. One runtime per slot. This slot list revises closed issue #12. That issue stays closed.

An `actions` entry replaces one built-in id from the default action table and is still `posix_spawn` with no shell and no plugin arguments. Cap that argv at 8 strings, each at most 256 bytes. A key that is not one of those ids is ignored. An omitted id keeps its table row, including an internal volume operation. A present entry for `volume-up`, `volume-down`, or `volume-toggle-mute` replaces that internal operation with `posix_spawn`.

A symlink at any path component is a reject. The plugin root's `realpath` must stay inside the allowed root, and that root is a reject if it is a symlink. `..`, an absolute entry, and a non-regular file are rejects. From that root, walk each intermediate component of the entry and of each asset with `openat` and `O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC`. Open the final component with `O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK` and read only from that file descriptor. Do not check a path and then open the path again. `fstat` the descriptor and reject it unless it is a regular file. Before reading a file into the process, reject it when the regular-file size exceeds the cap. Do not allocate a buffer the size of the file. Caps: the entry script (default name `main.js`) 64 KiB (65536 bytes), `upquick.json` 4 KiB (4096 bytes), `$XDG_CONFIG_HOME/upquick/config.json` 16 KiB (16384 bytes), each PNG 64 KiB (65536 bytes). Read at most that many bytes. Reject an entry larger than 64 KiB before `JS_Eval`, and a PNG larger than 64 KiB before decode. Do not log the rejected bytes. A larger entry, manifest, or PNG is a load error for that plugin, not a partial eval: do not call `JS_Eval` on a prefix, do not apply a prefix of `upquick.json`, and do not decode a prefix of a PNG. The other plugins are untouched. A larger `config.json` is unread, not a partial object: user `enabled` is not taken from a prefix, so no user plugin loads because of that file, and weather coordinates are missing, which is the existing unavailable snapshot with no HTTP request. These caps are process RSS bounds. They are not the 4 MiB engine heap. The executable bit is not a reason to run the file. The shell reads bytes and evaluates them in the confined runtime, or not at all. Do not add a streaming read, an asset cache, more than 8 PNGs, or an edge above 256 px.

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

1. `XGrabPointer` on the popup, `owner_events` true, both modes `GrabModeAsync`, `confine_to` none. Install it after the bar has handled the opening press and before the next turn of the event loop, so that press is not read again as an outside click. Bar presses are delivered to the bar because the pointer grab is `owner_events` and both windows belong to the shell. Handoff stays a shell hit-test. Presses on another client's window, including a window on another monitor, are reported against the grab and are consumed.
2. While the popup is mapped, the shell installs a passive `XGrabKey` for Escape on the root, `AnyModifier`. The keycode is resolved from the keysym and resolved again on a mapping notify. The grab is removed on unmap. This is not `XGrabKeyboard`, and the shell does not call `grabKeyboard`. Other keys still go to the focused client. Do not depend on a root grab that `Qt::Popup` would swallow. Version 1 does not use `Qt::Popup`, so no popup-flag keyboard grab takes Escape away from this passive grab. The shell installs a `QAbstractNativeEventFilter` on the dispatcher for the xcb connection from `QNativeInterface::QX11Application`. On `XCB_KEY_PRESS` and `XCB_KEY_RELEASE` whose `event` is the root and whose detail is the grabbed Escape keycode, the filter returns true and closes on the press. It does not synthesize a `QKeyEvent`. The shell also handles Escape if Qt delivers it to the shell. The key is not forwarded to JavaScript. If `xcb_grab_key` fails, the shell does not claim Escape works; the popup still closes by the pointer paths.

After show the shell does not call `grabKeyboard`, and it releases a keyboard grab if Qt installed one. The shell's `XGrabPointer` is the only pointer grab. Do not call `QWidget::grabMouse` or `QWindow::setMouseGrabEnabled`. The pointer grab is released on unmap. Both grabs are shell machinery. They are not in the JavaScript API.

| Input | Result |
| --- | --- |
| Left click on memory | Close the open card if one is open. No other action. Does not run a command, open a card, or hand off. |
| Left click on battery when the battery plugin is not loaded | Close the open card if one is open. Do not open a battery card. Do not hand off. |
| Left click on `date`, `volume`, `weather`, or `world-clock` when that slot's plugin is not loaded | Nothing. Does not open, close, or hand off. |
| Left click on `date`, `volume`, `weather`, `world-clock`, or `battery` when that slot's plugin is loaded and no card is open | Toggle that module's card open. |
| Left click on `date`, `volume`, `weather`, `world-clock`, or `battery` when that slot's plugin is loaded and that module's card is open | Close that card. |
| Left click on `date`, `volume`, `weather`, `world-clock`, or `battery` when that slot's plugin is loaded and a different surface card is open | Handoff on the one shared popup. Same window, swap plugin content, move `x` over 80 ms, do not unmap, and do not pass through the 1 px height. A handoff while the popup is revealing, resizing, or closing aborts the height motion. A handoff during close cancels that close. Close still wins over `requestSize`. |
| Left click on a workspace | Focus that workspace, and close. |
| Left click on system menu, cpu, disk, or network | Run that module's action, and close. |
| Left click or any button press outside the bar and outside the popup, including on another monitor | Close. The press is consumed. The bar does not move. No popup opens on the other monitor. |
| Right or middle click on the bar or inside the popup | Ignored. Not forwarded. Does not dismiss and does not hand off. |
| Wheel on a workspace or on the volume label | The shell action below. Does not dismiss. |
| Wheel inside the content rect | Forwarded. Does not dismiss by itself. |
| Escape | Close. The key is not forwarded to JavaScript. |
| Plugin `close()` | Close. |

A click on another monitor is the outside-press row. There is no bar there to hand off to.

Date, volume, weather, and world-clock keep one rule: a loaded plugin toggles when no card is open, closes when its own card is open, and hands off on the same window when another surface card is open. When that plugin is not loaded, the click does nothing. Date is on that not-loaded row because #9 already said a disabled date click does nothing, and the old handoff row did not say the plugin had to be loaded. Battery is a surface module and uses that same rule when its plugin is loaded. When the battery plugin is disabled, the click only closes an open card. Memory closes the open card and does nothing else. Scroll on memory stays nothing.

### Decision #9: clicks and scroll

Right, middle, and hover do nothing. Scroll inside an open card belongs to that plugin. Scroll on a label does not open a card.

| Module | Left click | Scroll while the card is closed |
| --- | --- | --- |
| system menu | `invoke("system-menu")`. Rofi stays. The glyph does not open a card. | Nothing |
| workspaces | Focus that workspace by its i3 name. Shell IPC, not a plugin. | Wrap, as `wrapping-scroll = true`. Order is the config's `index-sort = true`: ascending workspace number (`num`), the same number as `index`, not grouped by output. Shell sends `workspace "<name>"` for the next or previous workspace in that order. |
| cpu | `system-monitor` | Nothing |
| memory | Decision #8 table only. | Nothing |
| disk | `disk-usage`. An open storage window is focused instead of starting another. | Nothing |
| network | `wifi` | Nothing |
| volume | Decision #8 table only. | ±5 points, shell internal, whether or not the plugin is loaded. Does not open the card. |
| battery | Decision #8 table only. | Nothing |
| weather | Decision #8 table only. | Nothing |
| world-clock | Decision #8 table only. | Nothing |
| date | Decision #8 table only. | Nothing |

The calendar is a readout anchored to the date, not a day picker and not screen-centered. Six week rows, so changing the month does not change the size. Wheel steps the month. A left click on a day does nothing and does not close. Close is the date label again, Escape, an outside press, or a handoff. The calendar card does not call `invoke`.

The volume card shows the percent, a slider, plus, minus, and mute, using the granted fields only. It does not list sinks, devices, or per-app streams. Those names are not in the #5 field list, and #7 does not publish them. The slider is the wide row between minus and plus. A left press on it, and each move while that press is held, calls `volume-set-N` for the level under the pointer. Releasing there sets that level again. Minus calls `volume-down` and plus calls `volume-up`, on release. A left click on the mute control calls `volume-toggle-mute`. Wheel on the card calls `volume-up` or `volume-down`. Volume's up, down, and mute actions use the same cap as every other `invoke`: at most one stored command per hook call, and at most 4 commands per plugin per second. A `volume-set-N` from `onPointer` is that hook's one command and is outside the 4-per-second window. A further call in that hook throws `CommandRate` and does not run the internal operation. The card asks for 420 by 196. The card may still `requestSize` while open.

The weather card reads the `weather` snapshot and `theme` only. It draws `place`, `condition`, `tempC`, `text`, and the three `days`. It does not see latitude, longitude, the forecast URL, or the raw WMO code. It does not call `invoke` and it does not fetch.

The world-clock card reads the `zones` snapshot and `theme` only. It draws the first three entries, one column each: the label, a round 12-hour dial with hour and minute hands, and the time as 7-segment digits (`HH:MM`, 24-hour). `dayOffset` is `+1` or `-1` under the digits when it is not 0. It must not interpret `epochMs`. There is no globe, no city search, no zoneinfo path, no second hand, and no 12-hour mode. It does not call `invoke`. The card asks for 468 by 276.

The battery card reads the existing `battery` snapshot and `theme` only. It does not read a `BAT0` path. It does not call `invoke` and it does not run power actions.

Scroll on the weather label and scroll on the world-clock label do nothing. They do not open a card, change a value, or dismiss. Cpu, disk, and network keep their commands. A left click on memory, date, volume, weather, world-clock, or battery has only the Decision #8 result. #9 does not state a second one.

The menu tree is unchanged. Weather, world-clock, battery, and calendar do not call `invoke`. Version 1 does not add a card whose job is to `invoke` and `close`.

### Decision #10: keyboard

Version 1 is pointer-only, plus Escape handled by the shell. The popup does not take keyboard focus. No key is forwarded. The clock does not use arrows, brackets, or a "today" key. Month changes are wheel events. The volume card does not use a key list. The weather card and the world-clock card do not use keys. The world-clock card has no 12-hour mode. There is no focus to restore on close, and a handoff does not move focus. There is no global summon shortcut. Super+Space stays on the system-menu script.

Escape works without focus because, while the popup is mapped, the shell holds the passive root `XGrabKey` in #8 and closes when that root key is observed, and also closes if Qt delivers Escape to the shell. The popup does not become the key client. The key is not forwarded to JavaScript. The grab is removed on unmap. This is not `Qt::Popup` and not `XGrabKeyboard`.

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
| Clicks | The shell hit-tests. Version 1's meaning of a left click on memory, date, volume, weather, world-clock, or battery is the Decision #8 table, not "whatever the plugin decides" for the bar label. |
| Tooltips | Not in version 1. No tooltip window. |
| `run(command)` | `invoke(id)`. Never a string the plugin assembled. |
| `Model.js` | Pure logic inside the plugin, over values the shell already handed over. |

No layer-shell, `WlSessionLock`, `HyprlandFocusGrab`, Quickshell service objects, `omarchy-shell` IPC, QML hot reload, or a shared scene graph.

## Version 1 polybar parity

Source: `/home/joseph/code/up/configs/polybar/config.ini`. Left: `system-menu`, `i3`. Right: `cpu`, `memory`, `filesystem`, `network`, `volume`, `battery`, `weather`, `world-clock`, `date`. `weather` and `world-clock` are shell-painted labels inserted immediately left of `date`. They are not polybar modules. Separator `|` in the accent color. Width 100% of one output. Height 32 px. Background and foreground from `[colors]`. Labels stay one line.

| Polybar module | Bar paint | Click and scroll | Delta |
| --- | --- | --- | --- |
| `system-menu` | Glyph ``, accent | Left runs the same script, without a shell | No card |
| `i3` | The workspace number (`index`, polybar `%index%`), focused and urgent colors, mode pill when mode is not `default` | Click focuses, scroll wraps, all workspaces | Shell speaks i3 IPC itself. Names stay in the snapshot. |
| `cpu` | Icon plus aggregate percent | Left opens the system monitor | Interval stays 5 s |
| `memory` | Icon plus used text | Decision #8 table: a left click closes the open card and does nothing else. Scroll does nothing. | Interval stays 5 s |
| `filesystem` | Icon plus free percent of `/` | Left focuses the open storage window, or runs `ncdu` of the home directory when none is open | The snapshot has no path |
| `network` | Icon plus signal, or `down` in urgent | Left opens wifi controls | No interface name |
| `volume` | Percent, or `Muted` in urgent | Scroll changes the level. Left click is the Decision #8 table. | New card. Step is 5, not a polybar default. |
| `battery` | Percent. `low` uses the urgent form `! N%` | Decision #8 table. Scroll does nothing. | Label text is unchanged. `low` is ≤ 15 while discharging. `config.ini` does not set `low-at`. No `BAT0` in the snapshot. The card reads this snapshot only and does not call `invoke`. |
| `weather` | Snapshot `text`, or `—` when not available | Decision #8 table. Scroll does nothing. | Not a polybar module. The shell paints the label. |
| `world-clock` | The fixed word `World`. It does not tick. | Decision #8 table. Scroll does nothing. | Not a polybar module. The shell paints the label. |
| `date` | `YYYY-MM-DD HH:MM` with the calendar icon | Decision #8 table. | New card. The bar text still matches `date = %Y-%m-%d %H:%M`. Tick is 1 s so the card and the label match. Polybar's module interval is 15 s. |

The shell does not implement `cursor-click`, `cursor-scroll`, `line-size`, `radius`, or `enable-ipc`. `screenchange-reload` is the RandR behavior above, without restarting the process.

## Alternatives considered

One shared `JSRuntime` for the shell and every plugin. Fewer heaps, and it fails #5: a plugin could read another plugin's objects, and a shell UI written in that runtime would hand the plugin the same global. Rejected. The shell UI stays C++. One runtime per plugin is the isolation boundary.

`QJSEngine` from `qt6-declarative`. It is what Quickshell and Plasma embed, and #3 says to use it unless the contract picks another extra library. #7 picks `quickjs-ng` and refuses `QJSEngine`, because `newQObject` is a path back into the process. Rejected. The contract wins over the survey's default.

`qt6-webengine`. A Chromium paint target of hundreds of mebibytes. It misses the 2010 budget and #6's refusal of a GPU shell. Rejected. `gjs` pulls GTK and is the AGS runtime, not this one. Rejected.

Fade, or picom's map fade, as the open animation. The shell does not animate opacity and does not write a fade. A compositor fade is not under the shell's interruption rules. Rejected. Slide-down stays a documented non-default from #1. Height grow does not cover the bar.

Concept 2 and concept 3. Rejected in the UI section. A plugin-built command string, which is Omarchy `run(command)`. Rejected in the capability list.

## Key Decisions

1. **Qt owns both windows. JavaScript does not.** The bar is a managed dock with a one-edge partial strut. The popup is override-redirect `POPUP_MENU` with no strut. The flag is a host requirement so i3 will not tile the card. #13 does not grant that flag to the plugin.
2. **Motion is height grow.** Open 180 ms ease-out cubic. Close 140 ms ease-in cubic to 1 px, then unmap. Resize at most 120 ms. A handoff while revealing, resizing, or closing aborts that height motion, keeps the one popup mapped, swaps plugin content, and moves `x` over 80 ms. It does not pass through the 1 px height and it does not unmap. A handoff during close cancels that close. Wall-clock cap 250 ms. One target. Close still wins over `requestSize`.
3. **`quickjs-ng`, one `JSRuntime` per plugin, none for the shell.** Not `QJSEngine`, not a web view, not one shared heap. Memory 4 MiB, stack 256 KiB, hook deadline 100 ms, no `std` / `os`. `invoke` is at most one stored command per hook call and at most 4 commands per plugin per second. That cap is not the 100 ms interrupt. The host may compile the script. The plugin's `eval` and `Function` throw. The host object is sealed. Jobs are not drained.
4. **Concept 1, five cards, still one popup.** Date opens a fixed month readout. Volume opens a slider, plus, minus, and mute. Weather, world-clock, and battery open cards on the `weather`, `zones`, and `battery` snapshots. Weather, world-clock, battery, and calendar do not call `invoke`. Volume's up, down, and mute actions use the `invoke` cap. Memory has no card. A left click closes an open card and does nothing else. Cpu and network keep today's commands. Disk focuses an open storage window instead of starting a second one. Rofi stays. Streams, device names, coordinates, and raw weather codes are not plugin-visible fields.
5. **Dismissal is a shell pointer grab with `owner_events`, plus a passive root `XGrabKey` for Escape while the popup is mapped, removed on unmap.** The shell also closes if Qt delivers Escape. The key is not forwarded to JavaScript. No fullscreen window, no keyboard focus, no `XGrabKeyboard`. Outside presses are consumed, including on another monitor. The bar stays clickable so workspace focus and handoff still happen.
6. **The loader's only roots are `/usr/local/share/upquick/plugins` and `$XDG_CONFIG_HOME/upquick/plugins`.** `upquick.json` is the manifest. Up's state directory, `plugin.manifest`, `bundle.manifest`, and `up-bundles` are never read. Symlinks are rejected. User scripts require `enabled`. Slots are `date`, `volume`, `weather`, `world-clock`, and `battery`. Any other slot is rejected. First-party calendar, volume, weather, world-clock, and battery are default-on, honor `disabled`, and use the same capability list. One runtime per slot. A user plugin on the same slot wins.
7. **Size is logical content pixels, clamped, not rejected.** Minimum 48 by 48. Maximum `min(480, output_width - 16)` by `min(320, output_height - bar - gap - margin)`. Scale is 1. The plugin is told the grant.
8. **Data is eleven push snapshots.** The original nine stay, including the local `time` fields and the rule that a calendar must not interpret `epochMs`. `weather` and `zones` are added. No snapshot gains a sink name, an interface name, a window title, or a coordinate. Intervals for the nine match polybar except time at 1 s. Volume writes go through shell-owned libpulse operations or a stored argv, never a plugin string. Weather, world-clock, battery, and calendar do not call `invoke`.
9. **Early PRs stay in `joseph/upquick` and do not touch the running Up bar.** They use `upquick-$UID.lock`, not the polybar lock. The last PR, later, swaps the launcher inside `joseph/up`, takes over that lock and the defer file, and appends the picom rule named under Open and close animation. That swap is not done from this repository.

### Risks

| Risk | Severity | Mitigation |
| --- | --- | --- |
| `Qt::Popup` forwards presses to Qt before the bar sees them, so handoff and toggle never run, and the flag can grab the keyboard | Major | Version 1 does not use `Qt::Popup`. The shell creates a plain Qt window and sets override-redirect and `_NET_WM_WINDOW_TYPE_POPUP_MENU` itself. After show, do not call `grabKeyboard`, and release a keyboard grab if Qt installed one. A letter key still reaches the previously focused client. |
| Picom blurs the unfocused popup on the glx profile | Major | The later swap in `joseph/up` appends one rule, last, for `UpQuickBar` and `UpQuickSurface`: `blur-background = false` and `opacity = 1.0`. The shell does not animate opacity and does not write a fade. |
| The dock is not on the selected output, or strut `top` is 32 when `output.y` is not 0 | Major | Place the dock at `x = output.x`, `y = output.y`, height 32, including when `output.y` is negative or not zero. `_NET_WM_STRUT_PARTIAL` top is `output.y + 32` on that output's x range. A second output gets no bar. A move or resize repositions the dock and unmaps the popup. |
| A plugin hook does not return | Major | 100 ms interrupt disables that realm only. Process and bar stay up. Test with a busy loop. |
| One hook spawns a burst of stored commands | Major | At most one stored command per hook call, and at most 4 commands per plugin per second. A further call in the same hook throws `CommandRate` and does not `posix_spawn`. The 100 ms interrupt stays, and it is not the rate limit. |
| Steady RSS exceeds 80 MiB because of Qt | Minor | Measure in the first PR on the dev machine. The 2010 figure is a budget, not a claim that it was measured. |
| `JS_SetMemoryLimit` accounts engine malloc, not RSS | Minor | The 4 MiB cap is the confinement control. Five heaps at that cap are an engine ceiling, not process RSS. The 80 MiB figure is process RSS with every default plugin loaded and no popup. Do not treat the heaps and the RSS budget as one number. The Decision #12 file caps are the process RSS bounds on the shell's reads of the entry, `upquick.json`, `config.json`, and each PNG. They are not the 4 MiB heap. Do not raise 80 MiB or 96 MiB to fit a larger file. That remains a measurement risk, not a new product choice. |

## Open Questions

None. #8, #9, #10, #11, #12, and #13 are decided above. #14 amends the #9 battery row and the #12 slot list in this document. Those issues stay closed. RSS on a 2010 machine is a measurement for the test plan, not a product choice. Five 4 MiB heaps are an engine ceiling, not RSS, and the same measurement risk. `polybar-msg` is out of scope, not an open question.

## PR Plan

Early PRs are in `joseph/upquick` only. They do not edit `/home/joseph/code/up`, do not `pkill` polybar, and do not reload i3. A reviewer runs tests against Xvfb (`xorg-server-xvfb` is already in extra; do not install it from a PR) or against off-screen unit tests. `QT_QPA_PLATFORM=xcb` with that private `DISPLAY`.

### PR 1. Map one dock

Components: `src/main.cc`, `src/bar/`, `src/x11/atoms.cc`, process lock. No JavaScript and no popup.

Dependencies: none.

A reviewer can see, on Xvfb, when at least one output is connected: one mapped window, class `UpQuickBar`, dock atom present, `override_redirect` clear, placed at `x = output.x`, `y = output.y`, width = output width, height = 32, including when `output.y` is negative or not zero, and a `_NET_WM_STRUT_PARTIAL` top of `output.y + 32` whose x range is that output. The pin is the `launch.sh` `MONITOR` value. If that name is a connected output, the dock is on it. If the pin is empty, or it names an output that is not connected, the dock is on the RandR primary when that output is connected, otherwise on the first connected output in RandR order. `launch.sh` does not do that fallback. A second run refuses `upquick-$UID.lock`. The polybar lock file is not created or locked. A second output has no bar. Version 1 still has one bar on the selected output. If no output is connected, the window is not mapped, and that wait is not a 500 ms miss; the next RandR notify tries the same placement.

### PR 2. Paint the polybar row

Components: `src/data/` (time, battery, cpu, memory, disk, network, volume via libpulse, i3 IPC, theme), `src/bar/layout.cc`.

Dependencies: PR 1.

A reviewer can see the nine polybar labels, the separator, workspace focus and wrap, and the four command ids spawning a recorded argv with no shell. Volume scroll changes a fake sink by 5 without opening a window. Snapshots for a missing battery and a missing sink are `available: false`. No plugin is loaded. The `weather` and `world-clock` labels, the Open-Meteo GET, and the zoneinfo conversion are not this PR.

### PR 3. Animate one popup

Components: `src/surface/`, `src/animate/`. A C++ test driver stands in for the plugin.

Dependencies: PR 1. Module rectangles may be fixtures until PR 2. PR 5 is what joins the real layout to this window.

A reviewer can see class `UpQuickSurface`, `override_redirect`, `POPUP_MENU`, no strut, height 1 to the grant in 180 ms, unmap after the 140 ms close, retarget when a second size arrives, close winning over a size request, and no keyboard grab left held. The Xvfb test sends Escape to the root while another client is focused and expects the popup to unmap. An outside press unmaps. A second module click moves `x` without an unmap in between. The motion follows the duration rule in the resize row of Open and close animation: a height change uses the time still left in the current height motion, capped at 120 ms. If no height motion is running and the granted size differs, the new height motion is at most 120 ms. If the granted size is unchanged, height does not restart. The handoff `x` move is 80 ms and does not stretch the height deadline to 120 ms. `Resizing` ends when the longer of the active deadlines finishes. A settled handoff with an unchanged size ends at 80 ms, not at 120 ms. A handoff that interrupts a reveal with T ms left uses min(T, 120) for height and ends at the longer of that and 80 ms. The 250 ms wall-clock cap still applies. Another monitor's press unmaps and does not move the bar. The lock file is `upquick-$UID.lock`, not the polybar lock.

### PR 4. Confine quickjs-ng and the loader

Components: `src/js/runtime.cc`, `src/loader/`. Fixture scripts, not the real calendar yet.

Dependencies: none for the loader and the runtime unit tests. Integration with a window depends on PR 3.

A reviewer can see one runtime per fixture, a failed import of `std`, `os`, and `foo.so`, no `eval` on the global, a sealed host, a busy loop disabled inside 100 ms with the process still alive, and a 4 MiB allocation failure disabling only that runtime. A hook that loops `invoke("system-menu")` records one `posix_spawn`, then `CommandRate`, and no further `posix_spawn`. That cap is not the 100 ms interrupt. A tree containing `plugin.manifest`, a symlink `main.js`, a PNG larger than 64 KiB, a PNG whose IHDR width or height is 0 or greater than 256, and a path under `up-bundles` or `~/.local/state/up/plugins` does not start a runtime. The loader reads the final component from the `O_NOFOLLOW` descriptor and does not open that path again. A user id loads only when `enabled` lists it. A slot other than `date`, `volume`, `weather`, `world-clock`, or `battery` does not start a runtime. An entry of 65537 bytes does not call `JS_Eval`. A PNG of 65537 bytes is not decoded. `upquick.json` of 4097 bytes and `config.json` of 16385 bytes are not applied in part.

### PR 5. Date and volume cards

Components: `plugins/calendar/`, `plugins/volume/`, draw-list replay, pointer forward, `requestSize`.

Dependencies: PR 2, PR 3, PR 4.

A reviewer can see a left click on the date open a six-row readout clipped during the reveal, a wheel step that does not change the grant, and a volume card that shows percent and mute and calls the internal volume ids. Right click does nothing. The bar label and the card use one `time` snapshot. Handoff from date to volume destroys the first surface object and reuses the window. This PR does not add the weather, world-clock, or battery plugins. The design's handoff set is a loaded plugin on `date`, `volume`, `weather`, `world-clock`, or `battery`. A disabled battery click only closes an open card and does not hand off.

### PR 6. Swap the Up launcher, later

Components: `joseph/up` only: the bar `exec_always` target, the switch from `upquick-$UID.lock` to the polybar lock and defer file in `launch.sh`, and the picom class rules named in the animation section. No i3 `for_window` change. The dock is not a normal window, and the popup is override-redirect, so the existing border rule does not apply. This PR is the first time UpQuick may take the polybar lock, and it does that by becoming the process `launch.sh` starts, not by killing a running polybar from this repository.

Dependencies: PR 1 through PR 5, reviewed in this repository.

A reviewer can see a single UpQuick dock after login, polybar not started, the defer file still suppressing a double start during theme reload, and the last picom rule setting `blur-background = false` and `opacity = 1.0` for `UpQuickBar` and `UpQuickSurface`. Rollback is pointing `exec_always` back at polybar. This PR is not part of the early series.

### Later, not this amendment

PR 5 stays calendar and volume only. PR 6 stays the launcher swap in `joseph/up`. The three new plugins land later in this repository as `plugins/<id>/upquick.json` and `plugins/<id>/main.js` for `weather`, `world-clock`, and `battery`. They do not modify `/home/joseph/code/up`. The Open-Meteo GET and the zoneinfo conversion are later shell work in the data-source module. They are not PR 1, they are not added to PR 2's nine sources, and they are not this issue.

## Test plan

Unit tests, no X:

- Easing at t = 0, 0.5, and 1 for open, close, and resize. A tick whose elapsed time already past the duration returns the end state. Elapsed time past 250 ms returns the end state.
- Clamp: 0, 47, 48, 480, 481, a non-finite width, a negative height, and an output shorter than the bar. Oversize is `clamped: true`, not an error.
- Anchor: a module at the right edge pins `x` to `output.x + output_width - 8 - outer_width`. A module at the left pins to `output.x + 8`. `y` is `output.y + 32 + 4`.
- Dock and strut: 24 pt at 96 DPI is one height, 32 px. An output at `(1920, 0)` places the dock at `x = 1920`, `y = 0`, width = output width, height = 32, and sets `_NET_WM_STRUT_PARTIAL` top to 32 on that output's x range. An output at `(0, 200)` places the dock at `x = 0`, `y = 200`, height 32, and sets top to 232. An output with a negative `y` places the dock at `y = output.y` and sets top to `output.y + 32`. A second output has no dock. Both strut edges non-zero is a test failure if constructed. A RandR change that moves the selected output from `y = 0` to `y = 200`, or that resizes it, repositions the dock onto the new rectangle and unmaps the popup. The override-redirect window is not left on the old root coordinates. A non-empty `MONITOR` is kept even when that name is not connected, and an empty `MONITOR` is set only when exactly one output is connected; that pin still does not read the RandR primary. With two connected outputs and an empty pin, the dock is on the RandR primary when that output is connected, otherwise on the first connected output in RandR order, within the 500 ms budget. The same placement is used when the pin names an output that is not connected. `launch.sh` does not do this fallback. With no connected output, the dock is not mapped and the 500 ms budget is not failed; the next RandR notify tries again.
- Loader rejects: a symlink at any component, a final component swapped to a symlink after a path check (the `O_NOFOLLOW` descriptor is the only read), `..`, `plugin.manifest` as the entry, a file under `up/plugins/enabled`, a file under `.config/up-bundles/demo`, an id that is not in `enabled`, a slot other than `date`, `volume`, `weather`, `world-clock`, or `battery`, an entry larger than 64 KiB (no `JS_Eval`), and a PNG larger than 64 KiB or whose IHDR width or height is 0 or greater than 256 (no decode, that plugin does not load, and the bytes do not enter the 4 MiB engine heap).
- Loader size rejects, before the bytes are taken into the process: an entry of 65537 bytes does not call `JS_Eval`; `upquick.json` of 4097 bytes does not load that plugin; `config.json` of 16385 bytes is not applied as a partial object; a PNG of 65537 bytes is not decoded. A file at exactly 65536, 4096, or 16384 bytes may be read. A PNG at or under 64 KiB whose edge exceeds 256 px is still rejected. The 80 MiB and 96 MiB RSS figures are unchanged.
- Runtime: `eval("1")`, `Function("return 1")`, and `(function(){}).constructor("return 1")` throw `TypeError`. `(function*(){}).constructor("return 1")()` throws `TypeError` and does not run the string. `Object.getPrototypeOf((function*(){}).constructor)("return 1")()` throws `TypeError` and does not run the string. If the base intrinsics expose an async generator constructor, `(async function*(){}).constructor("return 1")()` throws `TypeError` and does not run the string. `import("std")` and `import("os")` fail. Host `invoke` is not writable. One hook that loops `invoke("system-menu")` records one `posix_spawn`, then `CommandRate`, and the further calls do not `posix_spawn`. A fifth command for that plugin in the same second throws `CommandRate` and does not `posix_spawn`. The 100 ms busy-loop interrupt still disables the realm, and it is not that cap. Volume's up, down, and mute actions use the same cap: the first call in the hook runs, and a further call throws `CommandRate`. Weather, world-clock, battery, and calendar do not call `invoke`. A loop that never returns is disabled. A second runtime still evaluates. A `queueMicrotask` callback has not run when the hook returns. The host was still able to compile the fixture, which is the C `JS_Eval` path.
- Snapshot shape: each source's allowed keys, and no extra keys for path, address, title, sink name, interface name, window title, or coordinate. `weather` has no latitude, longitude, URL, or raw WMO code. `zones` has no zoneinfo path. `seq` increases. Mutation of a returned object does not change the next `get`. A calendar or world-clock test must not interpret `epochMs`.
- Five plugins loaded and the popup unmapped: one `time` push and one `zones` push run zero plugin hooks. The shell still paints `time`, `cpu`, `memory`, `disk`, `network`, `battery`, `volume`, `i3`, and `theme` labels, the fixed word `World`, and weather `text` or `—`. Mapping one card invokes only that runtime on the next push of a source it subscribed. A callback registered at `load` does not run while the popup is unmapped. The 100 ms interrupt still bounds the one callback that runs.
- Weather client: a coordinate that is missing, not a finite JSON number, or outside latitude -90..90 or longitude -180..180 performs no request. The shell requests only `https://api.open-meteo.com/v1/forecast` and disables redirect following, so a redirect or any other host or scheme performs no second request. A body that is not the expected Open-Meteo JSON yields `available: false`, `reason: "unavailable"`. The log does not contain the coordinates or the full URL. The plugin still receives no URL and no coordinates. The 3 second timeout, the 64 KiB cap, the rule that the GET does not run on the GUI thread, and the rule that the GET does not block bar map are #19's bounds, repeated here and not changed.

Xvfb tests, private display, not the session bar:

- PR 1 atoms and the lock, including the defer file.
- PR 2 label text for a scripted i3 and a scripted Pulse connection. Command ids record argv and do not invoke `/bin/sh`.
- PR 3 timing: unmap happens only after the height is 1. A size request during close does not leave the window mapped. Handoff does not deliver an `UnmapNotify` between the two owners. The Xvfb test sends Escape to the root while another client is focused and expects the popup to unmap. That is a root `KeyPress`, not a `QKeyEvent` on `UpQuickSurface`, and not a check that `XGrabKeyboard`'s grab window is the popup. Other keys still arrive at the focused client. A button press on a second screen's window unmaps.
- PR 5: the test counts `onDraw` once for the open, plus once if `settled` differs from the grant, and zero times per animation tick. An `onDraw` throw keeps the previous frame. `requestSize` during close throws `SurfaceClosed`.

Process budget, recorded in PR 1 and rechecked in PR 5, on the dev machine: RSS at or under 80 MiB with every default plugin loaded and the popup unmapped, at or under 96 MiB with the popup mapped. The 500 ms budget is for the case where at least one output is connected: the bar is then mapped within 500 ms of process start. A miss of those RSS figures, or of that 500 ms budget, fails the test. It does not silently move the budget. No connected output is not a miss. PR 5 loads calendar and volume and rechecks this same budget. The five-plugin figure is that same budget once weather, world-clock, and battery are loaded, not a higher cap. Five heaps at the 4 MiB engine cap are not the RSS number.

Open-Meteo timing: a peer that accepts and never answers does not delay bar map past 500 ms, and a GUI-thread event posted after map still runs. At 3 seconds the snapshot is `available: false` with `reason: "unavailable"`, the response is not parsed, the socket is closed, and the next attempt is 30 minutes after that completed attempt. A response past 64 KiB is the same unavailable result and is not parsed.

Failure cases from #1 that the tests must include: strut ignored because the bar was override-redirect (the test asserts the bit is clear), output disappearing mid-motion (unmap, then one strut rewrite), and a negative output origin still clamping inside that output rather than against `(0, 0)`.

Logging: stderr, prefix `upquick`, one line per map, unmap, and plugin disable. No log file under the home directory and no network telemetry. A disable line names the plugin id and the stop reason (`interrupt`, `memory`, `stack`, or the hook error). That is the version 1 observation surface. The shell does not log the coordinates or the full URL.
