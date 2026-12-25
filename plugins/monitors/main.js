// Displays. Scale makes the interface larger. Separate and Single are desk modes.

var WIDTH = 480;
var HEIGHT = 320;
var ROW_H = 22;
var PAD = 16;
var CELL_W = 144;
var GAP = 8;
var mode = "separate";
var selected = "";
var scales = {};
var places = {};
var enableds = {};
var arrangement = "";
var shown = "";
var pending = false;
var awaiting = false;
var stagedRole = "";
var stagedPlace = false;
var stagedEnabled = false;
var notice = "";
var placeError = "";
var shift = "";
var cursor = 0;
var targets = [];
var fresh = true;
var shellApi = null;

var SCALES = ["1", "1.25", "1.6", "2", "3", "4"];
var CELLS = ["nw", "n", "ne", "w", "c", "e", "sw", "s", "se"];

function outputsOf(screens) {
  return screens && screens.outputs ? screens.outputs : [];
}

function screensSnap() {
  try {
    return shellApi.data.get("screens");
  } catch (error) {
    return null;
  }
}

function outputList() {
  return outputsOf(screensSnap());
}

function nightLightOn() {
  try {
    var screens = screensSnap();
    return !!(screens && screens.nightLight === true);
  } catch (error) {
    return false;
  }
}

function chosen(outputs) {
  var index = 0;
  var first = "";
  var primary = "";
  var found = false;
  while (index < outputs.length) {
    var output = outputs[index];
    var name = output && typeof output.name === "string" ? output.name : "";
    if (name && !first)
      first = name;
    if (name && name === selected)
      found = true;
    if (output && output.primary === true && name && !primary)
      primary = name;
    index += 1;
  }
  if (found)
    return selected;
  selected = "";
  return primary || first;
}

function canonicalMode(value) {
  if (value === "single" || value === "list")
    return "single";
  return "separate";
}

function outputNamed(outputs, name) {
  var index = 0;
  while (index < outputs.length) {
    var output = outputs[index];
    if (output && output.name === name)
      return output;
    index += 1;
  }
  return null;
}

function knownScale(value) {
  var index = 0;
  while (index < SCALES.length) {
    if (SCALES[index] === value)
      return value;
    index += 1;
  }
  return "";
}

function knownCell(value) {
  var index = 0;
  while (index < CELLS.length) {
    if (CELLS[index] === value)
      return value;
    index += 1;
  }
  if (value === "left")
    return "w";
  if (value === "right")
    return "e";
  if (value === "above")
    return "n";
  if (value === "below")
    return "s";
  return "";
}

function scaleOf(outputs, name) {
  if (typeof scales[name] === "string") {
    var saved = knownScale(scales[name]);
    if (saved)
      return saved;
  }
  var output = outputNamed(outputs, name);
  if (!output)
    return "";
  return knownScale(typeof output.scale === "string" ? output.scale : "");
}

function snapshotEnabled(output) {
  return !(output && output.enabled === false);
}

function enabledOf(outputs, name) {
  if (typeof enableds[name] === "boolean")
    return enableds[name];
  return snapshotEnabled(outputNamed(outputs, name));
}

function enabledCount(outputs) {
  var count = 0;
  var index = 0;
  while (index < outputs.length) {
    var output = outputs[index];
    var name = output && typeof output.name === "string" ? output.name : "";
    if (name && enabledOf(outputs, name))
      count += 1;
    index += 1;
  }
  return count;
}

function metrics(output) {
  if (!output)
    return null;
  var width = output.width;
  var height = output.height;
  var x = output.x;
  var y = output.y;
  if (typeof width !== "number" || typeof height !== "number" || typeof x !== "number" || typeof y !== "number")
    return null;
  if (width !== width || height !== height || x !== x || y !== y || width <= 0 || height <= 0)
    return null;
  return { x: x, y: y, w: width, h: height };
}

