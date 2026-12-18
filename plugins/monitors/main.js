// Displays. Scale makes the interface larger. Together moves every screen at once.

var WIDTH = 480;
var HEIGHT = 320;
var mode = "together";
var selected = "";
var counts = {};
var scales = {};
var places = {};
var arrangement = "";
var shown = "";
var pending = false;
var stagedMode = false;
var stagedRole = "";
var stagedPlace = false;
var stagedCounts = {};
var notice = "";
var cursor = 0;
var targets = [];
var shellApi = null;

var SCALES = ["1", "1.25", "1.6", "2", "3", "4"];
var PLACES = ["left", "right", "above", "below"];
var PLACE_LABELS = ["Left", "Right", "Above", "Below"];

function outputsOf(screens) {
  return screens && screens.outputs ? screens.outputs : [];
}

function outputList() {
  try {
    return outputsOf(shellApi.data.get("screens"));
  } catch (error) {
    return [];
  }
}

function chosen(outputs) {
  var index = 0;
  var first = "";
  while (index < outputs.length) {
    var output = outputs[index];
    var name = output && typeof output.name === "string" ? output.name : "";
    if (name && !first)
      first = name;
    if (name && name === selected)
      return name;
    if (output && output.primary === true && name && !selected)
      return name;
    index += 1;
  }
  return selected && !first ? "" : (selected || first);
}

function countOf(name) {
  var value = counts[name];
  if (typeof value !== "number" || value !== value)
    return 10;
  if (value < 1)
    return 1;
  if (value > 10)
    return 10;
  return value;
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
    var box = metrics(outputs[index]);
    if (box)
      boxes.push(box);
    index += 1;
  }
  if (boxes.length === 0)
    return "";
  if (boxes.length === 1)
    return "single";
  var same = true;
  index = 1;
  while (index < boxes.length) {
    if (Math.abs(boxes[index].x - boxes[0].x) > 2 || Math.abs(boxes[index].y - boxes[0].y) > 2)
      same = false;
    index += 1;
  }
  return same ? "mirror" : "extend";
}

function roleNow(outputs) {
  if (arrangement === "extend" || arrangement === "mirror" || arrangement === "single")
    return arrangement;
  return roleOf(outputs);
}