function roleOf(outputs) {
  var boxes = [];
  var index = 0;
  while (index < outputs.length) {
    if (snapshotEnabled(outputs[index])) {
      var box = metrics(outputs[index]);
      if (box)
        boxes.push(box);
    }
    index += 1;
  }
  if (boxes.length === 0)
    return "";
  if (boxes.length === 1)
    return "extend";
  var same = true;
  index = 1;
  while (index < boxes.length) {
    if (Math.abs(boxes[index].x - boxes[0].x) > 2 || Math.abs(boxes[index].y - boxes[0].y) > 2
        || Math.abs(boxes[index].w - boxes[0].w) > 2 || Math.abs(boxes[index].h - boxes[0].h) > 2)
      same = false;
    index += 1;
  }
  return same ? "mirror" : "extend";
}

function roleNow(outputs) {
  if (arrangement === "extend" || arrangement === "mirror")
    return arrangement;
  return roleOf(outputs);
}

function cellFromGeometry(name, outputs) {
  var mine = null;
  var minx = 0;
  var miny = 0;
  var maxr = 0;
  var maxb = 0;
  var first = true;
  var index = 0;
  while (index < outputs.length) {
    var output = outputs[index];
    var outputName = output && typeof output.name === "string" ? output.name : "";
    if (snapshotEnabled(output)) {
      var box = metrics(output);
      if (box) {
        if (first) {
          minx = box.x;
          miny = box.y;
          maxr = box.x + box.w;
          maxb = box.y + box.h;
          first = false;
        } else {
          if (box.x < minx)
            minx = box.x;
          if (box.y < miny)
            miny = box.y;
          if (box.x + box.w > maxr)
            maxr = box.x + box.w;
          if (box.y + box.h > maxb)
            maxb = box.y + box.h;
        }
        if (outputName === name)
          mine = box;
      }
    }
    index += 1;
  }
  if (!mine || first)
    return "";
  var bw = maxr - minx;
  var bh = maxb - miny;
  if (bw < 1)
    bw = 1;
  if (bh < 1)
    bh = 1;
  var cx = mine.x + Math.floor(mine.w / 2);
  var cy = mine.y + Math.floor(mine.h / 2);
  var col = "";
  var row = "";
  if ((cx - minx) * 3 < bw)
    col = "w";
  else if ((cx - minx) * 3 >= bw * 2)
    col = "e";
  if ((cy - miny) * 3 < bh)
    row = "n";
  else if ((cy - miny) * 3 >= bh * 2)
    row = "s";
  var cell = row + col;
  return cell || "c";
}

function firstEmpty(taken) {
  var index = 0;
  while (index < CELLS.length) {
    if (!taken[CELLS[index]])
      return CELLS[index];
    index += 1;
  }
  return "";
}

function cellMap(outputs) {
  var assigned = {};
  var taken = {};
  var index = 0;
  while (index < outputs.length) {
    var output = outputs[index];
    var name = output && typeof output.name === "string" ? output.name : "";
    var cell = "";
    if (name && typeof places[name] === "string")
      cell = knownCell(places[name]);
    if (name && !cell && output && typeof output.cell === "string")
      cell = knownCell(output.cell);
    if (name && cell && !taken[cell]) {
      assigned[name] = cell;
      taken[cell] = name;
    }
    index += 1;
  }
  index = 0;
  while (index < outputs.length) {
    output = outputs[index];
    name = output && typeof output.name === "string" ? output.name : "";
    if (name && !assigned[name] && snapshotEnabled(output)) {
      cell = cellFromGeometry(name, outputs);
      if (cell && !taken[cell]) {
        assigned[name] = cell;
        taken[cell] = name;
      }
    }
    index += 1;
  }
  index = 0;
  while (index < outputs.length) {
    output = outputs[index];
    name = output && typeof output.name === "string" ? output.name : "";
    if (name && !assigned[name]) {
      cell = firstEmpty(taken);
      if (cell) {
        assigned[name] = cell;
        taken[cell] = name;
      }
    }
    index += 1;
  }
  return assigned;
}

function placeOf(name, outputs) {
  var assigned = cellMap(outputs);
  return assigned[name] || "";
}

function nameInCell(assigned, cell) {
  var name;
  for (name in assigned) {
    if (assigned[name] === cell)
      return name;
  }
  return "";
}

function span(count, gap) {
  var inner = WIDTH - 32;
  return Math.floor((inner - gap * (count - 1)) / count);
}

function addTarget(list, item) {
  list.push(item);
}

function rows() {
  if (placeError) {
    return {
      error: 169,
      enabledLabel: 186,
      enabled: 195,
      scaleLabel: 226,
      scale: 235,
      numberingLabel: 266,
      numbering: 275,
      keep: 298
    };
  }
  return {
    error: 0,
    enabledLabel: 170,
    enabled: 182,
    scaleLabel: 212,
    scale: 224,
    numberingLabel: 254,
    numbering: 266,
    keep: 294
  };
}

function buildTargets(outputs) {
  var list = [];
  var name = chosen(outputs);
  var layout = rows();
  var assigned = cellMap(outputs);
  var mirrored = roleNow(outputs) === "mirror";
  placeError = "";
  try {
    var screens = screensSnap();
    if (screens && typeof screens.placeError === "string")
      placeError = screens.placeError;
  } catch (error) {
    void error;
  }
  layout = rows();
  if (placeError) {
    shift = layout.error + " " + layout.enabledLabel + " " + layout.enabled + " " + layout.scaleLabel + " "
      + layout.scale + " " + layout.numberingLabel + " " + layout.numbering + " " + layout.keep;
  } else {
    shift = "";
  }
  var nightOn = nightLightOn();
  addTarget(list, {
    label: "Off",
    x: 292,
    y: 8,
    w: 80,
    h: 22,
    action: "night-light",
    detail: "off",
    on: !nightOn
  });
  addTarget(list, {
    label: "On",
    x: 380,
    y: 8,
    w: 84,
    h: 22,
    action: "night-light",
    detail: "on",
    on: nightOn
  });
  if (!name) {
    notice = "No display is connected.";
    addTarget(list, { label: notice, x: 16, y: 36, w: WIDTH - 32, h: 28, action: "", detail: "" });
  } else {
    notice = placeError;
    var chipW = span(2, 8);
    var currentRole = roleNow(outputs);
    addTarget(list, {
      label: "Extend",
      x: 16,
      y: 42,
      w: chipW,
      h: ROW_H,
      action: "monitor-role",
      detail: "extend",
      on: currentRole === "extend"
    });
    addTarget(list, {
      label: "Mirror",
      x: 16 + chipW + 8,
      y: 42,
      w: chipW,
      h: ROW_H,
      action: "monitor-role",
      detail: "mirror " + name,
      on: currentRole === "mirror"
    });
    var gridY = [86, 112, 138];
    var cellIndex = 0;
    while (cellIndex < CELLS.length) {
      var cell = CELLS[cellIndex];
      var occupant = nameInCell(assigned, cell);
      var col = cellIndex % 3;
      var row = Math.floor(cellIndex / 3);
      var occupantOff = occupant && !enabledOf(outputs, occupant);
      addTarget(list, {
        label: occupant,
        x: 16 + col * (CELL_W + GAP),
        y: gridY[row],
        w: CELL_W,
        h: ROW_H,
        action: occupant ? "select" : (mirrored ? "" : "cell-place"),
        detail: occupant ? occupant : cell,
        on: occupant === name,
        dim: mirrored || (occupant && occupant !== name),
        strike: occupantOff,
        cell: cell
      });
      cellIndex += 1;
    }
    var on = enabledOf(outputs, name);
    addTarget(list, {
      label: on ? "On" : "Off",
      x: 16,
      y: layout.enabled,
      w: WIDTH - 32,
      h: ROW_H,
      action: "enabled-toggle",
      detail: name,
      on: on
    });
    var currentScale = scaleOf(outputs, name);
    var scaleW = span(6, 8);
    var index = 0;
    var scaleDim = !on;
    while (index < SCALES.length) {
      addTarget(list, {
        label: SCALES[index],
        x: 16 + index * (scaleW + 8),
        y: layout.scale,
        w: scaleW,
        h: ROW_H,
        action: scaleDim ? "" : "display-scale",
        detail: name + " " + SCALES[index],
        id: "scale-" + SCALES[index],
        on: currentScale === SCALES[index],
        dim: scaleDim
      });
      index += 1;
    }
    var modes = [
      { label: "Separate", detail: "separate" },
      { label: "Single", detail: "single" }
    ];
    var modeW = span(2, 8);
    index = 0;
    while (index < modes.length) {
      addTarget(list, {
        label: modes[index].label,
        x: 16 + index * (modeW + 8),
        y: layout.numbering,
        w: modeW,
        h: ROW_H,
        action: "workspace-mode",
        detail: modes[index].detail,
        on: mode === modes[index].detail
      });
      index += 1;
    }
  }
  if (pending && name) {
    var keepW = span(2, 8);
    addTarget(list, { label: "Keep", x: 16, y: layout.keep, w: keepW, h: ROW_H, action: "monitor-keep", detail: "" });
    addTarget(list, {
      label: "Revert",
      x: 16 + keepW + 8,
      y: layout.keep,
      w: keepW,
      h: ROW_H,
      action: "monitor-revert",
      detail: ""
    });
  }
  targets = list;
  if (!name)
    shown = "none";
  else
    shown = name + " " + mode + " " + (scaleOf(outputs, name) || "-") + " " + (placeOf(name, outputs) || "-") + " "
      + (roleNow(outputs) || "-");
  if (cursor >= targets.length)
    cursor = targets.length > 0 ? targets.length - 1 : 0;
  if (cursor < 0)
    cursor = 0;
}