function placeOf(name, outputs) {
  if (typeof places[name] === "string" && places[name])
    return places[name];
  if (roleOf(outputs) !== "extend")
    return "";
  var mine = null;
  var minx = 0;
  var miny = 0;
  var maxr = 0;
  var maxb = 0;
  var others = 0;
  var index = 0;
  while (index < outputs.length) {
    var output = outputs[index];
    var box = metrics(output);
    var outputName = output && typeof output.name === "string" ? output.name : "";
    if (box && outputName === name)
      mine = box;
    else if (box) {
      if (others === 0) {
        minx = box.x;
        miny = box.y;
        maxr = box.x + box.w;
        maxb = box.y + box.h;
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
      others += 1;
    }
    index += 1;
  }
  if (!mine || others < 1)
    return "";
  var best = "";
  var gap = -1;
  function consider(ok, label, distance) {
    if (!ok)
      return;
    if (best === "" || distance > gap) {
      best = label;
      gap = distance;
    }
  }
  consider(mine.x + mine.w <= minx + 2, "left", minx - (mine.x + mine.w));
  consider(mine.x >= maxr - 2, "right", mine.x - maxr);
  consider(mine.y + mine.h <= miny + 2, "above", miny - (mine.y + mine.h));
  consider(mine.y >= maxb - 2, "below", mine.y - maxb);
  return best;
}

function span(count, gap) {
  var inner = WIDTH - 32;
  return Math.floor((inner - gap * (count - 1)) / count);
}

function addTarget(list, item) {
  list.push(item);
}

function buildTargets(outputs) {
  var list = [];
  var name = chosen(outputs);
  if (!name) {
    notice = "No display is connected.";
    addTarget(list, { label: notice, x: 16, y: 36, w: WIDTH - 32, h: 28, action: "", detail: "" });
  } else {
    notice = "";
    var chipW = span(outputs.length, 8);
    var index = 0;
    while (index < outputs.length) {
      var output = outputs[index];
      var outputName = output && typeof output.name === "string" ? output.name : "";
      addTarget(list, {
        label: outputName,
        x: 16 + index * (chipW + 8),
        y: 36,
        w: chipW,
        h: 28,
        action: "select",
        detail: outputName,
        on: outputName === name
      });
      index += 1;
    }
    var modes = [
      { label: "Together", detail: "together" },
      { label: "Each screen", detail: "each" },
      { label: "One list", detail: "list" }
    ];
    var modeW = span(3, 8);
    index = 0;
    while (index < modes.length) {
      addTarget(list, {
        label: modes[index].label,
        x: 16 + index * (modeW + 8),
        y: 72,
        w: modeW,
        h: 28,
        action: "workspace-mode",
        detail: modes[index].detail,
        on: mode === modes[index].detail
      });
      index += 1;
    }
    var currentScale = scaleOf(outputs, name);
    var currentPlace = placeOf(name, outputs);
    var currentRole = roleNow(outputs);
    var scaleW = span(6, 8);
    index = 0;
    while (index < SCALES.length) {
      addTarget(list, {
        label: SCALES[index],
        x: 16 + index * (scaleW + 8),
        y: 108,
        w: scaleW,
        h: 28,
        action: "display-scale",
        detail: name + " " + SCALES[index],
        id: "scale-" + SCALES[index],
        on: currentScale === SCALES[index]
      });
      index += 1;
    }
    var placeW = span(4, 8);
    index = 0;
    while (index < PLACES.length) {
      addTarget(list, {
        label: PLACE_LABELS[index],
        x: 16 + index * (placeW + 8),
        y: 144,
        w: placeW,
        h: 28,
        action: "monitor-place",
        detail: name + " " + PLACES[index],
        on: currentPlace === PLACES[index]
      });
      index += 1;
    }
    var roles = [
      { label: "Extend", detail: "extend", verb: "extend" },
      { label: "Mirror", detail: "mirror " + name, verb: "mirror" },
      { label: "This screen", detail: "single " + name, verb: "single" }
    ];
    var roleW = span(3, 8);
    index = 0;
    while (index < roles.length) {
      addTarget(list, {
        label: roles[index].label,
        x: 16 + index * (roleW + 8),
        y: 180,
        w: roleW,
        h: 28,
        action: "monitor-role",
        detail: roles[index].detail,
        on: currentRole === roles[index].verb
      });
      index += 1;
    }
    addTarget(list, {
      label: "−",
      x: 16,
      y: 216,
      w: 64,
      h: 28,
      action: "workspace-count",
      detail: name + " -"
    });
    addTarget(list, {
      label: String(countOf(name)),
      x: 88,
      y: 216,
      w: WIDTH - 176,
      h: 28,
      action: "",
      detail: ""
    });
    addTarget(list, {
      label: "+",
      x: WIDTH - 80,
      y: 216,
      w: 64,
      h: 28,
      action: "workspace-count",
      detail: name + " +"
    });
  }
  if (pending && name) {
    var keepW = span(2, 8);
    addTarget(list, { label: "Keep", x: 16, y: 252, w: keepW, h: 28, action: "monitor-keep", detail: "" });
    addTarget(list, {
      label: "Revert",
      x: 16 + keepW + 8,
      y: 252,
      w: keepW,
      h: 28,
      action: "monitor-revert",
      detail: ""
    });
  }
  addTarget(list, { label: "Back", x: 16, y: 288, w: WIDTH - 32, h: 28, action: "open-plugin", detail: "menu" });
  targets = list;
  if (!name)
    shown = "none";
  else
    shown = name + " " + mode + " " + (scaleOf(outputs, name) || "-") + " " + (placeOf(name, outputs) || "-") + " "
      + countOf(name) + " " + (roleNow(outputs) || "-");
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
  arrangement = "";
  try {
    var screens = shellApi.data.get("screens");
    if (screens && (screens.mode === "together" || screens.mode === "each" || screens.mode === "list"))
      mode = screens.mode;
    counts = {};
    if (screens && screens.counts) {
      var key;
      for (key in screens.counts) {
        var value = screens.counts[key];
        if (typeof value === "number" && value === value)
          counts[key] = value;
      }
    }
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
}

function clearStaged() {
  stagedMode = false;
  stagedRole = "";
  stagedPlace = false;
  stagedCounts = {};
}

function planOf() {
  var parts = [];
  var name;
  if (stagedMode)
    parts.push("mode " + mode);
  for (name in stagedCounts) {
    if (stagedCounts[name])
      parts.push("count " + name + " " + countOf(name));
  }
  if (stagedRole)
    parts.push("role " + stagedRole);
  if (stagedPlace) {
    for (name in places) {
      if (places[name])
        parts.push("place " + name + " " + places[name]);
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
  else if (target.action === "workspace-mode") {
    mode = target.detail;
    stagedMode = true;
    pending = true;
  } else if (target.action === "workspace-count") {
    var name = target.detail.split(" ")[0];
    var next = countOf(name);
    if (target.detail.charAt(target.detail.length - 1) === "+")
      next = next < 10 ? next + 1 : 10;
    else
      next = next > 1 ? next - 1 : 1;
    counts[name] = next;
    stagedCounts[name] = true;
    pending = true;
  } else if (target.action === "display-scale") {
    var scaleParts = target.detail.split(" ");
    if (scaleParts.length >= 2)
      scales[scaleParts[0]] = scaleParts[1];
  } else if (target.action === "monitor-place") {
    var placeParts = target.detail.split(" ");
    if (placeParts.length >= 2)
      places[placeParts[0]] = placeParts[1];
    stagedPlace = true;
    pending = true;
  } else if (target.action === "monitor-role") {
    if (target.detail === "extend")
      arrangement = "extend";
    else if (target.detail.indexOf("mirror ") === 0)
      arrangement = "mirror";
    else if (target.detail.indexOf("single ") === 0)
      arrangement = "single";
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
    clearStaged();
    pending = false;
    loadDesk();
    return;
  }
  if (target.action === "monitor-keep") {
    var plan = planOf();
    clearStaged();
    remember(target);
    if (plan) {
      try {
        shellApi.request("monitor-keep", plan);
      } catch (error) {
        void error;
      }
    }
    buildTargets(outputList());
    return;
  }
  var deferred = target.action === "monitor-place" || target.action === "monitor-role"
    || target.action === "workspace-mode" || target.action === "workspace-count";
  remember(target);
  if (!deferred && target.action !== "select") {
    try {
      if (target.detail)
        shellApi.request(target.action, target.detail);
      else
        shellApi.request(target.action);
    } catch (error) {
      void error;
    }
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
  return colors;
}

function paint(ctx) {
  var colors = palette();
  ctx.fillRect(0, 0, WIDTH, HEIGHT, colors.background);
  ctx.fillText("Displays", 16, 18, { size: 14, color: colors.accent, align: "left", baseline: "middle" });
  var index = 0;
  while (index < targets.length) {
    var target = targets[index];
    var hot = index === cursor || target.on === true;
    if (hot)
      ctx.fillRect(target.x, target.y, target.w, target.h, colors.accent);
    ctx.fillText(target.label, target.x + target.w / 2, target.y + target.h / 2, {
      size: 13,
      color: hot ? colors.background : colors.foreground,
      align: "center",
      baseline: "middle"
    });
    index += 1;
  }
}

function load(shell) {
  shellApi = shell;
  shell.onSurface = function (surface) {
    surface.requestSize({ width: WIDTH, height: HEIGHT });
    surface.onShow = function () {
      loadDesk();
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