function focusCurrentScale(outputs) {
  var name = chosen(outputs);
  var wanted = "scale-1.25";
  var marked = scaleOf(outputs, name);
  if (marked)
    wanted = "scale-" + marked;
  var scale = 0;
  while (scale < targets.length && targets[scale].id !== wanted)
    scale += 1;
  if (scale < targets.length)
    cursor = scale;
  else if (cursor >= targets.length)
    cursor = 0;
}

function loadDesk() {
  if (pending)
    return;
  scales = {};
  places = {};
  enableds = {};
  arrangement = "";
  placeError = "";
  try {
    var screens = screensSnap();
    if (screens)
      mode = canonicalMode(screens.mode);
    if (screens && typeof screens.placeError === "string")
      placeError = screens.placeError;
    var outputs = outputsOf(screens);
    var index = 0;
    while (index < outputs.length) {
      var output = outputs[index];
      var outputName = output && typeof output.name === "string" ? output.name : "";
      var scale = output && typeof output.scale === "string" ? knownScale(output.scale) : "";
      if (outputName && scale)
        scales[outputName] = scale;
      index += 1;
    }
    arrangement = roleOf(outputs);
  } catch (error) {
    void error;
  }
  buildTargets(outputList());
  if (fresh) {
    focusCurrentScale(outputList());
    fresh = false;
  }
}

function refreshDesk() {
  if (awaiting) {
    awaiting = false;
    pending = false;
    loadDesk();
    return;
  }
  if (!pending) {
    loadDesk();
    return;
  }
  try {
    var screens = screensSnap();
    if (screens)
      mode = canonicalMode(screens.mode);
    if (screens && typeof screens.placeError === "string")
      placeError = screens.placeError;
  } catch (error) {
    void error;
  }
  buildTargets(outputList());
}

function dropStaged() {
  pending = false;
  awaiting = false;
  clearStaged();
  places = {};
  enableds = {};
  arrangement = "";
  scales = {};
  fresh = true;
}

function clearStaged() {
  stagedRole = "";
  stagedPlace = false;
  stagedEnabled = false;
}

function planOf() {
  var parts = [];
  var name;
  if (stagedRole)
    parts.push("role " + stagedRole);
  if (stagedPlace) {
    for (name in places) {
      if (places[name])
        parts.push("place " + name + " " + places[name]);
    }
  }
  if (stagedEnabled) {
    var outputs = outputList();
    for (name in enableds) {
      var want = enableds[name];
      var was = snapshotEnabled(outputNamed(outputs, name));
      if (want !== was)
        parts.push((want ? "enable " : "disable ") + name);
    }
  }
  var plan = "";
  var index = 0;
  while (index < parts.length) {
    if (index)
      plan += " ";
    plan += parts[index];
    index += 1;
  }
  return plan;
}

function remember(target) {
  if (!target)
    return;
  if (target.action === "select")
    selected = target.detail;
  else if (target.action === "workspace-mode")
    mode = target.detail;
  else if (target.action === "display-scale") {
    var scaleParts = target.detail.split(" ");
    if (scaleParts.length >= 2)
      scales[scaleParts[0]] = scaleParts[1];
  } else if (target.action === "cell-place") {
    var outputs = outputList();
    var name = chosen(outputs);
    if (name && target.detail) {
      places[name] = target.detail;
      stagedPlace = true;
      pending = true;
    }
  } else if (target.action === "enabled-toggle") {
    outputs = outputList();
    name = target.detail;
    var on = enabledOf(outputs, name);
    if (on && enabledCount(outputs) <= 1)
      return;
    enableds[name] = !on;
    stagedEnabled = true;
    pending = true;
  } else if (target.action === "monitor-role") {
    if (target.detail === "extend")
      arrangement = "extend";
    else if (target.detail.indexOf("mirror ") === 0)
      arrangement = "mirror";
    stagedRole = target.detail;
    pending = true;
  }
  else if (target.action === "monitor-keep" || target.action === "monitor-revert")
    pending = false;
}

function ask(target) {
  if (!target || !target.action)
    return;
  if (target.action === "monitor-revert") {
    try {
      var reverted = shellApi.request("monitor-revert");
      if (!(reverted && reverted.ok))
        return;
    } catch (error) {
      void error;
      return;
    }
    awaiting = true;
    return;
  }
  if (target.action === "monitor-keep") {
    var plan = planOf();
    try {
      var kept = plan ? shellApi.request("monitor-keep", plan) : shellApi.request("monitor-keep");
      if (!(kept && kept.ok))
        return;
    } catch (error) {
      void error;
      return;
    }
    awaiting = true;
    return;
  }
  var deferred = target.action === "cell-place" || target.action === "monitor-role"
    || target.action === "enabled-toggle";
  if (deferred || target.action === "select") {
    remember(target);
    buildTargets(outputList());
    return;
  }
  try {
    var sent = target.detail ? shellApi.request(target.action, target.detail) : shellApi.request(target.action);
    if (sent && sent.ok)
      remember(target);
  } catch (error) {
    void error;
  }
  buildTargets(outputList());
}

function hit(x, y) {
  var index = targets.length - 1;
  while (index >= 0) {
    var target = targets[index];
    if (x >= target.x && x < target.x + target.w && y >= target.y && y < target.y + target.h)
      return index;
    index -= 1;
  }
  return -1;
}

function hexColor(value, fallback) {
  if (typeof value !== "string" || value.length !== 7 || value.charAt(0) !== "#")
    return fallback;
  var digits = "0123456789abcdefABCDEF";
  var i;
  for (i = 1; i < 7; i += 1) {
    if (digits.indexOf(value.charAt(i)) < 0)
      return fallback;
  }
  return value;
}

function palette() {
  var colors = { background: "#1e1e2e", foreground: "#cdd6f4", accent: "#89b4fa" };
  try {
    var theme = shellApi && shellApi.data ? shellApi.data.get("theme") : null;
    if (theme && theme.available !== false) {
      colors.background = hexColor(theme.background, colors.background);
      colors.foreground = hexColor(theme.foreground, colors.foreground);
      colors.accent = hexColor(theme.accent, colors.accent);
    }
  } catch (error) {
    void error;
  }
  colors.dim = colors.foreground + "80";
  return colors;
}

function paintLabel(ctx, text, y, colors) {
  ctx.fillText(text, 16, y, { size: 12, color: colors.accent, align: "left", baseline: "middle" });
}

function paint(ctx) {
  var colors = palette();
  var outputs = outputList();
  var name = chosen(outputs);
  var layout = rows();
  ctx.fillRect(0, 0, WIDTH, HEIGHT, colors.background);
  ctx.fillText("Displays", 16, 18, { size: 14, color: colors.accent, align: "left", baseline: "middle" });
  ctx.fillText("Night Light", 200, 18, { size: 12, color: colors.accent, align: "left", baseline: "middle" });
  if (name) {
    paintLabel(ctx, "Arrangement", 30, colors);
    paintLabel(ctx, "Display & Position", 72, colors);
    if (placeError)
      ctx.fillText(placeError, 16, layout.error, { size: 12, color: colors.foreground, align: "left", baseline: "middle" });
    paintLabel(ctx, name + " Enabled", layout.enabledLabel, colors);
    paintLabel(ctx, name + " Scale", layout.scaleLabel, colors);
    paintLabel(ctx, "Workspace Numbering", layout.numberingLabel, colors);
  }
  var index = 0;
  while (index < targets.length) {
    var target = targets[index];
    var hot = index === cursor || target.on === true;
    if (target.cell)
      ctx.strokeRect(target.x, target.y, target.w, target.h, colors.dim, 1);
    if (hot && !target.dim)
      ctx.fillRect(target.x, target.y, target.w, target.h, colors.accent);
    else if (hot && target.cell)
      ctx.fillRect(target.x, target.y, target.w, target.h, colors.accent);
    var color = colors.foreground;
    if (hot && !target.dim)
      color = colors.background;
    else if (target.dim)
      color = colors.dim;
    if (target.label)
      ctx.fillText(target.label, target.x + target.w / 2, target.y + target.h / 2, {
        size: 13,
        color: color,
        align: "center",
        baseline: "middle"
      });
    if (target.strike)
      ctx.strokeLine(target.x + 8, target.y + target.h / 2, target.x + target.w - 8, target.y + target.h / 2, color, 1);
    index += 1;
  }
}

function load(shell) {
  shellApi = shell;
  shell.onSurface = function (surface) {
    surface.requestSize({ width: WIDTH, height: HEIGHT });
    surface.onShow = function () {
      refreshDesk();
    };
    surface.onHide = function () {
      dropStaged();
    };
    surface.onKey = function (event) {
      var key = event && event.key ? event.key : "";
      if (key === "Up" && cursor > 0)
        cursor -= 1;
      else if (key === "Down" && cursor + 1 < targets.length)
        cursor += 1;
      else if (key === "Escape")
        ask({ action: "open-plugin", detail: "menu" });
      else if (key === "Return")
        ask(targets[cursor]);
      surface.invalidate();
    };
    surface.onPointer = function (event) {
      if (!event || event.type !== "up" || event.button !== "left")
        return;
      var x = event.x;
      var y = event.y;
      if (typeof x !== "number" || typeof y !== "number" || x !== x || y !== y)
        return;
      var index = hit(x, y);
      if (index < 0)
        return;
      cursor = index;
      ask(targets[index]);
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
